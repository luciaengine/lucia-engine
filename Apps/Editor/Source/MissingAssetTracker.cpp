#include "MissingAssetTracker.h"

#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Core/DeferredActionQueue.h"
#include "Components/SceneEntityTag.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/UnresolvedComponentStore.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "EditorChangeNotifications.h"
#include "EditorContext.h"
#include "Logger/Logger.h"
#include "Scene/SceneSchemaRegistry.h"

#include <algorithm>
#include <cstring>
#include <span>
#include <string_view>
#include <filesystem>
#include <system_error>
#include <unordered_map>

namespace GameEngine
{

// The virtual IsPresent's default infers presence by running the schema's full
// Serialize (string formatting of every property) — per (entity x schema) that
// made a 21k-entity rescan a ~40 s main-thread block in Debug. Schemas whose
// name maps to a registered ECS component get an O(1) signature test instead;
// unmapped names keep the serialize probe (correct, just slow).
namespace
{
struct SchemaPresence
{
    const Scene::ISceneComponentSchema* Schema = nullptr;
    ECS::ComponentTypeId TypeId = 0; // 0 = no ECS mapping; use schema->IsPresent
};

std::vector<SchemaPresence> BuildPresenceTable(
    const std::vector<const Scene::ISceneComponentSchema*>& schemas)
{
    std::vector<SchemaPresence> table;
    table.reserve(schemas.size());
    for (const auto* schema : schemas)
    {
        if (!schema)
            continue;
        table.push_back({schema, ECS::ComponentRegistry::GetComponentTypeId(
                                     std::string(schema->GetComponentName()))});
    }
    return table;
}

bool IsSchemaPresent(const SchemaPresence& sp, const ECS::World& world, ECS::EntityHandle handle)
{
    return sp.TypeId != 0 ? world.HasComponent(handle, sp.TypeId)
                          : sp.Schema->IsPresent(world, handle);
}

// The schemas holding the asset references of every entity in `arch`: the hand-written schemas
// present on the entity, then the reflection schemas of its reflected components no hand-written
// schema serializes (the ones the scene save writes through reflection).
void AppendReflectionSchemas(const ECS::Archetype& arch, std::vector<const Scene::ISceneComponentSchema*>& out)
{
    out.clear();
    for (ECS::ComponentTypeId typeId : arch.GetSignature().GetComponents())
        if (const auto* schema = Scene::SceneSchemaRegistry::ReflectionSchemaForUnhandledType(typeId))
            out.push_back(schema);
}

void CollectEntitySchemas(const std::vector<SchemaPresence>& presence,
                          const std::vector<const Scene::ISceneComponentSchema*>& reflected, const ECS::World& world,
                          ECS::EntityHandle handle, std::vector<const Scene::ISceneComponentSchema*>& out)
{
    out.clear();
    for (const auto& sp : presence)
        if (IsSchemaPresent(sp, world, handle))
            out.push_back(sp.Schema);
    out.insert(out.end(), reflected.begin(), reflected.end());
}
} // namespace

bool MissingAssetTracker::Rescan(ECS::World& world, AssetRegistry& registry)
{
    Scene::EnsureBuiltInSchemasRegistered();
    const std::vector<SchemaPresence> presence =
        BuildPresenceTable(Scene::SceneSchemaRegistry::GetAllSorted());

    std::vector<MissingAssetEntry> entries;
    std::unordered_set<GUID> guids;
    FlatSet<GUID> referenced;

    // Two path sources, weakest last. The scene's authored path (recorded on the
    // world at load, since components keep only the GUID) names what the
    // reference asked for; the registry's tombstone names what this project last
    // had on disk for that GUID. The tombstones are built once per rescan —
    // GetMissingAssets enumerates the whole store, so it must not run per
    // reference.
    const std::filesystem::path assetRoot = registry.GetAssetRoot();
    std::unordered_map<GUID, std::string> lastKnownPaths;
    for (const auto& mi : registry.GetMissingAssets())
    {
        std::error_code ec;
        std::filesystem::path rel = std::filesystem::relative(mi.lastKnownPath, assetRoot, ec);
        lastKnownPaths.emplace(mi.guid,
                               (ec || rel.empty()) ? mi.lastKnownPath.string() : rel.string());
    }
    const ECS::UnresolvedComponentStore* unresolved = world.TryGetUnresolvedComponents();

    ECS::EntityHandle entity;
    const Scene::ISceneComponentSchema* schema = nullptr;
    const Scene::ISceneComponentSchema::AssetRefVisitor visitor =
        [&registry, &referenced, &guids, &entries, &world, &entity, &schema, &lastKnownPaths, unresolved](
            const GUID& guid, AssetType type, std::string_view authoredPath, std::string_view propertyName)
        {
            if (guid.IsNull())
                return;
            const GUID canonical = registry.ResolveGuid(guid);
            referenced.Insert(canonical);
            AssetMetadata metadata;
            if (registry.TryGetAssetMetadata(canonical, metadata) || !guids.insert(canonical).second)
                return;

            MissingAssetEntry entry{};
            entry.Guid = canonical;
            entry.Type = type;
            entry.AuthoredPath = std::string(authoredPath);
            if (const std::string* recorded =
                    unresolved ? unresolved->FindUnresolvedReference(canonical.ToString()) : nullptr;
                recorded && !recorded->empty())
                entry.LastKnownPath = *recorded;
            else if (const auto tombstone = lastKnownPaths.find(canonical); tombstone != lastKnownPaths.end())
                entry.LastKnownPath = tombstone->second;
            if (const auto* tag = world.GetComponent<Components::SceneEntityTag>(entity))
                entry.EntityTag.assign(tag->View());
            entry.ComponentName = std::string(schema->GetComponentName());
            entry.PropertyName = std::string(propertyName);
            entries.push_back(std::move(entry));
        };

    std::vector<const Scene::ISceneComponentSchema*> candidates;
    for (auto* archetype : world.GetAllArchetypes())
    {
        if (!archetype)
            continue;

        const auto& signature = archetype->GetSignature();
        candidates.clear();
        // Mapped schemas are present on every entity in this archetype.
        for (const auto& presenceEntry : presence)
            if (presenceEntry.TypeId == 0 || signature.Contains(presenceEntry.TypeId))
                candidates.push_back(presenceEntry.Schema);
        for (const auto typeId : signature.GetComponents())
            if (const auto* reflected = Scene::SceneSchemaRegistry::ReflectionSchemaForUnhandledType(typeId))
                candidates.push_back(reflected);

        for (const auto handle : archetype->CollectEntities())
        {
            if (!handle.IsValid() || !world.IsValid(handle))
                continue;
            entity = handle;
            for (const auto* candidate : candidates)
            {
                schema = candidate;
                schema->EnumerateAssetReferences(world, entity, visitor);
            }
        }
    }

    bool missingSetChanged = false;
    {
        std::scoped_lock lock(m_Mutex);
        missingSetChanged = guids != m_MissingGuids;
        m_Entries = std::move(entries);
        m_MissingGuids = std::move(guids);
        m_ReferencedGuids = std::move(referenced);
        ++m_Version;
    }
    Logger::Log::Info("MissingAssetTracker: rescan complete — {} missing asset reference(s).",
                      m_Entries.size());
    return missingSetChanged;
}

void MissingAssetTracker::OnFilesChanged(std::span<const GUID> changed)
{
    if (!m_PreUiActions)
        return;
    ECS::World* world = nullptr;
    AssetRegistry* registry = nullptr;
    if (!ResolveActiveTargets(world, registry))
        return;
    bool canChange = false;
    {
        std::scoped_lock lock(m_Mutex);
        canChange = std::any_of(changed.begin(), changed.end(), [this, registry](const GUID& guid) {
            AssetMetadata metaUnused;
            return m_ReferencedGuids.Contains(guid) || m_MissingGuids.contains(guid) ||
                   !registry->TryGetAssetMetadata(guid, metaUnused);
        });
    }
    if (canChange)
        m_PreUiActions->EnqueueUnique("editor.missing-assets-rescan", [this]() { RescanForChangedFiles(); });
}

void MissingAssetTracker::RescanForChangedFiles()
{
    ECS::World* world = nullptr;
    AssetRegistry* registry = nullptr;
    if (!ResolveActiveTargets(world, registry))
        return;
    // Invoked outside m_Mutex: a listener can call the snapshot accessors, which take the lock.
    if (Rescan(*world, *registry))
        m_Changed.Invoke();
}

size_t MissingAssetTracker::ClearAllReferencesTo(ECS::World& world,
                                                 AssetRegistry& registry,
                                                 const GUID& guid)
{
    if (guid.IsNull())
        return 0;

    Scene::EnsureBuiltInSchemasRegistered();
    const std::vector<SchemaPresence> presence =
        BuildPresenceTable(Scene::SceneSchemaRegistry::GetAllSorted());

    size_t cleared = 0;
    std::vector<const Scene::ISceneComponentSchema*> reflected;
    std::vector<const Scene::ISceneComponentSchema*> schemas;
    auto archetypes = world.GetAllArchetypes();
    for (auto* arch : archetypes)
    {
        if (!arch)
            continue;
        AppendReflectionSchemas(*arch, reflected);
        for (const auto& handle : arch->CollectEntities())
        {
            if (!handle.IsValid() || !world.IsValid(handle))
                continue;
            CollectEntitySchemas(presence, reflected, world, handle, schemas);
            for (const auto* schema : schemas)
            {
                // Collect property names referencing this guid first; mutating
                // the entity during enumeration would invalidate the schema's
                // internal walk.
                std::vector<std::string> propsToClear;
                schema->EnumerateAssetReferences(world, handle,
                    [&](const GUID& g, AssetType, std::string_view, std::string_view propertyName)
                    {
                        if (g == guid)
                            propsToClear.emplace_back(propertyName);
                    });
                Scene::SceneReadContext stubCtx{};
                for (const auto& prop : propsToClear)
                {
                    std::string err;
                    if (schema->ApplyProperty(world, handle, stubCtx, prop, "0", &err))
                        ++cleared;
                    else
                        Logger::Log::Warning("MissingAssetTracker: failed to clear "
                                             "{}.{} on entity {}: {}",
                                             schema->GetComponentName(), prop, handle.id, err);
                }
            }
        }
    }

    if (cleared > 0)
    {
        Logger::Log::Info("MissingAssetTracker: cleared {} reference(s) to {} from the scene.",
                          cleared, guid.ToString());
        Rescan(world, registry);
        m_Changed.Invoke();
    }
    return cleared;
}

void MissingAssetTracker::Bind(EditorContext* ctx, DeferredActionQueue* preUiActions)
{
    m_BoundContext = ctx;
    m_PreUiActions = preUiActions;
    m_FilesChanged.Reset();
    if (ctx && ctx->Assets)
        m_FilesChanged = ctx->Assets->FilesChanged.Subscribe([this](std::span<const GUID> changed) { OnFilesChanged(changed); });
}

bool MissingAssetTracker::ResolveActiveTargets(ECS::World*& outWorld,
                                               AssetRegistry*& outRegistry) const
{
    outWorld = nullptr;
    outRegistry = nullptr;
    if (!m_BoundContext)
    {
        Logger::Log::Warning("MissingAssetTracker: not bound to an EditorContext.");
        return false;
    }
    if (!m_BoundContext->World)
    {
        Logger::Log::Warning("MissingAssetTracker: bound context has no active World.");
        return false;
    }
    if (!m_BoundContext->Assets)
    {
        Logger::Log::Warning("MissingAssetTracker: bound context has no AssetManager.");
        return false;
    }
    outWorld = m_BoundContext->World;
    outRegistry = &m_BoundContext->Assets->GetRegistry();
    return true;
}

void MissingAssetTracker::OnWorldStructureChanged(ECS::World* world, Editor::WorldStructureChange change)
{
    // The scan includes disabled entities, so changing enable state leaves its references intact.
    if (world && change != Editor::WorldStructureChange::EntityEnableState)
        RescanActive();
}

void MissingAssetTracker::RescanActive()
{
    ECS::World* world = nullptr;
    AssetRegistry* reg = nullptr;
    if (!ResolveActiveTargets(world, reg))
        return;
    Rescan(*world, *reg);
    m_Changed.Invoke();
}

size_t MissingAssetTracker::ClearAllReferencesToActive(const GUID& guid)
{
    ECS::World* world = nullptr;
    AssetRegistry* reg = nullptr;
    if (!ResolveActiveTargets(world, reg))
        return 0;
    return ClearAllReferencesTo(*world, *reg, guid);
}

void MissingAssetTracker::Clear()
{
    {
        std::scoped_lock lock(m_Mutex);
        m_Entries.clear();
        m_MissingGuids.clear();
        m_ReferencedGuids.Clear();
        ++m_Version;
    }
    m_Changed.Invoke();
}

std::vector<MissingAssetEntry> MissingAssetTracker::GetMissing() const
{
    std::scoped_lock lock(m_Mutex);
    return m_Entries;
}

bool MissingAssetTracker::IsAssetMissing(const GUID& guid) const
{
    std::scoped_lock lock(m_Mutex);
    return m_MissingGuids.count(guid) > 0;
}

size_t MissingAssetTracker::GetMissingCount() const
{
    std::scoped_lock lock(m_Mutex);
    return m_Entries.size();
}

uint32_t MissingAssetTracker::GetVersion() const
{
    std::scoped_lock lock(m_Mutex);
    return m_Version;
}

MissingAssetTracker::Subscription MissingAssetTracker::AddListener(Listener cb)
{
    return m_Changed.Subscribe(std::move(cb));
}

} // namespace GameEngine
