#include "ProcgenDungeonSceneSchema.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ProcgenDungeonComponent.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine::ProcgenDungeons
{
namespace
{

bool ParseBool(std::string_view value, bool& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind != Scene::SceneValueKind::Bool)
    {
        if (outError) *outError = "Expected true or false";
        return false;
    }
    out = v.BoolValue;
    return true;
}

bool ParseInt(std::string_view value, int32_t& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind == Scene::SceneValueKind::Int)
    {
        out = static_cast<int32_t>(v.IntValue);
        return true;
    }
    if (v.Kind == Scene::SceneValueKind::Float)
    {
        out = static_cast<int32_t>(std::llround(v.FloatValue));
        return true;
    }
    if (outError) *outError = "Expected integer";
    return false;
}

bool ParseFloat(std::string_view value, float& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind == Scene::SceneValueKind::Float)
    {
        out = static_cast<float>(v.FloatValue);
        return true;
    }
    if (v.Kind == Scene::SceneValueKind::Int)
    {
        out = static_cast<float>(v.IntValue);
        return true;
    }
    if (outError) *outError = "Expected number";
    return false;
}

class ProcgenDungeonSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "ProcgenDungeon"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::ProcgenDungeon>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::ProcgenDungeon>(entity);
    }

    void Serialize(const ECS::World& world, ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::ProcgenDungeon>(entity);
        if (!comp)
            return;

        outLines.push_back("ProcgenDungeon.mode = " + std::to_string(static_cast<int>(comp->Mode)));
        outLines.push_back(std::string("ProcgenDungeon.markDoors = ") + (comp->MarkDoors ? "true" : "false"));
        outLines.push_back(std::string("ProcgenDungeon.castsShadows = ") + (comp->CastsShadows ? "true" : "false"));
        outLines.push_back("ProcgenDungeon.seed = " + std::to_string(comp->Seed));
        outLines.push_back("ProcgenDungeon.mapWidth = " + std::to_string(comp->MapWidth));
        outLines.push_back("ProcgenDungeon.mapHeight = " + std::to_string(comp->MapHeight));
        outLines.push_back("ProcgenDungeon.targetRooms = " + std::to_string(comp->TargetRooms));
        outLines.push_back("ProcgenDungeon.loopEdgeRatio = " + Scene::FormatFloat(comp->LoopEdgeRatio));
        outLines.push_back("ProcgenDungeon.cavernFill = " + Scene::FormatFloat(comp->CavernFill));
        outLines.push_back("ProcgenDungeon.cavernIterations = " + std::to_string(comp->CavernIterations));
        outLines.push_back("ProcgenDungeon.tileSize = " + Scene::FormatFloat(comp->TileSize));
        outLines.push_back("ProcgenDungeon.wallHeight = " + Scene::FormatFloat(comp->WallHeight));
        outLines.push_back("ProcgenDungeon.floorThickness = " + Scene::FormatFloat(comp->FloorThickness));
        outLines.push_back("ProcgenDungeon.revision = " + std::to_string(comp->Revision));
    }

    bool ApplyProperty(ECS::World& world, ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property, std::string_view value,
                       std::string* outError) const override
    {
        Components::ProcgenDungeon comp{};
        if (const auto* existing = world.GetComponent<Components::ProcgenDungeon>(entity))
            comp = *existing;

        std::string key;
        key.reserve(property.size());
        for (unsigned char c : property)
            key.push_back(static_cast<char>(std::tolower(c)));

        bool ok = true;
        if (key == "mode")
        {
            int32_t raw = 0;
            ok = ParseInt(value, raw, outError);
            if (ok) comp.Mode = static_cast<uint8_t>(std::clamp(raw, 0, 2));
        }
        else if (key == "markdoors")
            ok = ParseBool(value, comp.MarkDoors, outError);
        else if (key == "castsshadows")
            ok = ParseBool(value, comp.CastsShadows, outError);
        else if (key == "seed")
            ok = ParseInt(value, comp.Seed, outError);
        else if (key == "mapwidth")
            ok = ParseInt(value, comp.MapWidth, outError);
        else if (key == "mapheight")
            ok = ParseInt(value, comp.MapHeight, outError);
        else if (key == "targetrooms")
            ok = ParseInt(value, comp.TargetRooms, outError);
        else if (key == "loopedgeratio")
            ok = ParseFloat(value, comp.LoopEdgeRatio, outError);
        else if (key == "cavernfill")
            ok = ParseFloat(value, comp.CavernFill, outError);
        else if (key == "caverniterations")
            ok = ParseInt(value, comp.CavernIterations, outError);
        else if (key == "tilesize")
            ok = ParseFloat(value, comp.TileSize, outError);
        else if (key == "wallheight")
            ok = ParseFloat(value, comp.WallHeight, outError);
        else if (key == "floorthickness")
            ok = ParseFloat(value, comp.FloorThickness, outError);
        else if (key == "revision")
        {
            int32_t raw = 1;
            ok = ParseInt(value, raw, outError);
            if (ok && raw > 0) comp.Revision = static_cast<uint32_t>(raw);
        }
        else
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        SanitizeDungeonComponent(comp);
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::ProcgenDungeon{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::ProcgenDungeon>(entity);
        return true;
    }
};

} // namespace

void RegisterProcgenDungeonSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::ProcgenDungeon>("ProcgenDungeon");
    if (Scene::SceneSchemaRegistry::HasRegistered("ProcgenDungeon"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<ProcgenDungeonSceneSchema>());
}

} // namespace GameEngine::ProcgenDungeons
