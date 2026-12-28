#include "VoxelWorldSceneSchema.h"

#include "VoxelWorldComponent.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine::VoxelWorld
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
        if (outError)
            *outError = "Expected true or false";
        return false;
    }
    out = v.BoolValue;
    return true;
}

bool ParseInt(std::string_view value, std::int32_t& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind == Scene::SceneValueKind::Int)
    {
        out = static_cast<std::int32_t>(v.IntValue);
        return true;
    }
    if (v.Kind == Scene::SceneValueKind::Float)
    {
        out = static_cast<std::int32_t>(std::llround(v.FloatValue));
        return true;
    }
    if (outError)
        *outError = "Expected integer";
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
    if (outError)
        *outError = "Expected number";
    return false;
}

bool ParsePreset(std::string_view value, Components::VoxelTerrainPreset& out, std::string* outError)
{
    std::int32_t raw = 0;
    if (ParseInt(value, raw, nullptr))
    {
        const int clamped = std::clamp(static_cast<int>(raw), 0, 3);
        out = static_cast<Components::VoxelTerrainPreset>(clamped);
        return true;
    }

    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind != Scene::SceneValueKind::String && v.Kind != Scene::SceneValueKind::Identifier)
    {
        if (outError)
            *outError = "Expected terrain preset name (Hills, Caves, Terrace, Islands) or integer 0..3";
        return false;
    }

    std::string lower;
    lower.reserve(v.StringValue.size());
    for (unsigned char c : v.StringValue)
        lower.push_back(static_cast<char>(std::tolower(c)));

    if (lower == "hills")
        out = Components::VoxelTerrainPreset::Hills;
    else if (lower == "caves")
        out = Components::VoxelTerrainPreset::Caves;
    else if (lower == "terrace")
        out = Components::VoxelTerrainPreset::Terrace;
    else if (lower == "islands")
        out = Components::VoxelTerrainPreset::Islands;
    else
    {
        if (outError)
            *outError = "Unknown terrain preset: " + v.StringValue;
        return false;
    }
    return true;
}

class VoxelWorldVolumeSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "VoxelWorldVolume"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::VoxelWorldVolume>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::VoxelWorldVolume>(entity);
    }

    void Serialize(const ECS::World& world, ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::VoxelWorldVolume>(entity);
        if (!comp)
            return;

        outLines.push_back("VoxelWorldVolume.seed = " + std::to_string(comp->Seed));
        outLines.push_back("VoxelWorldVolume.width = " + std::to_string(comp->Width));
        outLines.push_back("VoxelWorldVolume.height = " + std::to_string(comp->Height));
        outLines.push_back("VoxelWorldVolume.depth = " + std::to_string(comp->Depth));
        outLines.push_back("VoxelWorldVolume.voxelScale = " + Scene::FormatFloat(comp->VoxelScale));
        outLines.push_back("VoxelWorldVolume.terrainPreset = " +
                           Scene::FormatQuoted(Components::VoxelTerrainPresetLabel(comp->TerrainPreset)));
        outLines.push_back("VoxelWorldVolume.surfaceThreshold = " +
                           Scene::FormatFloat(comp->SurfaceThreshold));
        outLines.push_back(std::string("VoxelWorldVolume.greedyMeshing = ") +
                           (comp->GreedyMeshing ? "true" : "false"));
        outLines.push_back(std::string("VoxelWorldVolume.generateCollider = ") +
                           (comp->GenerateCollider ? "true" : "false"));
    }

    bool ApplyProperty(ECS::World& world, ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property, std::string_view value,
                       std::string* outError) const override
    {
        Components::VoxelWorldVolume comp{};
        Scene::CopyStoredComponent(comp, world.GetComponent<Components::VoxelWorldVolume>(entity));

        std::string key;
        key.reserve(property.size());
        for (unsigned char c : property)
            key.push_back(static_cast<char>(std::tolower(c)));

        bool ok = true;
        if (key == "seed")
            ok = ParseInt(value, comp.Seed, outError);
        else if (key == "width")
            ok = ParseInt(value, comp.Width, outError);
        else if (key == "height")
            ok = ParseInt(value, comp.Height, outError);
        else if (key == "depth")
            ok = ParseInt(value, comp.Depth, outError);
        else if (key == "voxelscale")
            ok = ParseFloat(value, comp.VoxelScale, outError);
        else if (key == "terrainpreset")
            ok = ParsePreset(value, comp.TerrainPreset, outError);
        else if (key == "surfacethreshold")
            ok = ParseFloat(value, comp.SurfaceThreshold, outError);
        else if (key == "greedymeshing")
            ok = ParseBool(value, comp.GreedyMeshing, outError);
        else if (key == "generatecollider")
            ok = ParseBool(value, comp.GenerateCollider, outError);
        else
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;

        Components::SanitizeVoxelWorldVolume(comp);
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::VoxelWorldVolume{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::VoxelWorldVolume>(entity);
        return true;
    }
};

} // namespace

void RegisterVoxelWorldSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::VoxelWorldVolume>("VoxelWorldVolume");
    if (Scene::SceneSchemaRegistry::HasRegistered("VoxelWorldVolume"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<VoxelWorldVolumeSceneSchema>());
}

} // namespace GameEngine::VoxelWorld
