#include "ProcThreeTreeDragPayload.h"

#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "ProcThreeTreeComponent.h"
#include "ProcThreeTreeRuntime.h"
#include "SceneView/SceneViewport/SceneViewportDropRegistry.h"
#include "UI/Interaction/DropTarget.h"

#include <algorithm>

namespace GameEngine::ProcThreeTreeEditor
{

std::vector<ECS::EntityHandle> PerformDropLibrarySpecies(const Editor::SceneViewportCustomDrop& drop)
{
    const auto* payload = drop.Request.payload.TryGet<ProcThreeTreeLibraryDragPayload>();
    if (!payload || !drop.World)
        return {};

    std::vector<std::string> speciesToSpawn;
    if (!payload->SpeciesList.empty())
        speciesToSpawn = payload->SpeciesList;
    else if (!payload->Species.empty())
        speciesToSpawn.push_back(payload->Species);
    if (speciesToSpawn.empty())
        return {};

    const std::string overrides = payload->Variant.empty()
        ? std::string("{}")
        : (std::string("{\"habit\":\"") + payload->Variant + "\",\"variant\":\"" + payload->Variant + "\"}");

    int32_t nextOrder = 0;
    drop.World->Query<ECS::Read<Components::HierarchyOrder>>().IncludeDisabled().Each(
        [&](ECS::EntityHandle, const Components::HierarchyOrder& order) {
            nextOrder = std::max(nextOrder, order.order + 1);
        });

    std::vector<ECS::EntityHandle> spawned;
    spawned.reserve(speciesToSpawn.size());
    for (size_t i = 0; i < speciesToSpawn.size(); ++i)
    {
        const std::string& species = speciesToSpawn[i];
        if (species.empty())
            continue;
        std::string recipeJson = i < payload->Recipes.size() ? payload->Recipes[i] : std::string{};
        std::string err;
        if (recipeJson.empty() &&
            !ProcThreeTree::ProcThreeTreeRuntime::Get().GetRecipeDefaults(species, overrides, recipeJson, err))
            recipeJson = "{\"species\":\"" + species + "\",\"seed\":334}";

        ECS::EntityHandle entity = drop.World->CreateEntity();
        // The receiving tool may reparent the result and snapshot this drop
        // for history before the next deferred command playback.
        drop.World->AddComponentImmediate(entity, Components::MakeName(species));
        Mathematics::WorldPosition pos = drop.DropPosition;
        pos.X += static_cast<double>(i) * 3.0;
        drop.World->AddComponentImmediate<Components::Transform>(
            entity,
            Components::Transform::FromTRS(pos,
                                           Mathematics::Quaternion::Identity(),
                                           Mathematics::Vector3(1.0f, 1.0f, 1.0f)));
        Components::HierarchyOrder order{};
        order.order = nextOrder++;
        drop.World->AddComponentImmediate<Components::HierarchyOrder>(entity, order);

        Components::ProcThreeTree comp{};
        ProcThreeTree::SetRecipeJson(comp, recipeJson);
        drop.World->AddComponentImmediate<Components::ProcThreeTree>(entity, comp);
        spawned.push_back(entity);
    }
    return spawned;
}

} // namespace GameEngine::ProcThreeTreeEditor
