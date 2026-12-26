#include "SdfAndProcgeoSceneSchema.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"
#include "SdfAndProcgeoComponent.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine::SdfAndProcgeo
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

class SdfProceduralGeometrySceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "SdfProceduralGeometry"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::SdfProceduralGeometry>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::SdfProceduralGeometry>(entity);
    }

    void Serialize(const ECS::World& world, ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::SdfProceduralGeometry>(entity);
        if (!comp)
            return;

        outLines.push_back("SdfProceduralGeometry.mode = " + std::to_string(static_cast<int>(comp->Mode)));

        // SDF Trace Settings
        outLines.push_back("SdfProceduralGeometry.sdfMaxSteps = " + std::to_string(comp->Sdf.MaxSteps));
        outLines.push_back("SdfProceduralGeometry.sdfMaxDistance = " + Scene::FormatFloat(comp->Sdf.MaxDistance));
        outLines.push_back("SdfProceduralGeometry.sdfHitEpsilon = " + Scene::FormatFloat(comp->Sdf.HitEpsilon));
        outLines.push_back("SdfProceduralGeometry.sdfNormalEpsilon = " + Scene::FormatFloat(comp->Sdf.NormalEpsilon));
        outLines.push_back("SdfProceduralGeometry.sdfSmoothBlendK = " + Scene::FormatFloat(comp->Sdf.SmoothBlendK));
        outLines.push_back("SdfProceduralGeometry.sdfScale = " + Scene::FormatFloat(comp->Sdf.Scale));

        // Rock Formation Settings
        outLines.push_back("SdfProceduralGeometry.rockSeed = " + std::to_string(comp->Rock.Seed));
        outLines.push_back("SdfProceduralGeometry.rockStone = " + std::to_string(static_cast<int>(comp->Rock.Stone)));
        outLines.push_back("SdfProceduralGeometry.rockEllipsoidCount = " + std::to_string(comp->Rock.EllipsoidCount));
        outLines.push_back("SdfProceduralGeometry.rockCutPlaneCount = " + std::to_string(comp->Rock.CutPlaneCount));
        outLines.push_back("SdfProceduralGeometry.rockBaseRadius = " + Scene::FormatFloat(comp->Rock.BaseRadius));
        outLines.push_back("SdfProceduralGeometry.rockSmoothBlend = " + Scene::FormatFloat(comp->Rock.SmoothBlend));
        outLines.push_back("SdfProceduralGeometry.rockPlaneBevel = " + Scene::FormatFloat(comp->Rock.PlaneBevel));
        outLines.push_back("SdfProceduralGeometry.rockDisplacementScale = " + Scene::FormatFloat(comp->Rock.DisplacementScale));
        outLines.push_back("SdfProceduralGeometry.rockStratificationFrequency = " + Scene::FormatFloat(comp->Rock.StratificationFrequency));
        outLines.push_back("SdfProceduralGeometry.rockTerrainY = " + Scene::FormatFloat(comp->Rock.TerrainY));
        outLines.push_back("SdfProceduralGeometry.rockGridResolution = " + std::to_string(comp->Rock.GridResolution));

        // Road Junction Settings
        outLines.push_back("SdfProceduralGeometry.roadArmCount = " + std::to_string(comp->Road.ArmCount));
        outLines.push_back("SdfProceduralGeometry.roadHalfWidth = " + Scene::FormatFloat(comp->Road.RoadHalfWidth));
        outLines.push_back("SdfProceduralGeometry.roadSidewalkWidth = " + Scene::FormatFloat(comp->Road.SidewalkWidth));
        outLines.push_back("SdfProceduralGeometry.roadSidewalkHeight = " + Scene::FormatFloat(comp->Road.SidewalkHeight));
        outLines.push_back("SdfProceduralGeometry.roadKerbRadius = " + Scene::FormatFloat(comp->Road.KerbRadius));
        outLines.push_back("SdfProceduralGeometry.roadKerbSegments = " + std::to_string(comp->Road.KerbSegments));
        outLines.push_back("SdfProceduralGeometry.roadStubLength = " + Scene::FormatFloat(comp->Road.StubLength));
        outLines.push_back("SdfProceduralGeometry.roadElevationY = " + Scene::FormatFloat(comp->Road.ElevationY));
        outLines.push_back("SdfProceduralGeometry.roadBaseAngleDeg = " + Scene::FormatFloat(comp->Road.BaseAngleDeg));
        outLines.push_back(std::string("SdfProceduralGeometry.roadAsymmetric = ") + (comp->Road.Asymmetric ? "true" : "false"));

        // Branching SDF Settings
        outLines.push_back("SdfProceduralGeometry.branchSeed = " + std::to_string(comp->Branch.Seed));
        outLines.push_back("SdfProceduralGeometry.branchMaxDepth = " + std::to_string(comp->Branch.MaxDepth));
        outLines.push_back("SdfProceduralGeometry.branchLateralsPerNode = " + std::to_string(comp->Branch.LateralsPerNode));
        outLines.push_back("SdfProceduralGeometry.branchTrunkLength = " + Scene::FormatFloat(comp->Branch.TrunkLength));
        outLines.push_back("SdfProceduralGeometry.branchTrunkRadius = " + Scene::FormatFloat(comp->Branch.TrunkRadius));
        outLines.push_back("SdfProceduralGeometry.branchLengthDecay = " + Scene::FormatFloat(comp->Branch.LengthDecay));
        outLines.push_back("SdfProceduralGeometry.branchRadiusDecay = " + Scene::FormatFloat(comp->Branch.RadiusDecay));
        outLines.push_back("SdfProceduralGeometry.branchAngleDeg = " + Scene::FormatFloat(comp->Branch.BranchAngleDeg));
        outLines.push_back("SdfProceduralGeometry.branchSmoothBlend = " + Scene::FormatFloat(comp->Branch.SmoothBlend));
        outLines.push_back("SdfProceduralGeometry.branchFadeWidth = " + Scene::FormatFloat(comp->Branch.FadeWidth));
        outLines.push_back("SdfProceduralGeometry.branchCupDepth = " + Scene::FormatFloat(comp->Branch.CupDepth));
        outLines.push_back("SdfProceduralGeometry.branchBudScale = " + Scene::FormatFloat(comp->Branch.BudScale));

        // Organism Growth Settings
        outLines.push_back("SdfProceduralGeometry.organismSeed = " + std::to_string(comp->Organism.Seed));
        outLines.push_back("SdfProceduralGeometry.organismArchetype = " + std::to_string(static_cast<int>(comp->Organism.Archetype)));
        outLines.push_back("SdfProceduralGeometry.organismMaxGrammarDepth = " + std::to_string(comp->Organism.MaxGrammarDepth));
        outLines.push_back("SdfProceduralGeometry.organismTubeSides = " + std::to_string(comp->Organism.TubeSides));
        outLines.push_back("SdfProceduralGeometry.organismGlobalScale = " + Scene::FormatFloat(comp->Organism.GlobalScale));
        outLines.push_back("SdfProceduralGeometry.organismLimbFlexBias = " + Scene::FormatFloat(comp->Organism.LimbFlexBias));
    }

    bool ApplyProperty(ECS::World& world, ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property, std::string_view value,
                       std::string* outError) const override
    {
        Components::SdfProceduralGeometry comp{};
        Scene::CopyStoredComponent(comp, world.GetComponent<Components::SdfProceduralGeometry>(entity));

        std::string key;
        key.reserve(property.size());
        for (unsigned char c : property)
            key.push_back(static_cast<char>(std::tolower(c)));

        bool ok = true;
        if (key == "mode")
        {
            std::uint32_t raw = 0;
            ok = ParseUIntValue(value, raw, outError);
            if (ok)
                comp.Mode = static_cast<SdfAndProcgeoMode>(std::min<std::uint32_t>(raw, 4u));
        }
        // SDF Trace Settings
        else if (key == "sdfmaxsteps")
            ok = ParseUIntValue(value, comp.Sdf.MaxSteps, outError);
        else if (key == "sdfmaxdistance")
            ok = ParseFloatValue(value, comp.Sdf.MaxDistance, outError);
        else if (key == "sdfhitepsilon")
            ok = ParseFloatValue(value, comp.Sdf.HitEpsilon, outError);
        else if (key == "sdfnormalepsilon")
            ok = ParseFloatValue(value, comp.Sdf.NormalEpsilon, outError);
        else if (key == "sdfsmoothblendk")
            ok = ParseFloatValue(value, comp.Sdf.SmoothBlendK, outError);
        else if (key == "sdfscale")
            ok = ParseFloatValue(value, comp.Sdf.Scale, outError);
        // Rock Formation Settings
        else if (key == "rockseed")
            ok = ParseUIntValue(value, comp.Rock.Seed, outError);
        else if (key == "rockstone")
        {
            std::uint32_t raw = 0;
            ok = ParseUIntValue(value, raw, outError);
            if (ok)
                comp.Rock.Stone = static_cast<StoneType>(std::min<std::uint32_t>(raw, 2u));
        }
        else if (key == "rockellipsoidcount")
            ok = ParseUIntValue(value, comp.Rock.EllipsoidCount, outError);
        else if (key == "rockcutplanecount")
            ok = ParseUIntValue(value, comp.Rock.CutPlaneCount, outError);
        else if (key == "rockbaseradius")
            ok = ParseFloatValue(value, comp.Rock.BaseRadius, outError);
        else if (key == "rocksmoothblend")
            ok = ParseFloatValue(value, comp.Rock.SmoothBlend, outError);
        else if (key == "rockplanebevel")
            ok = ParseFloatValue(value, comp.Rock.PlaneBevel, outError);
        else if (key == "rockdisplacementscale")
            ok = ParseFloatValue(value, comp.Rock.DisplacementScale, outError);
        else if (key == "rockstratificationfrequency")
            ok = ParseFloatValue(value, comp.Rock.StratificationFrequency, outError);
        else if (key == "rockterrainy")
            ok = ParseFloatValue(value, comp.Rock.TerrainY, outError);
        else if (key == "rockgridresolution")
            ok = ParseUIntValue(value, comp.Rock.GridResolution, outError);
        // Road Junction Settings
        else if (key == "roadarmcount")
            ok = ParseUIntValue(value, comp.Road.ArmCount, outError);
        else if (key == "roadhalfwidth")
            ok = ParseFloatValue(value, comp.Road.RoadHalfWidth, outError);
        else if (key == "roadsidewalkwidth")
            ok = ParseFloatValue(value, comp.Road.SidewalkWidth, outError);
        else if (key == "roadsidewalkheight")
            ok = ParseFloatValue(value, comp.Road.SidewalkHeight, outError);
        else if (key == "roadkerbradius")
            ok = ParseFloatValue(value, comp.Road.KerbRadius, outError);
        else if (key == "roadkerbsegments")
            ok = ParseUIntValue(value, comp.Road.KerbSegments, outError);
        else if (key == "roadstublength")
            ok = ParseFloatValue(value, comp.Road.StubLength, outError);
        else if (key == "roadelevationy")
            ok = ParseFloatValue(value, comp.Road.ElevationY, outError);
        else if (key == "roadbaseangledeg")
            ok = ParseFloatValue(value, comp.Road.BaseAngleDeg, outError);
        else if (key == "roadasymmetric")
            ok = ParseBoolValue(value, comp.Road.Asymmetric, outError);
        // Branching SDF Settings
        else if (key == "branchseed")
            ok = ParseUIntValue(value, comp.Branch.Seed, outError);
        else if (key == "branchmaxdepth")
            ok = ParseUIntValue(value, comp.Branch.MaxDepth, outError);
        else if (key == "branchlateralspernode")
            ok = ParseUIntValue(value, comp.Branch.LateralsPerNode, outError);
        else if (key == "branchtrunklength")
            ok = ParseFloatValue(value, comp.Branch.TrunkLength, outError);
        else if (key == "branchtrunkradius")
            ok = ParseFloatValue(value, comp.Branch.TrunkRadius, outError);
        else if (key == "branchlengthdecay")
            ok = ParseFloatValue(value, comp.Branch.LengthDecay, outError);
        else if (key == "branchradiusdecay")
            ok = ParseFloatValue(value, comp.Branch.RadiusDecay, outError);
        else if (key == "branchangledeg")
            ok = ParseFloatValue(value, comp.Branch.BranchAngleDeg, outError);
        else if (key == "branchsmoothblend")
            ok = ParseFloatValue(value, comp.Branch.SmoothBlend, outError);
        else if (key == "branchfadewidth")
            ok = ParseFloatValue(value, comp.Branch.FadeWidth, outError);
        else if (key == "branchcupdepth")
            ok = ParseFloatValue(value, comp.Branch.CupDepth, outError);
        else if (key == "branchbudscale")
            ok = ParseFloatValue(value, comp.Branch.BudScale, outError);
        // Organism Growth Settings
        else if (key == "organismseed")
            ok = ParseUIntValue(value, comp.Organism.Seed, outError);
        else if (key == "organismarchetype")
        {
            std::uint32_t raw = 0;
            ok = ParseUIntValue(value, raw, outError);
            if (ok)
                comp.Organism.Archetype = static_cast<OrganismArchetype>(std::min<std::uint32_t>(raw, 4u));
        }
        else if (key == "organismmaxgrammardepth")
            ok = ParseUIntValue(value, comp.Organism.MaxGrammarDepth, outError);
        else if (key == "organismtubesides")
            ok = ParseUIntValue(value, comp.Organism.TubeSides, outError);
        else if (key == "organismglobalscale")
            ok = ParseFloatValue(value, comp.Organism.GlobalScale, outError);
        else if (key == "organismlimbflexbias")
            ok = ParseFloatValue(value, comp.Organism.LimbFlexBias, outError);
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
        world.AddComponentImmediate(entity, Components::SdfProceduralGeometry{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::SdfProceduralGeometry>(entity);
        return true;
    }
};

} // namespace

void RegisterSdfAndProcgeoSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::SdfProceduralGeometry>("SdfProceduralGeometry");
    if (Scene::SceneSchemaRegistry::HasRegistered("SdfProceduralGeometry"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<SdfProceduralGeometrySceneSchema>());
}

} // namespace GameEngine::SdfAndProcgeo
