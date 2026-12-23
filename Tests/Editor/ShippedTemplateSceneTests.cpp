// Load the bytes shipped with the picker, including every template in its catalog.
#include <gtest/gtest.h>

#include "Assets/AssetRegistry.h"
#include "Components/Name.h"
#include "Components/Rendering/Camera.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/Sprite2D.h"
#include "Components/GameLogicGraphRef.h"
#include "Components/Rendering/PostProcessEffects/BloomEffect.h"
#include "Components/Rendering/PostProcessEffects/HeightFogEffect.h"
#include "Components/Rendering/PostProcessVolume.h"
#include "Components/Rendering/SkyEnvironment.h"
#include "Components/SceneEntityTag.h"
#include "Components/TemplateGroundPlaceholder.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Engine/Rendering/ExposureScale.h"
#include "Graph/GameLogicGraphExecutor.h"
#include "Graph/GraphModel.h"
#include "Projects/ProjectCatalog.h"
#include "Scene/SceneIO.h"
#include "StagedTestPaths.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>

using namespace GameEngine;

namespace
{
std::filesystem::path TemplateRoot()
{
    return TestPaths::StagedRoot() / "Apps/Editor/ProjectTemplates";
}

// One project mount, backed by the same registry used by the editor's resolver.
class ShippedTemplateScene : public testing::TestWithParam<const char*>, public Scene::ISceneAssetResolver
{
  protected:
    void SetUp() override
    {
        ASSERT_TRUE(Registry.Initialize(GetAssetRoot()));
    }

    std::filesystem::path GetAssetRoot() const override { return TemplateRoot() / GetParam() / "Assets"; }
    std::vector<std::filesystem::path> GetSourceRoots() const override { return {GetAssetRoot()}; }
    std::filesystem::path ResolveAssetPath(const std::filesystem::path& path) const override
    {
        return path.is_absolute() ? path : GetAssetRoot() / path;
    }
    GUID ResolveGuid(const GUID& guid) const override { return Registry.ResolveGuid(guid); }
    GUID GetOrCreateAssetGuid(const std::filesystem::path& path) override
    {
        const auto result = Registry.RegisterAssetByPath(path);
        return result.IsOk() ? result.Value() : GUID::Null();
    }
    bool TryGetPathAndType(const GUID& guid, std::filesystem::path& path, AssetType& type) const override
    {
        AssetMetadata metadata{};
        if (!Registry.TryGetAssetMetadata(guid, metadata))
            return false;
        path = metadata.Path;
        type = metadata.Type;
        return true;
    }
    bool TryGetGuidAndType(const std::filesystem::path& path, GUID& guid, AssetType& type) const override
    {
        AssetMetadata metadata{};
        if (!Registry.TryGetAssetMetadata(path, metadata))
            return false;
        guid = metadata.Guid;
        type = metadata.Type;
        return true;
    }

    // Loads the template's Main.scene into the world and reports every field the loader skipped.
    void LoadMainScene(ECS::World& world)
    {
        const auto projectRoot = TemplateRoot() / GetParam();
        const auto scenePath = projectRoot / "Assets/Scenes/Main.scene";
        ASSERT_TRUE(std::filesystem::is_regular_file(scenePath)) << scenePath;

        Scene::SceneReadOptions options;
        options.AssetResolver = this;
        options.AssetRootOverride = projectRoot / "Assets";
        options.ProjectRoot = projectRoot;
        const Scene::SceneInstantiateResult readResult = Scene::ReadSceneInto(world, scenePath, options);
        const Scene::SceneDegradation& degradation = readResult.Degradation;
        ASSERT_TRUE(readResult)
            << readResult.Error->message;
        for (const auto& skip : degradation.skips)
            ADD_FAILURE() << skip.file << ':' << skip.line << ' ' << skip.entityId << '.'
                          << skip.component << '.' << skip.field << ": " << skip.message;
    }

    AssetRegistry Registry;
};
} // namespace

TEST(ShippedTemplateCatalog, EveryTemplateHasALoadExpectation)
{
    const auto manifestPath = TemplateRoot() / "manifest.json";
    std::ifstream file(manifestPath);
    ASSERT_TRUE(file.is_open()) << manifestPath;
    const std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    Editor::ProjectCatalog catalog;
    std::string error;
    ASSERT_TRUE(Editor::ParseProjectCatalog(text, {}, catalog, &error)) << error;
    std::set<std::string> paths;
    for (const auto& entry : catalog.Entries)
    {
        EXPECT_EQ(entry.Source.Type, Editor::ProjectSourceType::Local) << entry.Id;
        EXPECT_TRUE(paths.insert(entry.Source.Path).second) << entry.Id;
    }
    EXPECT_EQ(paths, (std::set<std::string>{"Blank", "Basic3D", "TopDownRTS2D"}));
}

TEST_P(ShippedTemplateScene, LoadsTheAuthoredEntitySetWithoutDegradation)
{
    ECS::World world;
    LoadMainScene(world);
    if (HasFatalFailure())
        return;

    // Scene tag -> (display name, mesh presence), independent of the loaded data.
    using EntitySet = std::map<std::string, std::pair<std::string, bool>>;
    EntitySet expected;
    if (std::string_view(GetParam()) == "TopDownRTS2D")
    {
        expected = {
            {"main_camera", {"Main Camera", false}},
            {"battlefield", {"Battlefield", false}},
            {"blue_keep", {"Blue Keep", false}},
            {"red_fortress", {"Red Fortress", false}},
            {"gold_mine", {"Gold Mine", false}},
            {"selection_ring", {"Selection Ring", false}},
            {"rally_flag", {"Rally Flag", false}},
            {"blue_knight", {"Blue Knight", false}},
            {"blue_archer", {"Blue Archer", false}},
            {"red_raider", {"Red Raider", false}},
            {"rts_commander", {"RTS Commander", false}},
        };
    }
    else
    {
        expected = {
            {"physics_settings", {"Physics Settings", false}},
            {"directional_light", {"Directional Light", false}},
            {"sky_environment", {"Sky Environment", false}},
            {"main_camera", {"Main Camera", false}},
            {"post_process_volume", {"Post Process Volume", false}},
        };
    }
    if (std::string_view(GetParam()) == "Basic3D")
    {
        expected.insert({{"plane", {"Ground", true}}, {"cube", {"Cube Left", true}},
                         {"cube_2", {"Cube Center", true}}, {"cube_3", {"Cube Right", true}},
                         {"cube_4", {"Cube Stacked", true}}});
    }
    EntitySet actual;
    auto entities = world.Query<ECS::Read<Components::SceneEntityTag>, ECS::Read<Components::Name>>();
    entities.IncludeDisabled();
    entities.Each([&](ECS::EntityHandle entity, const Components::SceneEntityTag& tag,
                     const Components::Name& name)
    {
        EXPECT_TRUE(actual.emplace(std::string(tag.View()),
            std::make_pair(std::string(name.View()), world.HasComponent<Components::MeshRenderer>(entity))).second);
    });
    EXPECT_EQ(world.GetEntityCount(), expected.size());
    EXPECT_EQ(actual, expected);

    // The Basic 3D ground is the engine's grid ground, the mesh and material a new scene's ground uses,
    // and the template ground placeholder.
    if (std::string_view(GetParam()) == "Basic3D")
    {
        const GUID gridGround =
            AssetRegistry::DeriveGuidForSourcePath(kAssetSourceAliasEditor, "Materials/GroundGrid.material");
        int grounds = 0;
        world.Query<ECS::Read<Components::SceneEntityTag>, ECS::Read<Components::MeshRenderer>>().Each(
            [&](ECS::EntityHandle entity, const Components::SceneEntityTag& tag, const Components::MeshRenderer& renderer)
            {
                if (tag.View() != "plane")
                    return;
                ++grounds;
                EXPECT_EQ(renderer.materialAssetGuid.ToGuid(), gridGround);
                EXPECT_EQ(renderer.modelAssetGuid.ToGuid(), Engine::Renderer::PrimitiveGenerator::GroundGuid());
                EXPECT_TRUE(world.HasComponent<Components::TemplateGroundPlaceholder>(entity));
            });
        EXPECT_EQ(grounds, 1);
    }
}

TEST_P(ShippedTemplateScene, NewCamerasUseFixedExposure)
{
    ECS::World world;
    LoadMainScene(world);
    if (HasFatalFailure())
        return;

    int cameras = 0;
    world.Query<ECS::Read<Components::Camera>>().Each(
        [&cameras](const Components::Camera& camera)
        {
            ++cameras;
            EXPECT_EQ(camera.ExposureControl, Components::ExposureMode::Fixed);
            EXPECT_FLOAT_EQ(camera.Exposure,
                            Rendering::EvToLinearExposure(Components::kDefaultManualExposureEv));
            EXPECT_FLOAT_EQ(camera.ExposureCompensation, 0.0f);
        });
    EXPECT_EQ(cameras, 1);
}

// Every template opens on the tuned look: the sun at 10:00 at 40 degrees north, and the horizon
// haze on the global volume. The templates author neither; both come from the component defaults.
TEST_P(ShippedTemplateScene, OpensOnTheMidMorningSunAndTheHorizonHaze)
{
    if (std::string_view(GetParam()) == "TopDownRTS2D")
        GTEST_SKIP() << "TopDownRTS2D is a 2D orthographic sprite template without a 3D sky or global post-process volume.";
    ECS::World world;
    LoadMainScene(world);
    if (HasFatalFailure())
        return;

    int skies = 0;
    world.Query<ECS::Read<Components::SkyEnvironment>>().Each(
        [&](ECS::EntityHandle, const Components::SkyEnvironment& sky)
        {
            ++skies;
            EXPECT_FLOAT_EQ(sky.TimeOfDayHours, 10.0f);
            EXPECT_FLOAT_EQ(sky.Latitude, 40.0f);
        });
    EXPECT_EQ(skies, 1);

    int fogs = 0;
    world.Query<ECS::Read<Components::PostProcessVolume>, ECS::Read<Components::HeightFogEffect>>().Each(
        [&](ECS::EntityHandle, const Components::PostProcessVolume& volume, const Components::HeightFogEffect& fog)
        {
            ++fogs;
            EXPECT_TRUE(volume.IsGlobal);
            EXPECT_TRUE(fog.Enabled);
            EXPECT_FLOAT_EQ(fog.Intensity, 1.0f);
            EXPECT_FLOAT_EQ(fog.Density, 1.0f);
            EXPECT_FLOAT_EQ(fog.MaxOpacity, 1.0f);
            EXPECT_FLOAT_EQ(fog.MinDistance, 150.0f);
            EXPECT_FLOAT_EQ(fog.SmoothLength, 150.0f);
            EXPECT_FLOAT_EQ(fog.MaxDistance, 3000.0f);
            EXPECT_FALSE(fog.HeightFogEnabled);
            EXPECT_EQ(fog.ColorMode, Components::HeightFogColorMode::SkyHorizon);
            EXPECT_FLOAT_EQ(fog.SkyFillEnd, 0.05f);
        });
    EXPECT_EQ(fogs, 1) << "the global post-process volume carries the height fog";

    int blooms = 0;
    world.Query<ECS::Read<Components::PostProcessVolume>, ECS::Read<Components::BloomEffect>>().Each(
        [&](ECS::EntityHandle, const Components::PostProcessVolume& volume, const Components::BloomEffect& bloom)
        {
            ++blooms;
            EXPECT_TRUE(volume.IsGlobal);
            EXPECT_TRUE(bloom.Enabled);
            EXPECT_FLOAT_EQ(bloom.Threshold, 0.18062502f);
            EXPECT_FLOAT_EQ(bloom.Knee, 0.2808203f);
            EXPECT_FLOAT_EQ(bloom.Intensity, 0.7525f);
            EXPECT_TRUE(bloom.AntiFlicker);
            EXPECT_FLOAT_EQ(bloom.Radius, 2.5f);
            EXPECT_EQ(bloom.Octaves, 8);
            EXPECT_FLOAT_EQ(bloom.Scatter, 0.5f);
            EXPECT_FLOAT_EQ(bloom.ScatteringAmount, 0.0f);
            EXPECT_FALSE(bloom.DepthVeilEnabled);
            EXPECT_FALSE(bloom.LensDirtEnabled);
        });
    EXPECT_EQ(blooms, 1);
}

INSTANTIATE_TEST_SUITE_P(BuiltIn, ShippedTemplateScene, testing::Values("Blank", "Basic3D", "TopDownRTS2D"),
                        [](const testing::TestParamInfo<const char*>& info) { return info.param; });

TEST(ShippedTemplateCatalog, TopDownRtsGraphsParseAndSimulatePlayably)
{
    const auto graphDir = TemplateRoot() / "TopDownRTS2D/Assets/Graphs";
    auto loadGraph = [&](const char* name) {
        std::ifstream file(graphDir / name);
        EXPECT_TRUE(file.is_open()) << (graphDir / name);
        const std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
        Graph::Model model;
        EXPECT_TRUE(Graph::FromJson(text, model)) << name;
        EXPECT_EQ(model.KindId, Graph::kKindIdGameLogic) << name;
        EXPECT_TRUE(model.Validate()) << name;
        return model;
    };

    const Graph::Model commander = loadGraph("RTSCommander.graph");
    const Graph::Model patrol = loadGraph("EnemyPatrol.graph");

    struct SimContext final : GameLogicRuntimeContext
    {
        std::map<std::string, std::string> Vars;
        std::map<std::string, GameLogicVec3> Positions{
            {"Blue Knight", {-3.5f, 0.8f, -0.1f}},
            {"Blue Archer", {-3.6f, -1.2f, -0.1f}},
            {"Red Raider", {3.3f, 0.0f, -0.1f}},
            {"Gold Mine", {-2.2f, 2.2f, -0.05f}},
            {"Selection Ring", {-3.5f, 0.8f, -0.08f}},
            {"Rally Flag", {-0.3f, -0.1f, -0.08f}},
        };
        std::map<GameLogicEntityId, std::string> IdToName{
            {1, "Blue Knight"}, {2, "Blue Archer"}, {3, "Red Raider"},
            {4, "Gold Mine"}, {5, "Selection Ring"}, {6, "Rally Flag"},
        };
        std::map<std::string, GameLogicEntityId> NameToId{
            {"Blue Knight", 1}, {"Blue Archer", 2}, {"Red Raider", 3},
            {"Gold Mine", 4}, {"Selection Ring", 5}, {"Rally Flag", 6},
        };
        GameLogicEntityId SelfId = 1;
        GameLogicPointerState Ptr{};
        std::string KeyPressed;
        float Dt = 0.25f;

        GameLogicEntityId Self() const override { return SelfId; }
        float GetDeltaTime() override { return Dt; }
        bool GetBoolVariable(std::string_view n, bool fb = false) override
        {
            const auto it = Vars.find(std::string(n));
            return it == Vars.end() ? fb : (it->second == "true" || it->second == "1");
        }
        float GetFloatVariable(std::string_view n, float fb = 0.0f) override
        {
            const auto it = Vars.find(std::string(n));
            return it == Vars.end() ? fb : std::stof(it->second);
        }
        std::string GetStringVariable(std::string_view n, std::string_view fb = {}) override
        {
            const auto it = Vars.find(std::string(n));
            return it == Vars.end() ? std::string(fb) : it->second;
        }
        void SetVariable(std::string_view n, std::string_view v) override { Vars[std::string(n)] = std::string(v); }
        GameLogicEntityId FindEntityByName(std::string_view n) override
        {
            const auto it = NameToId.find(std::string(n));
            return it == NameToId.end() ? 0 : it->second;
        }
        GameLogicVec3 GetPosition(GameLogicEntityId id) override
        {
            const auto it = IdToName.find(id);
            return it == IdToName.end() ? GameLogicVec3{} : Positions[it->second];
        }
        void SetPosition(GameLogicEntityId id, GameLogicVec3 p) override
        {
            const auto it = IdToName.find(id);
            if (it != IdToName.end())
                Positions[it->second] = p;
        }
        GameLogicPointerState GetPointerWorldPos(std::string_view, float) override { return Ptr; }
        bool IsKeyPressed(std::string_view key, std::string_view) override { return key == KeyPressed; }
    };

    SimContext sim;
    for (const auto& v : commander.Variables)
        sim.Vars[v.Name] = v.Value;

    GameLogicGraphExecutor exec;
    GameLogicExecutionTrace trace;

    // Click to march Blue Knight toward the stone bridge.
    sim.KeyPressed = "1";
    sim.Ptr.Valid = true;
    sim.Ptr.LeftClick = true;
    sim.Ptr.WorldPosition = {0.0f, 0.0f, -0.1f};
    ASSERT_TRUE(exec.Execute(commander, sim, &trace));
    EXPECT_FALSE(trace.StepLimitReached);
    EXPECT_EQ(sim.Vars["SelectedUnit"], "1");
    EXPECT_FLOAT_EQ(sim.Positions["Rally Flag"].X, 0.0f);
    EXPECT_GT(sim.Positions["Blue Knight"].X, -3.5f);

    // Enemy patrol moves Red Raider west toward the bridge.
    SimContext patrolSim;
    patrolSim.SelfId = 3;
    patrolSim.Vars["PatrolLeg"] = "0";
    patrolSim.Positions = sim.Positions;
    ASSERT_TRUE(exec.Execute(patrol, patrolSim, &trace));
    EXPECT_FALSE(trace.StepLimitReached);
    EXPECT_LT(patrolSim.Positions["Red Raider"].X, 3.3f);
}
