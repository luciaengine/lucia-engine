// InspectorUI::AddComponentSection remembers whether the user closed a section: the panel rebuilds
// on every selection change, undo and discrete edit, and a section that reopens on each rebuild is
// a section nobody can close. A caller that reacts to the toggle passes its own handler, which must
// run without costing the section its memory.

#include <gtest/gtest.h>

#include "Components/Rendering/Camera.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/SurfaceAging.h"
#include "ECS/ECSTemplates.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Inspectors/ComponentSortOrder.h"
#include "Inspectors/InspectorComponent/InspectorComponentSection.h"
#include "PhysicsECS/Components/BoxColliderShape.h"
#include "PhysicsECS/Components/CapsuleColliderShape.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/Components/PhysicsCollider.h"
#include "PhysicsECS/Components/PhysicsColliderOwner.h"
#include "PhysicsECS/Components/PlaneColliderShape.h"
#include "PhysicsECS/Components/SphereColliderShape.h"
#include "UI/Controls/Foldout.h"
#include "UI/UIElement.h"

#include <string>

using GameEngine::Foldout;
using GameEngine::UIElement;

TEST(InspectorComponentSection, ACollapsedSectionStaysCollapsedAcrossARebuild)
{
    constexpr const char* kKey = "InspectorComponentSectionTests/Collapse";
    {
        UIElement root;
        Foldout* section = GameEngine::InspectorUI::AddComponentSection(&root, kKey, "Section", true);
        ASSERT_NE(section, nullptr);
        EXPECT_TRUE(section->IsExpanded()) << "a new section opens at its default";
        section->SetExpanded(false);
    }

    UIElement rebuilt;
    Foldout* section = GameEngine::InspectorUI::AddComponentSection(&rebuilt, kKey, "Section", true);
    ASSERT_NE(section, nullptr);
    EXPECT_FALSE(section->IsExpanded()) << "the rebuild reopened a section the user closed";
}

TEST(InspectorComponentSection, PhysicsComponentsSortBelowRenderingAndGenericComponents)
{
    using GameEngine::ECS::GetComponentTypeId;
    using GameEngine::Editor::InspectorComponentSortKey;
    namespace Components = GameEngine::Components;
    namespace ed = GameEngine::Editor;

    constexpr GameEngine::ECS::ComponentTypeId kGenericTypeId = 0xD100;
    constexpr GameEngine::ECS::ComponentTypeId kCustomPhysicsTypeId = 0xD101;
    ed::EditorComponentTraits physicsTraits;
    physicsTraits.InspectorCategory = "Physics";
    ed::EditorComponentTraitsRegistry::Get().Register(kCustomPhysicsTypeId, std::move(physicsTraits));

    const int meshRendererKey = InspectorComponentSortKey(GetComponentTypeId<Components::MeshRenderer>());
    const int cameraKey = InspectorComponentSortKey(GetComponentTypeId<Components::Camera>());
    const int lightKey = InspectorComponentSortKey(GetComponentTypeId<Components::Light>());
    const int surfaceAgingKey = InspectorComponentSortKey(GetComponentTypeId<Components::SurfaceAging>());
    const int genericKey = InspectorComponentSortKey(kGenericTypeId);

    const int bodyKey = InspectorComponentSortKey(GetComponentTypeId<Components::PhysicsBody>());
    const int colliderKey = InspectorComponentSortKey(GetComponentTypeId<Components::PhysicsCollider>());
    const int colliderOwnerKey = InspectorComponentSortKey(GetComponentTypeId<Components::PhysicsColliderOwner>());
    const int boxKey = InspectorComponentSortKey(GetComponentTypeId<Components::BoxColliderShape>());
    const int sphereKey = InspectorComponentSortKey(GetComponentTypeId<Components::SphereColliderShape>());
    const int planeKey = InspectorComponentSortKey(GetComponentTypeId<Components::PlaneColliderShape>());
    const int capsuleKey = InspectorComponentSortKey(GetComponentTypeId<Components::CapsuleColliderShape>());
    const int customPhysicsKey = InspectorComponentSortKey(kCustomPhysicsTypeId);

    EXPECT_LT(meshRendererKey, cameraKey);
    EXPECT_LT(cameraKey, lightKey);
    EXPECT_LT(lightKey, surfaceAgingKey);
    EXPECT_EQ(surfaceAgingKey, genericKey);
    EXPECT_LT(genericKey, bodyKey);
    EXPECT_LT(bodyKey, colliderKey);
    EXPECT_LT(colliderKey, colliderOwnerKey);
    EXPECT_LT(colliderOwnerKey, boxKey);
    EXPECT_LT(boxKey, sphereKey);
    EXPECT_LT(sphereKey, planeKey);
    EXPECT_LT(planeKey, capsuleKey);
    EXPECT_LT(capsuleKey, customPhysicsKey);
}
