#pragma once

#include "ECS/ECSTemplates.h"
#include "Gameplay/GameplayTagMessages.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

namespace GameEngine::Scene
{
class GameplayTagSchema final : public ISceneComponentSchema
{
  public:
    std::string_view GetComponentName() const override { return "GameplayTags"; }

    void Serialize(const ECS::World& world, ECS::EntityHandle entity, const SceneWriteContext&,
                   std::vector<std::string>& lines) const override
    {
        if (const auto* tags = world.GetComponent<Components::GameplayTags>(entity))
            lines.push_back("GameplayTags.Names = " + FormatQuoted(FixedStringView(tags->Names)));
    }

    bool ApplyProperty(ECS::World& world, ECS::EntityHandle entity, const SceneReadContext& context,
                       std::string_view property, std::string_view value, std::string* error) const override
    {
        if (!EqualsIgnoreCase(property, "Names"))
            return ReportUnknownField(context, GetComponentName(), property, error);
        std::string names;
        Components::GameplayTags tags{};
        if (!ParseQuotedString(value, names) || !tags.TryAssign(names))
        {
            if (error)
                *error = "Use space-separated dotted tags with letters, digits or underscores, up to 255 bytes total.";
            return false;
        }
        auto& registry = world.GetOrCreateResource<GameplayTagMessages>().Registry();
        if (!registry.RegisterCollection(tags))
        {
            if (error)
                *error = "A tag ID conflicts with another registered name. Rename one tag.";
            return false;
        }
        world.AddComponentImmediate(entity, tags);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string*) const override
    {
        world.AddComponentImmediate(entity, Components::GameplayTags{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::GameplayTags>(entity);
        return true;
    }
};
}
