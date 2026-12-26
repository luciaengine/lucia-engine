#include "StylizedRenderingSceneSchema.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"
#include "StylizedRenderingComponent.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::StylizedRendering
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

bool ParseFloat(std::string_view value, float& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind == Scene::SceneValueKind::Float)
        return Scene::ClampFiniteFloat(static_cast<float>(v.FloatValue), out, -1.0e9f, 1.0e9f, outError);
    if (v.Kind == Scene::SceneValueKind::Int)
    {
        out = static_cast<float>(v.IntValue);
        return true;
    }
    if (outError)
        *outError = "Expected number";
    return false;
}

bool ParseInt(std::string_view value, int& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind == Scene::SceneValueKind::Int)
    {
        out = static_cast<int>(v.IntValue);
        return true;
    }
    if (v.Kind == Scene::SceneValueKind::Float)
    {
        out = static_cast<int>(std::llround(v.FloatValue));
        return true;
    }
    if (outError)
        *outError = "Expected integer";
    return false;
}

bool ParseString(std::string_view value, std::string& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind == Scene::SceneValueKind::String || v.Kind == Scene::SceneValueKind::Identifier)
    {
        out = std::move(v.StringValue);
        return true;
    }
    if (outError)
        *outError = "Expected string";
    return false;
}

bool ParseColor4(std::string_view value, float (&out)[4], std::string* outError)
{
    Scene::Float4 parsed{};
    if (!Scene::ParseFloat4(value, parsed))
    {
        if (outError)
            *outError = "Expected (r, g, b, a)";
        return false;
    }
    out[0] = parsed.X;
    out[1] = parsed.Y;
    out[2] = parsed.Z;
    out[3] = parsed.W;
    return true;
}

std::string ToLowerCopy(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    for (unsigned char c : text)
        out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}

class StylizedRenderingSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "StylizedRendering"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::StylizedRendering>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::StylizedRendering>(entity);
    }

    void Serialize(const ECS::World& world,
                   ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::StylizedRendering>(entity);
        if (!comp)
            return;

        outLines.push_back("StylizedRendering.mode = " + std::to_string(static_cast<int>(comp->Mode)));
        outLines.push_back("StylizedRendering.contourScaleFactor = " + Scene::FormatFloat(comp->ContourScaleFactor));
        outLines.push_back("StylizedRendering.contourColorThreshold = " + Scene::FormatFloat(comp->ContourColorThreshold));
        outLines.push_back("StylizedRendering.contourDominanceRatio = " + Scene::FormatFloat(comp->ContourDominanceRatio));
        outLines.push_back("StylizedRendering.contourEdgeBlendWidth = " + Scene::FormatFloat(comp->ContourEdgeBlendWidth));
        outLines.push_back("StylizedRendering.downsampleScaleFactor = " + Scene::FormatFloat(comp->DownsampleScaleFactor));
        outLines.push_back("StylizedRendering.downsampleContrastStrength = " + Scene::FormatFloat(comp->DownsampleContrastStrength));
        outLines.push_back("StylizedRendering.downsampleMaxGain = " + Scene::FormatFloat(comp->DownsampleMaxGain));
        outLines.push_back("StylizedRendering.downsampleNoiseFloor = " + Scene::FormatFloat(comp->DownsampleNoiseFloor));
        outLines.push_back(std::string("StylizedRendering.downsampleClampToUnit = ") + (comp->DownsampleClampToUnit ? "true" : "false"));
        outLines.push_back("StylizedRendering.upscaleScaleFactor = " + Scene::FormatFloat(comp->UpscaleScaleFactor));
        outLines.push_back("StylizedRendering.upscaleEdgeSensitivity = " + Scene::FormatFloat(comp->UpscaleEdgeSensitivity));
        outLines.push_back("StylizedRendering.upscaleDirectionalStretch = " + Scene::FormatFloat(comp->UpscaleDirectionalStretch));
        outLines.push_back("StylizedRendering.upscaleSharpness = " + Scene::FormatFloat(comp->UpscaleSharpness));
        outLines.push_back(std::string("StylizedRendering.upscaleEnableSharpening = ") + (comp->UpscaleEnableSharpening ? "true" : "false"));
        outLines.push_back("StylizedRendering.toonBands = " + std::to_string(comp->ToonBands));
        outLines.push_back("StylizedRendering.toonSoftness = " + Scene::FormatFloat(comp->ToonSoftness));
        outLines.push_back("StylizedRendering.toonShadowTint = " + Scene::FormatFloat4(
            comp->ToonShadowTint[0], comp->ToonShadowTint[1], comp->ToonShadowTint[2], comp->ToonShadowTint[3]));
        outLines.push_back("StylizedRendering.toonHighlightTint = " + Scene::FormatFloat4(
            comp->ToonHighlightTint[0], comp->ToonHighlightTint[1], comp->ToonHighlightTint[2], comp->ToonHighlightTint[3]));
        outLines.push_back("StylizedRendering.toonRimThreshold = " + Scene::FormatFloat(comp->ToonRimThreshold));
        outLines.push_back("StylizedRendering.toonRimStrength = " + Scene::FormatFloat(comp->ToonRimStrength));
        outLines.push_back("StylizedRendering.palettePreset = " + std::to_string(static_cast<int>(comp->PalettePreset)));
        outLines.push_back("StylizedRendering.paletteDitherStrength = " + Scene::FormatFloat(comp->PaletteDitherStrength));
        outLines.push_back(std::string("StylizedRendering.palettePreserveAlpha = ") + (comp->PalettePreserveAlpha ? "true" : "false"));
    }

    bool ApplyProperty(ECS::World& world,
                       ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property,
                       std::string_view value,
                       std::string* outError) const override
    {
        Components::StylizedRendering comp{};
        Scene::CopyStoredComponent(comp, world.GetComponent<Components::StylizedRendering>(entity));

        const std::string key = ToLowerCopy(property);
        bool ok = true;

        if (key == "mode")
        {
            int raw = 0;
            std::string name;
            if (ParseInt(value, raw, nullptr))
            {
                comp.Mode = static_cast<Components::StylizedRenderingMode>(std::clamp(raw, 0, 4));
            }
            else if (ParseString(value, name, outError))
            {
                const std::string lower = ToLowerCopy(name);
                if (lower == "perceptualdownsample")
                    comp.Mode = Components::StylizedRenderingMode::PerceptualDownsample;
                else if (lower == "gradientupscale")
                    comp.Mode = Components::StylizedRenderingMode::GradientUpscale;
                else if (lower == "toonquantize")
                    comp.Mode = Components::StylizedRenderingMode::ToonQuantize;
                else if (lower == "retropalette")
                    comp.Mode = Components::StylizedRenderingMode::RetroPalette;
                else
                    comp.Mode = Components::StylizedRenderingMode::ContourPixelArt;
            }
            else
            {
                ok = false;
            }
        }
        else if (key == "contourscalefactor")
            ok = ParseFloat(value, comp.ContourScaleFactor, outError);
        else if (key == "contourcolorthreshold")
            ok = ParseFloat(value, comp.ContourColorThreshold, outError);
        else if (key == "contourdominanceratio")
            ok = ParseFloat(value, comp.ContourDominanceRatio, outError);
        else if (key == "contouredgeblendwidth")
            ok = ParseFloat(value, comp.ContourEdgeBlendWidth, outError);
        else if (key == "downsamplescalefactor")
            ok = ParseFloat(value, comp.DownsampleScaleFactor, outError);
        else if (key == "downsamplecontraststrength")
            ok = ParseFloat(value, comp.DownsampleContrastStrength, outError);
        else if (key == "downsamplemaxgain")
            ok = ParseFloat(value, comp.DownsampleMaxGain, outError);
        else if (key == "downsamplenoisefloor")
            ok = ParseFloat(value, comp.DownsampleNoiseFloor, outError);
        else if (key == "downsampleclamptounit")
            ok = ParseBool(value, comp.DownsampleClampToUnit, outError);
        else if (key == "upscalescalefactor")
            ok = ParseFloat(value, comp.UpscaleScaleFactor, outError);
        else if (key == "upscaleedgesensitivity")
            ok = ParseFloat(value, comp.UpscaleEdgeSensitivity, outError);
        else if (key == "upscaledirectionalstretch")
            ok = ParseFloat(value, comp.UpscaleDirectionalStretch, outError);
        else if (key == "upscalesharpness")
            ok = ParseFloat(value, comp.UpscaleSharpness, outError);
        else if (key == "upscaleenablesharpening")
            ok = ParseBool(value, comp.UpscaleEnableSharpening, outError);
        else if (key == "toonbands")
        {
            int raw = comp.ToonBands;
            ok = ParseInt(value, raw, outError);
            if (ok)
                comp.ToonBands = std::clamp(raw, 1, 16);
        }
        else if (key == "toonsoftness")
            ok = ParseFloat(value, comp.ToonSoftness, outError);
        else if (key == "toonshadowtint")
            ok = ParseColor4(value, comp.ToonShadowTint, outError);
        else if (key == "toonhighlighttint")
            ok = ParseColor4(value, comp.ToonHighlightTint, outError);
        else if (key == "toonrimthreshold")
            ok = ParseFloat(value, comp.ToonRimThreshold, outError);
        else if (key == "toonrimstrength")
            ok = ParseFloat(value, comp.ToonRimStrength, outError);
        else if (key == "palettepreset")
        {
            int raw = 0;
            ok = ParseInt(value, raw, outError);
            if (ok)
                comp.PalettePreset = static_cast<Components::StylizedPalettePreset>(std::clamp(raw, 0, 5));
        }
        else if (key == "paletteditherstrength")
            ok = ParseFloat(value, comp.PaletteDitherStrength, outError);
        else if (key == "palettepreservealpha")
            ok = ParseBool(value, comp.PalettePreserveAlpha, outError);
        else
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::StylizedRendering{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::StylizedRendering>(entity);
        return true;
    }
};

} // namespace

void RegisterStylizedRenderingSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::StylizedRendering>("StylizedRendering");
    if (Scene::SceneSchemaRegistry::HasRegistered("StylizedRendering"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<StylizedRenderingSceneSchema>());
}

} // namespace GameEngine::StylizedRendering
