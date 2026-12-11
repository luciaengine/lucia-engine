// Entities as a page sees them: ge_entity_create, ge_entity_destroy, ge_entity_parent,
// ge_entity_children, ge_entity_bounds, ge_entity_set_mesh and ge_transforms_set
// (Apps/WebLibrary/ts/src/abi.ts).

#include "AbiEntities.h"

#include "AbiErrors.h"
#include "AbiLifecycle.h"
#include "AbiQuery.h"
#include "WebLibraryApplication.h"

#include "Components/Hierarchy.h"
#include "Components/HierarchyQueries.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "Engine/Rendering/PrimitiveGenerator.h"

#include <emscripten/emscripten.h>

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <string_view>
#include <vector>

namespace GameEngine::WebLibrary
{

static_assert(kNoEntity == ECS::EntityHandle{}.Bits(), "the web interface's no-entity id is the core's invalid handle");
// A web entity id holds the whole Bits() of the handle.
static_assert(sizeof(ECS::EntityHandle) == sizeof(uint64_t), "a web entity id is EntityHandle::Bits(), whole");

ECS::World* WorldForCall(std::string_view call)
{
    if (RefuseAfterShutdown(call))
        return nullptr;
    ECS::World* world = EngineCore::GetInstance().GetPrimaryWorld();
    if (!world)
        SetLastError("{} was called before ge_create succeeded: there is no world yet.", call);
    return world;
}

bool ResolveEntity(const ECS::World& world, uint64_t id, std::string_view call, ECS::EntityHandle& outEntity)
{
    const ECS::EntityHandle entity = ECS::EntityHandle::FromBits(id);
    if (!entity.IsValid() || !world.IsValid(entity))
    {
        SetLastError("{}: entity {} does not exist (it was never created, or it was destroyed).", call,
                     entity.ToString());
        return false;
    }
    outEntity = entity;
    return true;
}

bool SetEntityParent(ECS::World& world, ECS::EntityHandle child, ECS::EntityHandle parent, std::string_view call)
{
    if (!parent.IsValid())
    {
        if (world.HasComponent<Components::Parent>(child))
            world.RemoveComponentImmediate<Components::Parent>(child);
        return true;
    }
    if (parent == child)
    {
        SetLastError("{}: an entity cannot be its own parent.", call);
        return false;
    }
    for (const ECS::EntityHandle descendant : Components::DescendantsOf(world, child))
    {
        if (descendant == parent)
        {
            SetLastError("{}: entity {} is a descendant of entity {}; parenting it there would make a cycle.", call,
                         parent.ToString(), child.ToString());
            return false;
        }
    }
    world.AddComponentImmediate(child, Components::Parent{parent});
    return true;
}

// The built-in mesh a page names, by PrimitiveGenerator::GuidFromName's spelling; null for any
// other name. A page gets the four solid primitives; the sprite plane is the editor's.
GUID PageMeshGuid(std::string_view name)
{
    using Engine::Renderer::PrimitiveGenerator;
    const GUID guid = PrimitiveGenerator::GuidFromName(name);
    const std::array<GUID, 4> pageMeshes = {PrimitiveGenerator::PlaneGuid(), PrimitiveGenerator::CubeGuid(),
                                            PrimitiveGenerator::SphereGuid(), PrimitiveGenerator::CapsuleGuid()};
    for (const GUID& mesh : pageMeshes)
        if (mesh == guid)
            return guid;
    return GUID::Null();
}

namespace
{

/// The entity handles of one ge_transforms_set call, kept across calls so a frame allocates nothing.
std::vector<ECS::EntityHandle>& TransformScratch()
{
    static std::vector<ECS::EntityHandle> entities;
    return entities;
}

} // namespace

} // namespace GameEngine::WebLibrary

using namespace GameEngine;
using namespace GameEngine::WebLibrary;

extern "C"
{

/// Creates an entity with an identity Transform; kNoEntity on failure.
EMSCRIPTEN_KEEPALIVE uint64_t ge_entity_create()
{
    const AbiCallScope scope("ge_entity_create");
    if (scope.Refused())
        return kNoEntity;
    if (RefuseWhileQueryRuns("ge_entity_create"))
        return kNoEntity;
    ECS::World* world = WorldForCall("ge_entity_create");
    if (!world)
        return kNoEntity;
    const ECS::EntityHandle entity = world->CreateEntity();
    if (!entity.IsValid())
    {
        SetLastError("ge_entity_create: the world could not create an entity.");
        return kNoEntity;
    }
    world->AddComponentImmediate(entity, Components::Transform{});
    return entity.Bits();
}

/// Writes the LocalBounds box (center, then half extents; six float32) to `out`. 1 when
/// written, 0 when the entity has no LocalBounds, kFailed otherwise.
EMSCRIPTEN_KEEPALIVE int32_t ge_entity_bounds(uint64_t entityId, float* out)
{
    const AbiCallScope scope("ge_entity_bounds");
    if (scope.Refused())
        return kFailed;
    ECS::World* world = WorldForCall("ge_entity_bounds");
    ECS::EntityHandle entity;
    if (!world || !ResolveEntity(*world, entityId, "ge_entity_bounds", entity))
        return kFailed;
    if (!out)
    {
        SetLastError("ge_entity_bounds needs an output buffer of six floats.");
        return kFailed;
    }
    const auto* bounds = world->GetComponent<Components::LocalBounds>(entity);
    if (!bounds)
        return 0;
    const auto& center = bounds->Box.center;
    const auto& extents = bounds->Box.halfExtents;
    const float values[6] = {center.x, center.y, center.z, extents.x, extents.y, extents.z};
    for (int i = 0; i < 6; ++i)
        out[i] = values[i];
    return 1;
}

/// Destroys the entity and its descendants.
EMSCRIPTEN_KEEPALIVE int32_t ge_entity_destroy(uint64_t entityId)
{
    const AbiCallScope scope("ge_entity_destroy");
    if (scope.Refused())
        return kFailed;
    if (RefuseWhileQueryRuns("ge_entity_destroy"))
        return kFailed;
    ECS::World* world = WorldForCall("ge_entity_destroy");
    ECS::EntityHandle entity;
    if (!world || !ResolveEntity(*world, entityId, "ge_entity_destroy", entity))
        return kFailed;
    std::vector<ECS::EntityHandle> doomed = Components::DescendantsOf(*world, entity);
    doomed.push_back(entity);
    for (const ECS::EntityHandle e : doomed)
        world->DestroyEntityImmediate(e);
    return kOk;
}

/// Writes the ids of the entity's direct children to `out`, at most `capacity` of them, and returns
/// how many it has (more than `capacity` means a larger buffer is needed); kFailed on failure.
EMSCRIPTEN_KEEPALIVE int32_t ge_entity_children(uint64_t entityId, uint64_t* out, uint32_t capacity)
{
    const AbiCallScope scope("ge_entity_children");
    if (scope.Refused())
        return kFailed;
    ECS::World* world = WorldForCall("ge_entity_children");
    ECS::EntityHandle entity;
    if (!world || !ResolveEntity(*world, entityId, "ge_entity_children", entity))
        return kFailed;
    if (!out && capacity > 0)
    {
        SetLastError("ge_entity_children needs an output buffer of {} entity ids.", capacity);
        return kFailed;
    }
    const std::vector<ECS::EntityHandle> children = Components::ChildrenOf(*world, entity);
    for (std::size_t i = 0; i < children.size() && i < capacity; ++i)
        out[i] = children[i].Bits();
    return static_cast<int32_t>(children.size());
}

/// Gives the entity a built-in mesh ("plane", "cube", "sphere" or "capsule", the unit-sized
/// primitives the renderer registers at start-up) drawn with the engine's default material: a
/// MeshRenderer bound to the registered GPU mesh and the mesh's LocalBounds, replacing any it had.
EMSCRIPTEN_KEEPALIVE int32_t ge_entity_set_mesh(uint64_t entityId, const char* meshName)
{
    const AbiCallScope scope("ge_entity_set_mesh");
    if (scope.Refused())
        return kFailed;
    constexpr const char* kCall = "ge_entity_set_mesh";
    ECS::World* world = WorldForCall(kCall);
    ECS::EntityHandle entity;
    if (!world || !ResolveEntity(*world, entityId, kCall, entity))
        return kFailed;
    const std::string_view name = meshName ? std::string_view(meshName) : std::string_view();
    const GUID meshGuid = PageMeshGuid(name);
    if (meshGuid.IsNull())
    {
        SetLastError("{}: '{}' is not a built-in mesh; use 'plane', 'cube', 'sphere' or 'capsule'.", kCall, name);
        return kFailed;
    }
    WebLibraryApplication* application = GetRunningApplication();
    Engine::Renderer::RenderServices* renderServices = application ? application->GetRenderServices() : nullptr;
    if (!renderServices)
    {
        SetLastError("{} needs the renderer that ge_create brings up.", kCall);
        return kFailed;
    }
    using Engine::Renderer::PrimitiveGenerator;
    world->AddComponentImmediate(entity, PrimitiveGenerator::MakePrimitiveMeshRenderer(
                                             renderServices, meshGuid, PrimitiveGenerator::DefaultMaterialGuid()));
    world->AddComponentImmediate(entity, PrimitiveGenerator::MakePrimitiveLocalBounds(renderServices, meshGuid));
    return kOk;
}

/// Reparents the entity; kNoEntity makes it a root.
EMSCRIPTEN_KEEPALIVE int32_t ge_entity_parent(uint64_t entityId, uint64_t parentId)
{
    const AbiCallScope scope("ge_entity_parent");
    if (scope.Refused())
        return kFailed;
    if (RefuseWhileQueryRuns("ge_entity_parent"))
        return kFailed;
    ECS::World* world = WorldForCall("ge_entity_parent");
    ECS::EntityHandle entity;
    if (!world || !ResolveEntity(*world, entityId, "ge_entity_parent", entity))
        return kFailed;
    ECS::EntityHandle parent;
    if (parentId != kNoEntity && !ResolveEntity(*world, parentId, "ge_entity_parent", parent))
        return kFailed;
    return SetEntityParent(*world, entity, parent, "ge_entity_parent") ? kOk : kFailed;
}

/// Writes the Transform of `count` entities: position i is positions[3i..3i+2] in meters and
/// basis i the column-major 3x3 at bases[9i..9i+8]. Every entity and value is checked before the
/// first write, so a refused call changes nothing.
EMSCRIPTEN_KEEPALIVE int32_t ge_transforms_set(const uint32_t* entityIds, uint32_t count, const double* positions,
                                               const float* bases)
{
    constexpr std::string_view kCall = "ge_transforms_set";
    constexpr std::size_t kBasisFloats = 9;
    const AbiCallScope scope(kCall);
    if (scope.Refused())
        return kFailed;
    if (RefuseWhileQueryRuns(kCall))
        return kFailed;
    ECS::World* world = WorldForCall(kCall);
    if (!world)
        return kFailed;
    if (count == 0)
        return kOk;
    if (!entityIds || !positions || !bases)
    {
        SetLastError("{} needs the entity ids, the positions and the bases of {} entities.", kCall, count);
        return kFailed;
    }
    const std::span<const double> positionValues(positions, std::size_t{count} * 3);
    const std::span<const float> basisValues(bases, std::size_t{count} * kBasisFloats);
    const auto isFinite = [](auto value) { return std::isfinite(value); };
    if (!std::all_of(positionValues.begin(), positionValues.end(), isFinite) ||
        !std::all_of(basisValues.begin(), basisValues.end(), isFinite))
    {
        SetLastError("{}: a position or basis value is not finite.", kCall);
        return kFailed;
    }
    std::vector<ECS::EntityHandle>& entities = TransformScratch();
    entities.resize(count);
    for (uint32_t i = 0; i < count; ++i)
    {
        if (!ResolveEntity(*world, entityIds[i], kCall, entities[i]))
            return kFailed;
        if (!world->GetComponent<Components::Transform>(entities[i]))
        {
            SetLastError("{}: entity {} has no Transform.", kCall, entityIds[i]);
            return kFailed;
        }
    }
    for (uint32_t i = 0; i < count; ++i)
    {
        Components::Transform* transform = world->GetComponentForWrite<Components::Transform>(entities[i]);
        transform->Position = {positionValues[3 * i], positionValues[3 * i + 1], positionValues[3 * i + 2]};
        transform->Basis = Mathematics::Matrix3x3(glm::make_mat3(basisValues.data() + kBasisFloats * i));
    }
    return kOk;
}

} // extern "C"
