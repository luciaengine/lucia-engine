#include "MissingAssetTracker.h"

#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Core/CpuProfiler.h"
#include "Components/RuntimeOnlyEntity.h"
#include "Components/SceneEntityTag.h"
#include "Core/DeferredActionQueue.h"
#include "Core/Engine.h"
#include "ECS/Component/ComponentFieldRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/UnresolvedComponentStore.h"
#include "ECS/World.h"
#include "EditorChangeNotifications.h"
#include "EditorContext.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Engine/Rendering/RenderServices.h"
#include "Logger/Logger.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <span>
#include <string_view>
#include <system_error>
#include <utility>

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

// The schemas of one archetype, resolved once for all of its entities.
struct ArchetypeSchemas
{
    // A mapped component of the signature, or a reflected one: each entity of the archetype has it.
    std::vector<const Scene::ISceneComponentSchema*> OnEveryEntity;
    // A schema with no ECS mapping: each entity answers IsPresent for itself.
    std::vector<const Scene::ISceneComponentSchema*> AskEachEntity;
};

void CollectArchetypeSchemas(const std::vector<SchemaPresence>& presence, const ECS::Archetype& archetype,
                             ArchetypeSchemas& out)
{
    out.OnEveryEntity.clear();
    out.AskEachEntity.clear();
    const auto& signature = archetype.GetSignature();
    for (const SchemaPresence& entry : presence)
    {
        if (entry.TypeId == 0)
            out.AskEachEntity.push_back(entry.Schema);
        else if (signature.Contains(entry.TypeId))
            out.OnEveryEntity.push_back(entry.Schema);
    }
    AppendReflectionSchemas(archetype, out.OnEveryEntity);
}

// Calls `visit` for each schema of `schemas` that `handle` has.
template <class Visit>
void ForEachEntitySchema(const ArchetypeSchemas& schemas, const ECS::World& world, ECS::EntityHandle handle,
                         Visit&& visit)
{
    for (const auto* schema : schemas.OnEveryEntity)
        visit(*schema);
    for (const auto* schema : schemas.AskEachEntity)
        if (schema->IsPresent(world, handle))
            visit(*schema);
}

// What one rescan reads for every reference. All are borrowed for the time of the walk.
struct RescanSources
{
    const AssetRegistry& Registry;
    const ECS::UnresolvedComponentStore* Unresolved = nullptr; // null when the world recorded no unresolved data
    const FlatMap<GUID, std::string>& LastKnownPaths;          // tombstone path by GUID, relative to the asset root
};

// What one rescan collects from the world.
struct RescanResult
{
    std::vector<MissingAssetEntry> Entries; // one for each missing GUID, from its first reference
    FlatSet<GUID> MissingGuids;
    FlatSet<GUID> ReferencedGuids; // every GUID that a component references, missing or not
    FlatSet<GUID> AuthoredGuids;   // the GUIDs as written, before alias resolution: a repeat is checked once
    size_t EntityCount = 0;
    size_t ReferenceCount = 0; // references with a GUID that is not null
};

// Records one asset reference of `componentName` on `entity`. Each GUID is checked once in a rescan, and a missing
// GUID gets one entry, from its first reference.
void RecordReference(RescanResult& result, const RescanSources& sources, const ECS::World& world,
                     ECS::EntityHandle entity, std::string_view componentName, const GUID& guid, AssetType type,
                     std::string_view authoredPath, std::string_view propertyName)
{
    if (guid.IsNull())
        return;
    ++result.ReferenceCount;
    if (!result.AuthoredGuids.Insert(guid))
        return;
    const GUID canonical = sources.Registry.ResolveGuid(guid);
    if (!result.ReferencedGuids.Insert(canonical))
        return;
    if (!Engine::Renderer::PrimitiveGenerator::BuiltInAssetName(canonical).empty())
        return; // An engine built-in has no file and no registry row, and is never missing.
    if (EngineCore::GetInstance().IsInitialized())
    {
        if (const auto* rs = EngineCore::GetInstance().GetRenderServices())
        {
            if ((type == AssetType::Material || type == AssetType::Unknown) &&
                rs->Materials().Registry().Find(canonical) != nullptr)
                return; // Live runtime-registered material has no file or registry row.
            if ((type == AssetType::Model || type == AssetType::Unknown) &&
                rs->GetMeshGPURegistry().FindByKey(Rendering::MeshGPUKey{canonical, 0u}) != nullptr)
                return; // Live runtime-registered mesh has no file or registry row.
        }
    }
    AssetMetadata metaUnused;
    if (sources.Registry.TryGetAssetMetadata(canonical, metaUnused))
        return; // Known to the registry — not missing.
    result.MissingGuids.Insert(canonical);

    MissingAssetEntry e{};
    e.Guid = canonical;
    e.Type = type;
    e.AuthoredPath = std::string(authoredPath);
    if (const std::string* recorded =
            sources.Unresolved ? sources.Unresolved->FindUnresolvedReference(canonical.ToString()) : nullptr;
        recorded && !recorded->empty())
        e.LastKnownPath = *recorded;
    else if (const std::string* tomb = sources.LastKnownPaths.Find(canonical))
        e.LastKnownPath = *tomb;
    if (const auto* tag = world.GetComponent<Components::SceneEntityTag>(entity))
        e.EntityTag.assign(tag->View());
    e.ComponentName = std::string(componentName);
    e.PropertyName = std::string(propertyName);
    result.Entries.push_back(std::move(e));
}

// Sets each property of `schema` on `handle` that references `guid` to the null GUID. Returns the count.
size_t ClearSchemaReferencesTo(ECS::World& world, ECS::EntityHandle handle, const Scene::ISceneComponentSchema& schema,
                               const GUID& guid)
{
    // The property names are collected first: a write during the enumeration would invalidate the schema's walk.
    std::vector<std::string> propertiesToClear;
    schema.EnumerateAssetReferences(world, handle,
        [&propertiesToClear, &guid](const GUID& referenced, AssetType, std::string_view, std::string_view propertyName)
        {
            if (referenced == guid)
                propertiesToClear.emplace_back(propertyName);
        });
    size_t cleared = 0;
    Scene::SceneReadContext readContext{};
    for (const std::string& property : propertiesToClear)
    {
        std::string error;
        if (schema.ApplyProperty(world, handle, readContext, property, "0", &error))
            ++cleared;
        else
            Logger::Log::Warning("MissingAssetTracker: failed to clear "
                                 "{}.{} on entity {}: {}",
                                 schema.GetComponentName(), property, handle.ToString(), error);
    }
    return cleared;
}
} // namespace

bool MissingAssetTracker::Rescan(ECS::World& world, AssetRegistry& registry)
{
    GE_CPU_PROFILE_SCOPE("MissingAssetTracker.Rescan");
    Scene::EnsureBuiltInSchemasRegistered();
    const std::vector<SchemaPresence> presence =
        BuildPresenceTable(Scene::SceneSchemaRegistry::GetAllSorted());

    RescanResult result;

    // Two path sources, weakest last. The scene's authored path (recorded on the
    // world at load, since components keep only the GUID) names what the
    // reference asked for; the registry's tombstone names what this project last
    // had on disk for that GUID. The tombstones are built once per rescan —
    // GetMissingAssets enumerates the whole store, so it must not run per
    // reference.
    const std::filesystem::path assetRoot = registry.GetAssetRoot();
    FlatMap<GUID, std::string> lastKnownPaths;
    for (const auto& missing : registry.GetMissingAssets())
    {
        if (lastKnownPaths.Contains(missing.guid))
            continue;
        std::error_code error;
        const std::filesystem::path relativePath = std::filesystem::relative(missing.lastKnownPath, assetRoot, error);
        lastKnownPaths.InsertOrAssign(missing.guid,
                                      (error || relativePath.empty()) ? missing.lastKnownPath.string() : relativePath.string());
    }
    const RescanSources sources{registry, world.TryGetUnresolvedComponents(), lastKnownPaths};

    // The visitor is built once: the cursor names the entity and the schema that the walk is at.
    ECS::EntityHandle cursorEntity;
    const Scene::ISceneComponentSchema* cursorSchema = nullptr;
    const Scene::ISceneComponentSchema::AssetRefVisitor visitor =
        [&result, &sources, &world, &cursorEntity, &cursorSchema](const GUID& guid, AssetType type,
                                                                  std::string_view authoredPath,
                                                                  std::string_view propertyName)
        {
            RecordReference(result, sources, world, cursorEntity, cursorSchema->GetComponentName(), guid, type,
                            authoredPath, propertyName);
        };

    ArchetypeSchemas schemas;
    for (auto* archetype : world.GetAllArchetypes())
    {
        if (!archetype)
            continue;

        const auto& signature = archetype->GetSignature();
        if (signature.Contains(ECS::GetComponentTypeId<ECS::PendingActivation>()))
            continue;
        if (signature.Contains(ECS::GetComponentTypeId<Components::RuntimeOnlyEntity>()))
            continue;
        CollectArchetypeSchemas(presence, *archetype, schemas);

        for (const auto handle : archetype->CollectEntities())
        {
            if (!handle.IsValid() || !world.IsValid(handle))
                continue;
            ++result.EntityCount;
            cursorEntity = handle;
            ForEachEntitySchema(schemas, world, handle,
                                [&world, &visitor, &cursorSchema, handle](const Scene::ISceneComponentSchema& schema)
                                {
                                    cursorSchema = &schema;
                                    schema.EnumerateAssetReferences(world, handle, visitor);
                                });
        }
    }

    const size_t missingCount = result.Entries.size();
    bool missingSetChanged = false;
    {
        std::scoped_lock lock(m_Mutex);
        missingSetChanged = !std::ranges::equal(result.MissingGuids, m_MissingGuids);
        m_Entries = std::move(result.Entries);
        m_MissingGuids = std::move(result.MissingGuids);
        m_ReferencedGuids = std::move(result.ReferencedGuids);
        ++m_Version;
    }
    m_ResultIsFromPlayStart = false;
    Logger::Log::Info("MissingAssetTracker: rescan complete — {} missing asset reference(s). Walked {} reference(s) of {} entity(ies).",
                      missingCount, result.ReferenceCount, result.EntityCount);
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
            return m_ReferencedGuids.Contains(guid) || m_MissingGuids.Contains(guid) ||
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
    ArchetypeSchemas schemas;
    auto archetypes = world.GetAllArchetypes();
    for (auto* arch : archetypes)
    {
        if (!arch)
            continue;
        CollectArchetypeSchemas(presence, *arch, schemas);
        for (const auto& handle : arch->CollectEntities())
        {
            if (!handle.IsValid() || !world.IsValid(handle))
                continue;
            ForEachEntitySchema(schemas, world, handle,
                                [&world, &guid, &cleared, handle](const Scene::ISceneComponentSchema& schema)
                                { cleared += ClearSchemaReferencesTo(world, handle, schema, guid); });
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

MissingAssetTracker::~MissingAssetTracker()
{
    if (m_Notifications)
        m_Notifications->Unsubscribe(m_StructureSubscription);
}

void MissingAssetTracker::Bind(EditorContext* context, DeferredActionQueue* preUiActions)
{
    m_BoundContext = context;
    m_PreUiActions = preUiActions;
    m_FilesChanged.Reset();
    if (m_Notifications)
        m_Notifications->Unsubscribe(m_StructureSubscription);
    m_Notifications = nullptr;
    m_StructureSubscription = {};
    if (context && context->Assets)
        m_FilesChanged = context->Assets->FilesChanged.Subscribe([this](std::span<const GUID> changed) { OnFilesChanged(changed); });
    if (context && context->ChangeNotifications)
    {
        m_Notifications = context->ChangeNotifications;
        m_StructureSubscription = m_Notifications->SubscribeWorldStructureChanged(
            [this](const Editor::EditorChangeNotifications::WorldStructureChangedEvent& change) { OnWorldStructureChanged(change); });
    }
}

void MissingAssetTracker::OnWorldStructureChanged(const Editor::EditorChangeNotifications::WorldStructureChangedEvent& change)
{
    using StructureChange = Editor::EditorChangeNotifications::StructureChange;
    if (!change.world)
        return;
    switch (change.change)
    {
    case StructureChange::EnableState:
        // An entity switched on or off keeps its components, so it keeps its asset references.
        return;
    case StructureChange::PlayBegan:
        // The list is the list of the scene that is edited: the entities that the game makes are not scanned.
        m_ResultIsFromPlayStart = true;
        return;
    case StructureChange::PlayEnded:
        // Stop restores the scene of before Play, and the last scan before Play is correct for it.
        // A scan during Play read the Play world: only then is the restored scene scanned.
        if (std::exchange(m_ResultIsFromPlayStart, false))
            return;
        break;
    case StructureChange::Composition:
        break;
    }
    RescanActive();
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
        m_MissingGuids.Clear();
        m_ReferencedGuids.Clear();
        ++m_Version;
    }
    m_ResultIsFromPlayStart = false;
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
    return m_MissingGuids.Contains(guid);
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
