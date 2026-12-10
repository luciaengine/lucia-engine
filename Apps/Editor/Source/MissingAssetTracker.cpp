#include "MissingAssetTracker.h"

#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Components/SceneEntityTag.h"
#include "Core/DeferredActionQueue.h"
#include "ECS/Component/ComponentFieldRegistry.h"
#include "ECS/Entity.h"
#include "ECS/UnresolvedComponentStore.h"
#include "ECS/World.h"
#include "EditorChangeNotifications.h"
#include "EditorContext.h"
#include "Logger/Logger.h"
#include "Scene/SceneSchemaRegistry.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <span>
#include <string_view>
#include <system_error>
#include <unordered_map>

namespace GameEngine
{

namespace
{
struct SchemaPresence
{
    const Scene::ISceneComponentSchema* Schema = nullptr;
    ECS::ComponentTypeId TypeId = 0; // Zero means the schema has no ECS mapping.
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
        table.push_back({schema, Scene::SceneSchemaRegistry::ComponentTypeForSchema(*schema)});
    }
    return table;
}

bool IsSchemaPresent(const SchemaPresence& sp, const ECS::World& world, ECS::EntityHandle handle)
{
    return sp.TypeId != 0 ? world.HasComponent(handle, sp.TypeId)
                          : sp.Schema->IsPresent(world, handle);
}

// Match the reflection fallback used by the scene writer for unhandled components.
void AppendReflectionSchemas(const ECS::Archetype& archetype, std::vector<const Scene::ISceneComponentSchema*>& out)
{
    for (ECS::ComponentTypeId typeId : archetype.GetSignature().GetComponents())
    {
        // A reflected schema without an authored asset slot would copy the component for every row
        // only to reject all of its fields. Filter once for the whole archetype.
        if (!std::ranges::any_of(ECS::ComponentFieldRegistry::Get(typeId), [](const ECS::FieldInfo& field) {
                return field.Type == ECS::FieldTypeId::AssetGuid &&
                       !ECS::HasAnyFlag(field.Flags, ECS::FieldFlags::Transient);
            }))
            continue;
        if (const auto* schema = Scene::SceneSchemaRegistry::ReflectionSchemaForUnhandledType(typeId))
            out.push_back(schema);
    }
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

struct MissingAssetScan
{
    ECS::World& World;
    AssetRegistry& Registry;
    const ECS::UnresolvedComponentStore* Unresolved;
    std::unordered_map<GUID, std::string> LastKnownPaths;
    std::vector<MissingAssetEntry> Entries;
    std::unordered_set<GUID> MissingGuids;
    std::unordered_set<GUID> AuthoredGuids;
    FlatSet<GUID> ReferencedGuids;
    ECS::EntityHandle Entity;
    const Scene::ISceneComponentSchema* Schema = nullptr;

    void RecordReference(const GUID& guid, AssetType type,
                         std::string_view authoredPath, std::string_view propertyName)
    {
        if (guid.IsNull() || !AuthoredGuids.insert(guid).second)
            return;
        const GUID canonical = Registry.ResolveGuid(guid);
        if (!ReferencedGuids.Insert(canonical))
            return;
        AssetMetadata metadata;
        if (Registry.TryGetAssetMetadata(canonical, metadata))
            return;
        MissingGuids.insert(canonical);

        MissingAssetEntry entry{};
        entry.Guid = canonical;
        entry.Type = type;
        entry.AuthoredPath.assign(authoredPath);
        if (const std::string* recorded = Unresolved ? Unresolved->FindUnresolvedReference(canonical.ToString()) : nullptr;
            recorded && !recorded->empty())
            entry.LastKnownPath = *recorded;
        else if (const auto tombstone = LastKnownPaths.find(canonical); tombstone != LastKnownPaths.end())
            entry.LastKnownPath = tombstone->second;
        if (const auto* tag = World.GetComponent<Components::SceneEntityTag>(Entity))
            entry.EntityTag.assign(tag->View());
        entry.ComponentName.assign(Schema->GetComponentName());
        entry.PropertyName.assign(propertyName);
        Entries.push_back(std::move(entry));
    }
};
} // namespace

bool MissingAssetTracker::Rescan(ECS::World& world, AssetRegistry& registry)
{
    Scene::EnsureBuiltInSchemasRegistered();
    const std::vector<SchemaPresence> presence =
        BuildPresenceTable(Scene::SceneSchemaRegistry::GetAllSorted());

    MissingAssetScan scan{world, registry, world.TryGetUnresolvedComponents()};
    // Load tombstones once. A path preserved by the scene takes precedence over a tombstone.
    const std::filesystem::path assetRoot = registry.GetAssetRoot();
    for (const auto& missing : registry.GetMissingAssets())
    {
        std::error_code error;
        const auto relativePath = std::filesystem::relative(missing.lastKnownPath, assetRoot, error);
        scan.LastKnownPaths.emplace(missing.guid,
            (error || relativePath.empty()) ? missing.lastKnownPath.string() : relativePath.string());
    }

    const Scene::ISceneComponentSchema::AssetRefVisitor visitor =
        [&scan](const GUID& guid, AssetType type, std::string_view authoredPath, std::string_view propertyName)
        {
            scan.RecordReference(guid, type, authoredPath, propertyName);
        };

    std::vector<const Scene::ISceneComponentSchema*> candidates;
    for (auto* archetype : world.GetAllArchetypes())
    {
        if (!archetype)
            continue;

        const auto& signature = archetype->GetSignature();
        if (signature.Contains(ECS::GetComponentTypeId<ECS::PendingActivation>()))
            continue;
        candidates.clear();
        // Mapped schemas are present on every entity in this archetype.
        for (const auto& presenceEntry : presence)
            if (presenceEntry.TypeId == 0 || signature.Contains(presenceEntry.TypeId))
                candidates.push_back(presenceEntry.Schema);
        AppendReflectionSchemas(*archetype, candidates);
        if (candidates.empty())
            continue;

        for (const auto handle : archetype->CollectEntities())
        {
            if (!handle.IsValid() || !world.IsValid(handle))
                continue;
            scan.Entity = handle;
            for (const auto* candidate : candidates)
            {
                scan.Schema = candidate;
                candidate->EnumerateAssetReferences(world, handle, visitor);
            }
        }
    }

    bool missingSetChanged = false;
    {
        std::scoped_lock lock(m_Mutex);
        missingSetChanged = scan.MissingGuids != m_MissingGuids;
        m_Entries = std::move(scan.Entries);
        m_MissingGuids = std::move(scan.MissingGuids);
        m_ReferencedGuids = std::move(scan.ReferencedGuids);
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
        reflected.clear();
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
                                             schema->GetComponentName(), prop, handle.Bits(), err);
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
