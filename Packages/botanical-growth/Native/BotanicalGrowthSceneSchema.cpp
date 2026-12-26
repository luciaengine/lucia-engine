#include "BotanicalGrowthSceneSchema.h"

#include "BotanicalGrowthComponent.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine::BotanicalGrowth
{
namespace
{

bool ParseBoolValue(std::string_view value, bool& out, std::string* outError)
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

bool ParseFloatValue(std::string_view value, float& out, std::string* outError)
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

bool ParseUIntValue(std::string_view value, std::uint32_t& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind == Scene::SceneValueKind::Int)
    {
        out = static_cast<std::uint32_t>(std::max<long long>(0, v.IntValue));
        return true;
    }
    if (v.Kind == Scene::SceneValueKind::Float)
    {
        out = static_cast<std::uint32_t>(std::max<long long>(0, std::llround(v.FloatValue)));
        return true;
    }
    if (outError)
        *outError = "Expected integer";
    return false;
}

class BotanicalGrowthSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "BotanicalGrowth"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::BotanicalGrowth>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::BotanicalGrowth>(entity);
    }

    void Serialize(const ECS::World& world, ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::BotanicalGrowth>(entity);
        if (!comp)
            return;

        outLines.push_back("BotanicalGrowth.stage = " + std::to_string(static_cast<int>(comp->Stage)));

        // Growth Animation
        outLines.push_back("BotanicalGrowth.growthRevealWindow = " + Scene::FormatFloat(comp->Growth.RevealWindow));
        outLines.push_back("BotanicalGrowth.growthHierarchyWeight = " + Scene::FormatFloat(comp->Growth.HierarchyWeight));
        outLines.push_back("BotanicalGrowth.growthDistanceWeight = " + Scene::FormatFloat(comp->Growth.DistanceWeight));
        outLines.push_back("BotanicalGrowth.growthCurvePower = " + Scene::FormatFloat(comp->Growth.CurvePower));
        outLines.push_back("BotanicalGrowth.growthPreviewAge = " + Scene::FormatFloat(comp->Growth.PreviewAge));
        outLines.push_back(std::string("BotanicalGrowth.growthSmoothStep = ") + (comp->Growth.SmoothStep ? "true" : "false"));

        // Morph Rig
        outLines.push_back("BotanicalGrowth.morphWoodDuration = " + Scene::FormatFloat(comp->Morph.WoodDuration));
        outLines.push_back("BotanicalGrowth.morphTwigDuration = " + Scene::FormatFloat(comp->Morph.TwigDuration));
        outLines.push_back("BotanicalGrowth.morphTubeDuration = " + Scene::FormatFloat(comp->Morph.TubeDuration));
        outLines.push_back("BotanicalGrowth.morphPopDuration = " + Scene::FormatFloat(comp->Morph.PopDuration));
        outLines.push_back("BotanicalGrowth.morphPreviewAge = " + Scene::FormatFloat(comp->Morph.PreviewAge));

        // Trellis Growth
        outLines.push_back("BotanicalGrowth.trellisSteps = " + std::to_string(comp->Trellis.Steps));
        outLines.push_back("BotanicalGrowth.trellisSegmentLength = " + Scene::FormatFloat(comp->Trellis.SegmentLength));
        outLines.push_back("BotanicalGrowth.trellisAttractionWeight = " + Scene::FormatFloat(comp->Trellis.AttractionWeight));
        outLines.push_back("BotanicalGrowth.trellisTangentAlignWeight = " + Scene::FormatFloat(comp->Trellis.TangentAlignWeight));
        outLines.push_back("BotanicalGrowth.trellisClimbStiffness = " + Scene::FormatFloat(comp->Trellis.ClimbStiffness));
        outLines.push_back("BotanicalGrowth.trellisUpwardBias = " + Scene::FormatFloat(comp->Trellis.UpwardBias));
        outLines.push_back("BotanicalGrowth.trellisOffset = " + Scene::FormatFloat(comp->Trellis.TrellisOffset));
        outLines.push_back("BotanicalGrowth.trellisAttractionRadius = " + Scene::FormatFloat(comp->Trellis.AttractionRadius));

        // Branch Collar Welding
        outLines.push_back("BotanicalGrowth.collarTrunkRadius = " + Scene::FormatFloat(comp->Collar.TrunkRadius));
        outLines.push_back("BotanicalGrowth.collarTrunkHeight = " + Scene::FormatFloat(comp->Collar.TrunkHeight));
        outLines.push_back("BotanicalGrowth.collarTrunkRadialSegments = " + std::to_string(comp->Collar.TrunkRadialSegments));
        outLines.push_back("BotanicalGrowth.collarTrunkHeightSegments = " + std::to_string(comp->Collar.TrunkHeightSegments));
        outLines.push_back("BotanicalGrowth.collarBranchRadius = " + Scene::FormatFloat(comp->Collar.BranchRadius));
        outLines.push_back("BotanicalGrowth.collarBranchLength = " + Scene::FormatFloat(comp->Collar.BranchLength));
        outLines.push_back("BotanicalGrowth.collarBranchHeightRatio = " + Scene::FormatFloat(comp->Collar.BranchHeightRatio));
        outLines.push_back("BotanicalGrowth.collarBranchAzimuthRadians = " + Scene::FormatFloat(comp->Collar.BranchAzimuthRadians));
        outLines.push_back("BotanicalGrowth.collarBranchPitchRadians = " + Scene::FormatFloat(comp->Collar.BranchPitchRadians));
        outLines.push_back("BotanicalGrowth.collarRings = " + std::to_string(comp->Collar.CollarRings));
        outLines.push_back("BotanicalGrowth.collarFlare = " + Scene::FormatFloat(comp->Collar.CollarFlare));
        outLines.push_back("BotanicalGrowth.collarHermiteTangentScale = " + Scene::FormatFloat(comp->Collar.HermiteTangentScale));

        // Bark Sculpting
        outLines.push_back("BotanicalGrowth.barkSeed = " + std::to_string(comp->Bark.Seed));
        outLines.push_back("BotanicalGrowth.barkBaseRadius = " + Scene::FormatFloat(comp->Bark.BaseRadius));
        outLines.push_back("BotanicalGrowth.barkHeight = " + Scene::FormatFloat(comp->Bark.Height));
        outLines.push_back("BotanicalGrowth.barkButtressCount = " + std::to_string(comp->Bark.ButtressCount));
        outLines.push_back("BotanicalGrowth.barkButtressAmplitude = " + Scene::FormatFloat(comp->Bark.ButtressAmplitude));
        outLines.push_back("BotanicalGrowth.barkButtressHeight = " + Scene::FormatFloat(comp->Bark.ButtressHeight));
        outLines.push_back("BotanicalGrowth.barkButtressSharpness = " + Scene::FormatFloat(comp->Bark.ButtressSharpness));
        outLines.push_back("BotanicalGrowth.barkRibCount = " + std::to_string(comp->Bark.RibCount));
        outLines.push_back("BotanicalGrowth.barkRibAmplitude = " + Scene::FormatFloat(comp->Bark.RibAmplitude));
        outLines.push_back("BotanicalGrowth.barkRibTwist = " + Scene::FormatFloat(comp->Bark.RibTwist));
        outLines.push_back("BotanicalGrowth.barkFurrowDepth = " + Scene::FormatFloat(comp->Bark.FurrowDepth));
        outLines.push_back("BotanicalGrowth.barkStripWidth = " + std::to_string(comp->Bark.StripWidth));
        outLines.push_back("BotanicalGrowth.barkStripHeight = " + std::to_string(comp->Bark.StripHeight));

        // Differential Growth
        outLines.push_back("BotanicalGrowth.diffIterations = " + std::to_string(comp->Differential.Iterations));
        outLines.push_back("BotanicalGrowth.diffTimeStep = " + Scene::FormatFloat(comp->Differential.TimeStep));
        outLines.push_back("BotanicalGrowth.diffGrowthRate = " + Scene::FormatFloat(comp->Differential.GrowthRate));
        outLines.push_back("BotanicalGrowth.diffEdgeBias = " + Scene::FormatFloat(comp->Differential.EdgeBias));
        outLines.push_back("BotanicalGrowth.diffSpringStiffness = " + Scene::FormatFloat(comp->Differential.SpringStiffness));
        outLines.push_back("BotanicalGrowth.diffRepulsionRadius = " + Scene::FormatFloat(comp->Differential.RepulsionRadius));
        outLines.push_back("BotanicalGrowth.diffRepulsionStrength = " + Scene::FormatFloat(comp->Differential.RepulsionStrength));
        outLines.push_back("BotanicalGrowth.diffSmoothingStrength = " + Scene::FormatFloat(comp->Differential.SmoothingStrength));
        outLines.push_back("BotanicalGrowth.diffMaxDisplacementPerStep = " + Scene::FormatFloat(comp->Differential.MaxDisplacementPerStep));
        outLines.push_back("BotanicalGrowth.diffMaxRestLengthFactor = " + Scene::FormatFloat(comp->Differential.MaxRestLengthFactor));
    }

    bool ApplyProperty(ECS::World& world, ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property, std::string_view value,
                       std::string* outError) const override
    {
        Components::BotanicalGrowth comp{};
        Scene::CopyStoredComponent(comp, world.GetComponent<Components::BotanicalGrowth>(entity));

        std::string key;
        key.reserve(property.size());
        for (unsigned char c : property)
            key.push_back(static_cast<char>(std::tolower(c)));

        bool ok = true;
        if (key == "stage")
        {
            std::uint32_t raw = 0;
            ok = ParseUIntValue(value, raw, outError);
            if (ok)
                comp.Stage = static_cast<BotanicalStage>(std::min<std::uint32_t>(raw, 5u));
        }
        // Growth Animation
        else if (key == "growthrevealwindow")
            ok = ParseFloatValue(value, comp.Growth.RevealWindow, outError);
        else if (key == "growthhierarchyweight")
            ok = ParseFloatValue(value, comp.Growth.HierarchyWeight, outError);
        else if (key == "growthdistanceweight")
            ok = ParseFloatValue(value, comp.Growth.DistanceWeight, outError);
        else if (key == "growthcurvepower")
            ok = ParseFloatValue(value, comp.Growth.CurvePower, outError);
        else if (key == "growthpreviewage")
            ok = ParseFloatValue(value, comp.Growth.PreviewAge, outError);
        else if (key == "growthsmoothstep")
            ok = ParseBoolValue(value, comp.Growth.SmoothStep, outError);
        // Morph Rig
        else if (key == "morphwoodduration")
            ok = ParseFloatValue(value, comp.Morph.WoodDuration, outError);
        else if (key == "morphtwigduration")
            ok = ParseFloatValue(value, comp.Morph.TwigDuration, outError);
        else if (key == "morphtubeduration")
            ok = ParseFloatValue(value, comp.Morph.TubeDuration, outError);
        else if (key == "morphpopduration")
            ok = ParseFloatValue(value, comp.Morph.PopDuration, outError);
        else if (key == "morphpreviewage")
            ok = ParseFloatValue(value, comp.Morph.PreviewAge, outError);
        // Trellis Growth
        else if (key == "trellissteps")
            ok = ParseUIntValue(value, comp.Trellis.Steps, outError);
        else if (key == "trellissegmentlength")
            ok = ParseFloatValue(value, comp.Trellis.SegmentLength, outError);
        else if (key == "trellisattractionweight")
            ok = ParseFloatValue(value, comp.Trellis.AttractionWeight, outError);
        else if (key == "trellistangentalignweight")
            ok = ParseFloatValue(value, comp.Trellis.TangentAlignWeight, outError);
        else if (key == "trellisclimbstiffness")
            ok = ParseFloatValue(value, comp.Trellis.ClimbStiffness, outError);
        else if (key == "trellisupwardbias")
            ok = ParseFloatValue(value, comp.Trellis.UpwardBias, outError);
        else if (key == "trellisoffset")
            ok = ParseFloatValue(value, comp.Trellis.TrellisOffset, outError);
        else if (key == "trellisattractionradius")
            ok = ParseFloatValue(value, comp.Trellis.AttractionRadius, outError);
        // Branch Collar Welding
        else if (key == "collartrunkradius")
            ok = ParseFloatValue(value, comp.Collar.TrunkRadius, outError);
        else if (key == "collartrunkheight")
            ok = ParseFloatValue(value, comp.Collar.TrunkHeight, outError);
        else if (key == "collartrunkradialsegments")
            ok = ParseUIntValue(value, comp.Collar.TrunkRadialSegments, outError);
        else if (key == "collartrunkheightsegments")
            ok = ParseUIntValue(value, comp.Collar.TrunkHeightSegments, outError);
        else if (key == "collarbranchradius")
            ok = ParseFloatValue(value, comp.Collar.BranchRadius, outError);
        else if (key == "collarbranchlength")
            ok = ParseFloatValue(value, comp.Collar.BranchLength, outError);
        else if (key == "collarbranchheightratio")
            ok = ParseFloatValue(value, comp.Collar.BranchHeightRatio, outError);
        else if (key == "collarbranchazimuthradians")
            ok = ParseFloatValue(value, comp.Collar.BranchAzimuthRadians, outError);
        else if (key == "collarbranchpitchradians")
            ok = ParseFloatValue(value, comp.Collar.BranchPitchRadians, outError);
        else if (key == "collarrings")
            ok = ParseUIntValue(value, comp.Collar.CollarRings, outError);
        else if (key == "collarflare")
            ok = ParseFloatValue(value, comp.Collar.CollarFlare, outError);
        else if (key == "collarhermitetangentscale")
            ok = ParseFloatValue(value, comp.Collar.HermiteTangentScale, outError);
        // Bark Sculpting
        else if (key == "barkseed")
            ok = ParseUIntValue(value, comp.Bark.Seed, outError);
        else if (key == "barkbaseradius")
            ok = ParseFloatValue(value, comp.Bark.BaseRadius, outError);
        else if (key == "barkheight")
            ok = ParseFloatValue(value, comp.Bark.Height, outError);
        else if (key == "barkbuttresscount")
            ok = ParseUIntValue(value, comp.Bark.ButtressCount, outError);
        else if (key == "barkbuttressamplitude")
            ok = ParseFloatValue(value, comp.Bark.ButtressAmplitude, outError);
        else if (key == "barkbuttressheight")
            ok = ParseFloatValue(value, comp.Bark.ButtressHeight, outError);
        else if (key == "barkbuttresssharpness")
            ok = ParseFloatValue(value, comp.Bark.ButtressSharpness, outError);
        else if (key == "barkribcount")
            ok = ParseUIntValue(value, comp.Bark.RibCount, outError);
        else if (key == "barkribamplitude")
            ok = ParseFloatValue(value, comp.Bark.RibAmplitude, outError);
        else if (key == "barkribtwist")
            ok = ParseFloatValue(value, comp.Bark.RibTwist, outError);
        else if (key == "barkfurrowdepth")
            ok = ParseFloatValue(value, comp.Bark.FurrowDepth, outError);
        else if (key == "barkstripwidth")
            ok = ParseUIntValue(value, comp.Bark.StripWidth, outError);
        else if (key == "barkstripheight")
            ok = ParseUIntValue(value, comp.Bark.StripHeight, outError);
        // Differential Growth
        else if (key == "diffiterations")
            ok = ParseUIntValue(value, comp.Differential.Iterations, outError);
        else if (key == "difftimestep")
            ok = ParseFloatValue(value, comp.Differential.TimeStep, outError);
        else if (key == "diffgrowthrate")
            ok = ParseFloatValue(value, comp.Differential.GrowthRate, outError);
        else if (key == "diffedgebias")
            ok = ParseFloatValue(value, comp.Differential.EdgeBias, outError);
        else if (key == "diffspringstiffness")
            ok = ParseFloatValue(value, comp.Differential.SpringStiffness, outError);
        else if (key == "diffrepulsionradius")
            ok = ParseFloatValue(value, comp.Differential.RepulsionRadius, outError);
        else if (key == "diffrepulsionstrength")
            ok = ParseFloatValue(value, comp.Differential.RepulsionStrength, outError);
        else if (key == "diffsmoothingstrength")
            ok = ParseFloatValue(value, comp.Differential.SmoothingStrength, outError);
        else if (key == "diffmaxdisplacementperstep")
            ok = ParseFloatValue(value, comp.Differential.MaxDisplacementPerStep, outError);
        else if (key == "diffmaxrestlengthfactor")
            ok = ParseFloatValue(value, comp.Differential.MaxRestLengthFactor, outError);
        else
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        comp.Sanitize();
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::BotanicalGrowth{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::BotanicalGrowth>(entity);
        return true;
    }
};

} // namespace

void RegisterBotanicalGrowthSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::BotanicalGrowth>("BotanicalGrowth");
    if (Scene::SceneSchemaRegistry::HasRegistered("BotanicalGrowth"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<BotanicalGrowthSceneSchema>());
}

} // namespace GameEngine::BotanicalGrowth
