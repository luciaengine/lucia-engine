// Load the bytes shipped with the picker, including every template in its catalog.
#include <gtest/gtest.h>

#include "Assets/AssetRegistry.h"
#include "Components/Name.h"
#include "Components/Rendering/Camera.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/Sprite2D.h"
#include "Components/TileMap/TileMapLayerRef.h"
#include "Components/GameLogicGraphRef.h"
#include "NetworkingECS/Components/NetIdentity.h"
#include "NetworkingECS/Components/ReplicatedTransform.h"
#include "TileMap/TileMapAsset.h"
#include "TileMap/TileSetAsset.h"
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
    const auto templateAssets = TemplateRoot() / "TopDownRTS2D/Assets";
    const auto graphDir = templateAssets / "Graphs";

    // Verify TileMap + TileSet + 4 SNES audio clips exist and parse cleanly.
    {
        TileMap::TileSetAsset ts(GUID::Generate(), templateAssets / "TileMaps/Battlefield.tileset");
        ASSERT_TRUE(ts.Load());
        EXPECT_EQ(ts.Columns(), 16);
        EXPECT_EQ(ts.Rows(), 9);
        EXPECT_EQ(ts.Tiles().size(), 144u);
        EXPECT_EQ(ts.AtlasTexturePath(), "Textures/battlefield.png");
        const auto* tile1 = ts.FindTile(1);
        ASSERT_NE(tile1, nullptr);
        EXPECT_FLOAT_EQ(tile1->UV.U0, 0.0f);
        EXPECT_NEAR(tile1->UV.U1, 0.0625f, 1e-5f);
        EXPECT_FLOAT_EQ(tile1->UV.V0, 0.0f);
        EXPECT_NEAR(tile1->UV.V1, 1.0f / 9.0f, 1e-5f);
        const auto* tile144 = ts.FindTile(144);
        ASSERT_NE(tile144, nullptr);
        EXPECT_NEAR(tile144->UV.U1, 1.0f, 1e-5f);
        EXPECT_NEAR(tile144->UV.V1, 1.0f, 1e-5f);
        TileMap::TileMapAsset tm(GUID::Generate(), templateAssets / "TileMaps/Battlefield.tilemap");
        ASSERT_TRUE(tm.Load());
        const auto* layer = tm.Data().FindLayer(1);
        ASSERT_NE(layer, nullptr);
        EXPECT_EQ(layer->TileSetPath, "TileMaps/Battlefield.tileset");
        EXPECT_NE(layer->GetCell(0, 0), TileMap::kEmptyCell);
        EXPECT_NE(layer->GetCell(15, 8), TileMap::kEmptyCell);
        for (const char* wav : {"select.wav", "order.wav", "gold.wav", "victory.wav"})
            EXPECT_TRUE(std::filesystem::is_regular_file(templateAssets / "Audio" / wav)) << wav;
    }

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
            {"Red Fortress", {5.4f, 0.3f, -0.05f}},
            {"Gold Mine", {-2.2f, 2.2f, -0.05f}},
            {"Selection Ring", {-3.5f, 0.8f, -0.08f}},
            {"Rally Flag", {-0.3f, -0.1f, -0.08f}},
        };
        std::map<std::string, bool> Enabled{
            {"Red Raider", true},
            {"Red Fortress", true},
        };
        std::map<GameLogicEntityId, std::string> IdToName{
            {1, "Blue Knight"}, {2, "Blue Archer"}, {3, "Red Raider"},
            {4, "Gold Mine"}, {5, "Selection Ring"}, {6, "Rally Flag"},
            {7, "Red Fortress"},
        };
        std::map<std::string, GameLogicEntityId> NameToId{
            {"Blue Knight", 1}, {"Blue Archer", 2}, {"Red Raider", 3},
            {"Gold Mine", 4}, {"Selection Ring", 5}, {"Rally Flag", 6},
            {"Red Fortress", 7},
        };
        GameLogicEntityId SelfId = 1;
        GameLogicPointerState Ptr{};
        std::string KeyPressed;
        int PressedGamepad = -1;
        std::string PressedGamepadButton;
        int StickGamepad = -1;
        float StickX = 0.0f;
        float StickY = 0.0f;
        std::vector<std::string> SoundsPlayed;
        float Dt = 0.25f;

        GameLogicEntityId Self() const override { return SelfId; }
        float GetDeltaTime() override { return Dt; }
        void PlaySound(std::string_view clip, float, float, bool, bool, GameLogicVec3, int, int) override
        {
            SoundsPlayed.emplace_back(clip);
        }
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
        void Translate(GameLogicEntityId id, GameLogicVec3 delta) override
        {
            const GameLogicVec3 cur = GetPosition(id);
            SetPosition(id, {cur.X + delta.X, cur.Y + delta.Y, cur.Z + delta.Z});
        }
        void SetEntityEnabled(GameLogicEntityId id, bool enabled) override
        {
            const auto it = IdToName.find(id);
            if (it != IdToName.end())
                Enabled[it->second] = enabled;
        }
        GameLogicPointerState GetPointerWorldPos(std::string_view, float) override { return Ptr; }
        bool IsKeyPressed(std::string_view key, std::string_view) override { return key == KeyPressed; }
        float GetGamepadAxis(int pad, std::string_view axis) override
        {
            if (pad != StickGamepad)
                return 0.0f;
            if (axis == "LeftX")
                return StickX;
            if (axis == "LeftY")
                return StickY;
            return 0.0f;
        }
        bool IsGamepadButtonPressed(int pad, std::string_view button, std::string_view) override
        {
            return pad == PressedGamepad && button == PressedGamepadButton;
        }
    };

    SimContext sim;
    for (const auto& v : commander.Variables)
        sim.Vars[v.Name] = v.Value;

    GameLogicGraphExecutor exec;
    GameLogicExecutionTrace trace;

    // Player 1 mouse + keyboard: click directly on Blue Archer selects it without issuing a move order.
    sim.Ptr.Valid = true;
    sim.Ptr.LeftClick = true;
    sim.Ptr.WorldPosition = {-3.6f, -1.2f, -0.1f};
    ASSERT_TRUE(exec.Execute(commander, sim, &trace));
    EXPECT_FALSE(trace.StepLimitReached);
    EXPECT_EQ(sim.Vars["SelectedUnit"], "2");
    EXPECT_FLOAT_EQ(sim.Positions["Rally Flag"].X, -0.3f);
    ASSERT_GE(sim.SoundsPlayed.size(), 1u);
    EXPECT_EQ(sim.SoundsPlayed[0], "Audio/select.wav");

    // Click on bridge moves Rally Flag, marches Blue Archer, and plays order.wav.
    sim.SoundsPlayed.clear();
    sim.Ptr.WorldPosition = {0.0f, 0.0f, -0.1f};
    ASSERT_TRUE(exec.Execute(commander, sim, &trace));
    EXPECT_FALSE(trace.StepLimitReached);
    EXPECT_FLOAT_EQ(sim.Positions["Rally Flag"].X, 0.0f);
    EXPECT_GT(sim.Positions["Blue Archer"].X, -3.6f);
    ASSERT_GE(sim.SoundsPlayed.size(), 1u);
    EXPECT_EQ(sim.SoundsPlayed[0], "Audio/order.wav");

    // Select Blue Knight (1) and march to Gold Mine -> gold increases and gold.wav plays.
    sim.SoundsPlayed.clear();
    sim.KeyPressed = "1";
    sim.Ptr.LeftClick = false;
    sim.Positions["Blue Knight"] = {-2.2f, 2.2f, -0.1f};
    ASSERT_TRUE(exec.Execute(commander, sim, &trace));
    EXPECT_FALSE(trace.StepLimitReached);
    EXPECT_EQ(sim.Vars["SelectedUnit"], "1");
    EXPECT_GT(std::stof(sim.Vars["Gold"]), 100.0f);
    EXPECT_NE(std::find(sim.SoundsPlayed.begin(), sim.SoundsPlayed.end(), "Audio/gold.wav"),
              sim.SoundsPlayed.end());

    // Player 1 gamepad: DpadRight selects Archer and A orders march to steered flag.
    sim.KeyPressed.clear();
    sim.Ptr.LeftClick = false;
    sim.SoundsPlayed.clear();
    sim.PressedGamepad = 0;
    sim.PressedGamepadButton = "DpadRight";
    ASSERT_TRUE(exec.Execute(commander, sim, &trace));
    EXPECT_EQ(sim.Vars["SelectedUnit"], "2");
    sim.PressedGamepadButton = "A";
    sim.StickGamepad = 0;
    sim.StickX = 1.0f;
    ASSERT_TRUE(exec.Execute(commander, sim, &trace));
    EXPECT_GT(sim.Positions["Rally Flag"].X, 0.0f);
    EXPECT_FALSE(sim.SoundsPlayed.empty());

    // Ranged Archer combat defeats Red Raider, then Blue Knight captures Red Fortress.
    sim.PressedGamepad = -1;
    sim.StickGamepad = -1;
    sim.SoundsPlayed.clear();
    sim.Positions["Blue Archer"] = {1.0f, 0.0f, -0.1f}; // distance 2.3 < 2.8 ranged reach
    sim.Vars["ArcherTarget"] = "1.0, 0.0, -0.1";
    ASSERT_TRUE(exec.Execute(commander, sim, &trace));
    EXPECT_FALSE(trace.StepLimitReached);
    EXPECT_EQ(sim.Vars["EnemyDefeated"], "true");
    EXPECT_FALSE(sim.Enabled["Red Raider"]);
    EXPECT_NE(std::find(sim.SoundsPlayed.begin(), sim.SoundsPlayed.end(), "Audio/victory.wav"),
              sim.SoundsPlayed.end());

    sim.SoundsPlayed.clear();
    sim.Positions["Blue Knight"] = {4.4f, 0.3f, -0.1f}; // distance 1.0 < 1.7 siege reach
    sim.Vars["KnightTarget"] = "4.4, 0.3, -0.1";
    ASSERT_TRUE(exec.Execute(commander, sim, &trace));
    EXPECT_FALSE(trace.StepLimitReached);
    EXPECT_EQ(sim.Vars["FortressCaptured"], "true");
    EXPECT_FALSE(sim.Enabled["Red Fortress"]);
    EXPECT_NE(std::find(sim.SoundsPlayed.begin(), sim.SoundsPlayed.end(), "Audio/victory.wav"),
              sim.SoundsPlayed.end());

    // Pressing R resets the battlefield cleanly.
    sim.KeyPressed = "R";
    ASSERT_TRUE(exec.Execute(commander, sim, &trace));
    EXPECT_FALSE(trace.StepLimitReached);
    EXPECT_EQ(sim.Vars["EnemyDefeated"], "false");
    EXPECT_EQ(sim.Vars["FortressCaptured"], "false");
    EXPECT_TRUE(sim.Enabled["Red Raider"]);
    EXPECT_TRUE(sim.Enabled["Red Fortress"]);
    EXPECT_FLOAT_EQ(sim.Positions["Blue Knight"].X, -3.5f);
    EXPECT_FLOAT_EQ(sim.Positions["Blue Archer"].X, -3.6f);
    EXPECT_FLOAT_EQ(sim.Positions["Red Raider"].X, 3.3f);

    // Enemy AI patrol moves Red Raider west; Player 2 (Gamepad 1) overrides it directly.
    SimContext patrolSim;
    patrolSim.SelfId = 3;
    patrolSim.Vars["PatrolLeg"] = "0";
    patrolSim.Positions = sim.Positions;
    ASSERT_TRUE(exec.Execute(patrol, patrolSim, &trace));
    EXPECT_FALSE(trace.StepLimitReached);
    const float aiX = patrolSim.Positions["Red Raider"].X;
    EXPECT_LT(aiX, 3.3f);

    patrolSim.StickGamepad = 1;
    patrolSim.StickX = 1.0f;
    ASSERT_TRUE(exec.Execute(patrol, patrolSim, &trace));
    EXPECT_GT(patrolSim.Positions["Red Raider"].X, aiX);
}
