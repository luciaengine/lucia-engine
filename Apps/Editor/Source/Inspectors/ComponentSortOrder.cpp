#include "Inspectors/ComponentSortOrder.h"

#include "Components/Animation/AnimatedNodeRef.h"
#include "Components/Animation/Animator.h"
#include "Components/Animation/ValueCurve.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/Camera.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/ReflectionProbe.h"
#include "Components/Rendering/SkinnedMeshRenderer.h"
#include "Components/Terrain/Terrain.h"
#include "Components/Terrain/TerrainGrass.h"
#include "Components/Terrain/TerrainModifierVolume.h"
#include "Components/Terrain/TerrainPlanetRelief.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Entities/EditorInspectorPseudoComponents.h"
#include "PhysicsECS/Components/BoxColliderShape.h"
#include "PhysicsECS/Components/CapsuleColliderShape.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/Components/PhysicsCollider.h"
#include "PhysicsECS/Components/PhysicsColliderOwner.h"
#include "PhysicsECS/Components/PlaneColliderShape.h"
#include "PhysicsECS/Components/SphereColliderShape.h"
#include "TerrainECS/TerrainModifierComponents.h"

namespace GameEngine::Editor
{

int InspectorComponentSortKey(ECS::ComponentTypeId typeId)
{
    // Stable, human-friendly ordering: core -> rendering -> everything else -> physics.
    static const ECS::ComponentTypeId transformId = ECS::GetComponentTypeId<Components::Transform>();
    static const ECS::ComponentTypeId nameId = ECS::GetComponentTypeId<Components::Name>();
    static const ECS::ComponentTypeId parentId = ECS::GetComponentTypeId<Components::Parent>();

    static const ECS::ComponentTypeId terrainId = ECS::GetComponentTypeId<Components::Terrain>();
    static const ECS::ComponentTypeId terrainReliefId = ECS::GetComponentTypeId<Components::TerrainPlanetRelief>();
    static const ECS::ComponentTypeId terrainGrassId = ECS::GetComponentTypeId<Components::TerrainGrass>();
    static const ECS::ComponentTypeId physicsBodyId = ECS::GetComponentTypeId<Components::PhysicsBody>();
    static const ECS::ComponentTypeId physicsColliderId = ECS::GetComponentTypeId<Components::PhysicsCollider>();
    static const ECS::ComponentTypeId physicsColliderOwnerId = ECS::GetComponentTypeId<Components::PhysicsColliderOwner>();
    static const ECS::ComponentTypeId boxColliderId = ECS::GetComponentTypeId<Components::BoxColliderShape>();
    static const ECS::ComponentTypeId sphereColliderId = ECS::GetComponentTypeId<Components::SphereColliderShape>();
    static const ECS::ComponentTypeId planeColliderId = ECS::GetComponentTypeId<Components::PlaneColliderShape>();
    static const ECS::ComponentTypeId capsuleColliderId = ECS::GetComponentTypeId<Components::CapsuleColliderShape>();

    static const ECS::ComponentTypeId meshRendererId = ECS::GetComponentTypeId<Components::MeshRenderer>();
    static const ECS::ComponentTypeId meshMaterialInspectorSectionId =
        ECS::GetComponentTypeId<MeshRendererMaterialInspectorSection>();
    static const ECS::ComponentTypeId skinnedMeshRendererId = ECS::GetComponentTypeId<Components::SkinnedMeshRenderer>();
    static const ECS::ComponentTypeId animatorId = ECS::GetComponentTypeId<Components::Animator>();
    static const ECS::ComponentTypeId valueCurveId = ECS::GetComponentTypeId<Components::ValueCurve>();
    static const ECS::ComponentTypeId animatedNodeRefId = ECS::GetComponentTypeId<Components::AnimatedNodeRef>();
    static const ECS::ComponentTypeId cameraId = ECS::GetComponentTypeId<Components::Camera>();
    static const ECS::ComponentTypeId lightId = ECS::GetComponentTypeId<Components::Light>();
    static const ECS::ComponentTypeId reflectionProbeId = ECS::GetComponentTypeId<Components::ReflectionProbe>();

    EditorComponentTraits traits;
    const bool hasTraits = EditorComponentTraitsRegistry::Get().TryGet(typeId, traits);
    if (hasTraits && traits.LeadsInspector)
        return -1;
    if (typeId == transformId)
        return 0;
    if (typeId == nameId)
        return 10;
    if (typeId == parentId)
        return 20;

    // Mesh/skinned renderer sit directly under Transform for primitive and
    // model entities. Terrain (mutually exclusive with MeshRenderer on the
    // same entity) shares the same slot.
    if (typeId == meshRendererId)
        return 30;
    if (typeId == meshMaterialInspectorSectionId)
        return 31;
    if (typeId == skinnedMeshRendererId)
        return 32;
    if (typeId == animatorId)
        return 33;
    if (typeId == valueCurveId)
        return 34;
    if (typeId == animatedNodeRefId)
        return 35;
    if (typeId == terrainId)
        return 37;
    if (typeId == terrainReliefId)
        return 38;
    if (typeId == terrainGrassId)
        return 39;

    // A modifier volume sits above the effects that stack inside it, so the
    // section order the user drags is already the stack order. Effects take
    // consecutive keys in canonical-list order, derived rather than restated, so
    // one added to ModifierEffectComponents sorts among its siblings with no
    // edit here.
    constexpr int kModifierVolumeSortKey = 50;
    constexpr int kFirstTerrainEffectSortKey = kModifierVolumeSortKey + 1;
    constexpr int kCameraSortKey = 120;
    static_assert(kFirstTerrainEffectSortKey
                          + static_cast<int>(TerrainECS::kTerrainEffectTypeCount)
                      <= kCameraSortKey,
                  "the terrain effect band grew into the camera's section slot: move the keys "
                  "below apart before adding another effect.");

    if (typeId == ECS::GetComponentTypeId<Components::TerrainModifierVolume>())
        return kModifierVolumeSortKey;
    int effectSortKey = kFirstTerrainEffectSortKey;
    for (const TerrainECS::TerrainEffectTypeInfo& info : TerrainECS::TerrainEffectTypes())
    {
        if (info.TypeId == typeId)
            return effectSortKey;
        ++effectSortKey;
    }

    if (typeId == cameraId)
        return kCameraSortKey;
    if (typeId == lightId)
        return 130;
    if (typeId == reflectionProbeId)
        return 140;

    // Physics components sit at the bottom of the Inspector below rendering and
    // general components while keeping body -> collider -> shapes order.
    if (typeId == physicsBodyId)
        return 2000;
    if (typeId == physicsColliderId)
        return 2001;
    if (typeId == physicsColliderOwnerId)
        return 2002;
    if (typeId == boxColliderId)
        return 2003;
    if (typeId == sphereColliderId)
        return 2004;
    if (typeId == planeColliderId)
        return 2005;
    if (typeId == capsuleColliderId)
        return 2006;
    if (hasTraits && traits.InspectorCategory == "Physics")
        return 2010;

    return 1000;
}

} // namespace GameEngine::Editor
