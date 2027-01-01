// Load the bytes shipped with the picker, including every template in its catalog.
#include <gtest/gtest.h>

#include "Assets/AssetRegistry.h"
#include "Components/GameplayTags.h"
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
#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentFieldRegistry.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "Engine/GameUI/PlaytestFiles.h"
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
#include <nlohmann/json.hpp>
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
        // The script compiler registers these fields when the game opens. This scene-only
        // suite exercises the same field table without starting the managed host.
        if (std::string_view(GetParam()) == "LanternPoint")
        {
            m_Handling = ECS::ComponentRegistry::RegisterBlobComponent("BoatHandling", 2 * sizeof(float));
            ASSERT_NE(m_Handling, 0u);
            const ECS::FieldInfo fields[] = {
                {"CruiseSpeed", 0, sizeof(float), ECS::FieldTypeId::Float},
                {"Rocking", sizeof(float), sizeof(float), ECS::FieldTypeId::Float}
            };
            const float defaults[2]{};
            ECS::ComponentFactory::RegisterDefaultBytes(m_Handling, defaults, sizeof(defaults), true);
            ECS::ComponentFieldRegistry::RegisterOwned(m_Handling, fields, "BoatHandling");
        }
    }

    void TearDown() override
    {
        if (m_Handling)
        {
            ECS::ComponentFactory::UnregisterForTests(m_Handling);
            ECS::ComponentFieldRegistry::UnregisterForTests(m_Handling);
            ECS::ComponentRegistry::UnregisterComponentForTests(m_Handling);
        }
    }

    ECS::ComponentTypeId m_Handling = 0;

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
    // TopDownRTS2D is marked "hidden": true in manifest.json so it stays out of the Project Picker popup,
    // while its staged scene and graphs remain verified by ShippedTemplateScene and
    // TopDownRtsGraphsParseAndSimulatePlayably below.
    EXPECT_EQ(paths, (std::set<std::string>{"Blank", "Basic3D", "LanternPoint"}));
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
            {"build_pad", {"Build Pad", false}},
            {"shadow_keep", {"Shadow Keep", false}},
            {"shadow_fortress", {"Shadow Fortress", false}},
            {"shadow_mine", {"Shadow Mine", false}},
            {"shadow_tower", {"Shadow Tower", false}},
            {"shadow_knight", {"Shadow Knight", false}},
            {"shadow_archer", {"Shadow Archer", false}},
            {"shadow_harvester", {"Shadow Harvester", false}},
            {"shadow_vanguard", {"Shadow Vanguard", false}},
            {"shadow_raider", {"Shadow Raider", false}},
            {"shadow_brute", {"Shadow Brute", false}},
            {"shadow_hexwisp", {"Shadow Hexwisp", false}},
            {"blue_keep", {"Blue Keep", false}},
            {"red_fortress", {"Red Fortress", false}},
            {"gold_mine", {"Gold Mine", false}},
            {"guard_tower", {"Guard Tower", false}},
            {"selection_ring", {"Selection Ring", false}},
            {"selection_ring_2", {"Selection Ring 2", false}},
            {"selection_ring_3", {"Selection Ring 3", false}},
            {"selection_ring_4", {"Selection Ring 4", false}},
            {"hover_ring", {"Hover Ring", false}},
            {"hover_ring_2", {"Hover Ring 2", false}},
            {"hover_ring_3", {"Hover Ring 3", false}},
            {"hover_ring_4", {"Hover Ring 4", false}},
            {"hover_ring_castle", {"Hover Ring Castle", false}},
            {"target_reticle", {"Target Reticle", false}},
            {"target_reticle_castle", {"Target Reticle Castle", false}},
            {"order_ping", {"Order Ping", false}},
            {"rally_flag", {"Rally Flag", false}},
            {"blue_knight", {"Blue Knight", false}},
            {"blue_archer", {"Blue Archer", false}},
            {"blue_harvester", {"Blue Harvester", false}},
            {"blue_vanguard", {"Blue Vanguard", false}},
            {"red_raider", {"Red Raider", false}},
            {"red_brute", {"Red Brute", false}},
            {"red_archer", {"Red Archer", false}},
            {"arrow_bolt", {"Arrow Bolt", false}},
            {"tower_bolt", {"Tower Bolt", false}},
            {"keep_bolt", {"Keep Bolt", false}},
            {"enemy_bolt", {"Enemy Bolt", false}},
            {"hex_bolt", {"Hex Bolt", false}},
            {"hit_spark", {"Hit Spark", false}},
            {"explosion_fx", {"Explosion FX", false}},
            {"selection_box", {"Selection Box", false}},
            {"selection_edge_top", {"Selection Edge Top", false}},
            {"selection_edge_bottom", {"Selection Edge Bottom", false}},
            {"selection_edge_left", {"Selection Edge Left", false}},
            {"selection_edge_right", {"Selection Edge Right", false}},
            {"sun_motes", {"Sun Motes", false}},
            {"sun_god_rays", {"Sun God Rays", false}},
            {"sun_god_rays_2", {"Sun God Rays 2", false}},
            {"atmosphere_vignette", {"Atmosphere Vignette", false}},
            {"hp_bg_knight", {"HP Bg Knight", false}},
            {"hp_fill_knight", {"HP Fill Knight", false}},
            {"hp_bg_archer", {"HP Bg Archer", false}},
            {"hp_fill_archer", {"HP Fill Archer", false}},
            {"hp_bg_harvester", {"HP Bg Harvester", false}},
            {"hp_fill_harvester", {"HP Fill Harvester", false}},
            {"hp_bg_vanguard", {"HP Bg Vanguard", false}},
            {"hp_fill_vanguard", {"HP Fill Vanguard", false}},
            {"hp_bg_tower", {"HP Bg Tower", false}},
            {"hp_fill_tower", {"HP Fill Tower", false}},
            {"hp_bg_keep", {"HP Bg Keep", false}},
            {"hp_fill_keep", {"HP Fill Keep", false}},
            {"hp_bg_raider", {"HP Bg Raider", false}},
            {"hp_fill_raider", {"HP Fill Raider", false}},
            {"hp_bg_brute", {"HP Bg Brute", false}},
            {"hp_fill_brute", {"HP Fill Brute", false}},
            {"hp_bg_hexwisp", {"HP Bg Hexwisp", false}},
            {"hp_fill_hexwisp", {"HP Fill Hexwisp", false}},
            {"hp_bg_fortress", {"HP Bg Fortress", false}},
            {"hp_fill_fortress", {"HP Fill Fortress", false}},
            {"rts_hud", {"RTS HUD", false}},
            {"rts_commander", {"RTS Commander", false}},
            {"rts_red_commander", {"RTS Red Commander", false}},
            {"rts_combat", {"RTS Combat System", false}},
            {"rts_production", {"RTS Production", false}},
            {"rts_waves", {"RTS Waves", false}},
            {"atmosphere_fx", {"Atmosphere FX", false}},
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
    else if (std::string_view(GetParam()) == "LanternPoint")
    {
        expected.insert({
            {"water", {"Harbor", true}},
            {"glints", {"Sun on the water", true}},
            {"reef", {"Outer reef", true}},
            {"point", {"Beacon Hill", true}},
            {"lighthouse", {"Lighthouse", true}},
            {"door", {"Keeper’s door", true}},
            {"room", {"Lantern room", true}},
            {"beach", {"Drift Beach", true}},
            {"wreck", {"Shipwreck", true}},
            {"key", {"Brass key", true}},
            {"boat", {"Cutter", true}},
            {"wake", {"Bow wave", true}},
            {"birds", {"Arctic terns", true}},
            {"buoys", {"Channel markers", true}},
            {"hud", {"Harbor guide", false}},
        });
        std::set<std::string> tagged;
        world.Query<ECS::Read<Components::GameplayTags>, ECS::Read<Components::SceneEntityTag>>().Each(
            [&](ECS::EntityHandle entity, const Components::GameplayTags& tags, const Components::SceneEntityTag& id)
            {
                EXPECT_TRUE(tagged.insert(tags.Names).second);
                if (id.View() == "boat")
                {
                    ASSERT_TRUE(tags.Contains("Lantern.Boat", true));
                    float values[2]{};
                    std::size_t written = 0;
                    ASSERT_TRUE(world.ReadComponentBytes(entity, m_Handling, values, sizeof(values), written));
                    ASSERT_EQ(written, sizeof(values));
                    EXPECT_FLOAT_EQ(values[0], 3.65f);
                    EXPECT_FLOAT_EQ(values[1], 1);
                }
            });
        const auto plans = TemplateRoot() / GetParam() / "ProjectSettings/Playtests";
        for (const auto* name : {"Playthrough", "World", "Return", "Acquire", "Carrying", "Crew"})
        {
            nlohmann::json plan;
            std::string digest;
            const auto reason = PlaytestFiles::Load(plans / (std::string(name) + ".json"),
                                                    std::string_view(name) == "World" || std::string_view(name) == "Crew",
                                                    plan, digest);
            EXPECT_TRUE(reason.empty()) << name << " - " << reason;
        }
        EXPECT_EQ(tagged, (std::set<std::string>{"Lantern.Boat", "Lantern.Door", "Lantern.Key", "Lantern.Room",
                                                "Lantern.Wake", "Lantern.Birds", "Lantern.Buoys", "Lantern.Sparkle"}));
        world.Query<ECS::Read<Components::MeshRenderer>>().Each([&](const Components::MeshRenderer& renderer)
        {
            for (const GUID guid : {renderer.modelAssetGuid.ToGuid(), renderer.materialAssetGuid.ToGuid()})
            {
                std::filesystem::path path;
                AssetType type{};
                ASSERT_TRUE(TryGetPathAndType(guid, path, type));
                EXPECT_TRUE(std::filesystem::is_regular_file(ResolveAssetPath(path))) << path;
            }
        });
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

INSTANTIATE_TEST_SUITE_P(BuiltIn, ShippedTemplateScene, testing::Values("Blank", "Basic3D", "LanternPoint", "TopDownRTS2D"),
                        [](const testing::TestParamInfo<const char*>& info) { return info.param; });

TEST(ShippedTemplateCatalog, TopDownRtsGraphsParseAndSimulatePlayably)
{
    const auto templateAssets = TemplateRoot() / "TopDownRTS2D/Assets";
    const auto graphDir = templateAssets / "Graphs";

    // Verify TileMap + TileSet + retro 16-bit audio clips exist and parse cleanly.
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
        for (const char* wav : {"select.wav", "order.wav", "attack_order.wav", "sword.wav", "bow.wav",
                                "hit.wav", "explosion.wav", "gold.wav", "train.wav", "victory.wav", "defeat.wav"})
            EXPECT_TRUE(std::filesystem::is_regular_file(templateAssets / "Audio" / wav)) << wav;
        for (const char* tex : {"harvester_blue.png", "vanguard_blue.png", "brute_red.png", "archer_red.png",
                                "guard_tower.png", "build_pad.png", "order_ping.png",
                                "hover_ring_castle.png", "target_reticle_castle.png", "ui_wave.png",
                                "selection_box.png", "selection_edge.png",
                                "health_bar_bg.png", "health_bar_fill.png", "arrow_projectile.png",
                                "enemy_bolt.png", "hit_spark.png", "explosion.png",
                                "shadow_unit.png", "shadow_building.png", "shadow_mine.png", "shadow_tower.png",
                                "god_rays.png", "god_rays_2.png", "sun_motes.png", "atmosphere_vignette.png"})
            EXPECT_TRUE(std::filesystem::is_regular_file(templateAssets / "Textures" / tex)) << tex;
        EXPECT_TRUE(std::filesystem::is_regular_file(templateAssets / "UI/RTSHud.uxml"));
        EXPECT_TRUE(std::filesystem::is_regular_file(templateAssets / "UI/RTSHud.css"));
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
    const Graph::Model redCommander = loadGraph("RTSRedCommander.graph");
    const Graph::Model combat = loadGraph("RTSCombat.graph");
    const Graph::Model hud = loadGraph("RTSHud.graph");
    const Graph::Model harvester = loadGraph("RTSHarvesterAI.graph");
    const Graph::Model production = loadGraph("RTSProduction.graph");
    const Graph::Model waves = loadGraph("RTSWaveAI.graph");
    const Graph::Model patrol = loadGraph("EnemyPatrol.graph");
    const Graph::Model guard = loadGraph("EnemyGuard.graph");
    const Graph::Model caster = loadGraph("EnemyCaster.graph");
    const Graph::Model atmos = loadGraph("AtmosphereFX.graph");

    EXPECT_LE(hud.Nodes.size(), 15u);
    EXPECT_LE(commander.Nodes.size(), 15u);
    EXPECT_LE(combat.Nodes.size(), 15u);
    EXPECT_LE(production.Nodes.size(), 15u);
    auto hasNestedGroup = [](const Graph::Model& model) {
        for (const auto& node : model.Nodes)
        {
            if (node.TypeId != "Group") continue;
            auto it = node.Extensions.find("subgraph");
            if (it == node.Extensions.end()) continue;
            const std::string* json = it->second.TryString();
            if (!json) continue;
            Graph::Model sub;
            if (!Graph::FromJson(*json, sub)) continue;
            for (const auto& subNode : sub.Nodes)
                if (subNode.TypeId == "Group") return true;
        }
        return false;
    };
    EXPECT_TRUE(hasNestedGroup(hud));
    EXPECT_TRUE(hasNestedGroup(commander));
    EXPECT_TRUE(hasNestedGroup(combat));

    struct WorldState
    {
        std::map<std::string, std::string> Globals;
        std::map<std::string, GameLogicVec3> Positions{
            {"Blue Keep", {-5.85f, 0.5f, -0.05f}},
            {"Red Fortress", {5.85f, 0.5f, -0.05f}},
            {"Gold Mine", {-2.2f, 2.2f, -0.05f}},
            {"Build Pad", {-1.55f, -1.65f, -0.025f}},
            {"Guard Tower", {-1.55f, -1.65f, -0.05f}},
            {"Blue Knight", {-3.35f, 0.2f, -0.1f}},
            {"Blue Archer", {-3.85f, -1.25f, -0.1f}},
            {"Blue Harvester", {-2.35f, 1.05f, -0.1f}},
            {"Blue Vanguard", {-4.25f, -0.35f, -0.1f}},
            {"Red Raider", {2.75f, 0.35f, -0.1f}},
            {"Red Brute", {3.85f, -0.75f, -0.1f}},
            {"Red Archer", {4.45f, 0.95f, -0.1f}},
            {"Rally Flag", {-0.1f, -0.35f, -0.08f}},
            {"Selection Ring", {-3.35f, 0.2f, -0.08f}},
            {"Selection Ring 2", {-3.85f, -1.25f, -0.08f}},
            {"Selection Ring 3", {-2.35f, 1.05f, -0.08f}},
            {"Selection Ring 4", {-4.25f, -0.35f, -0.08f}},
            {"Hover Ring", {-3.35f, 0.2f, -0.075f}},
            {"Hover Ring 2", {-3.85f, -1.25f, -0.075f}},
            {"Hover Ring 3", {-2.35f, 1.05f, -0.075f}},
            {"Hover Ring 4", {-4.25f, -0.35f, -0.075f}},
            {"Hover Ring Castle", {-5.85f, 0.5f, -0.14f}},
            {"Target Reticle", {2.75f, 0.35f, -0.17f}},
            {"Target Reticle Castle", {5.85f, 0.5f, -0.17f}},
            {"Order Ping", {0.0f, 0.0f, -0.17f}},
            {"Selection Box", {0.0f, 0.0f, -0.15f}},
            {"Selection Edge Top", {0.0f, 0.0f, -0.16f}},
            {"Selection Edge Bottom", {0.0f, 0.0f, -0.16f}},
            {"Selection Edge Left", {0.0f, 0.0f, -0.16f}},
            {"Selection Edge Right", {0.0f, 0.0f, -0.16f}},
            {"Arrow Bolt", {0.0f, 0.0f, -0.18f}},
            {"Tower Bolt", {0.0f, 0.0f, -0.18f}},
            {"Keep Bolt", {0.0f, 0.0f, -0.18f}},
            {"Enemy Bolt", {0.0f, 0.0f, -0.18f}},
            {"Hex Bolt", {0.0f, 0.0f, -0.18f}},
            {"Hit Spark", {0.0f, 0.0f, -0.22f}},
            {"Explosion FX", {0.0f, 0.0f, -0.23f}},
        };
        std::map<std::string, GameLogicVec3> Scales;
        std::map<std::string, GameLogicVec3> Tints;
        std::map<std::string, bool> Enabled{
            {"Selection Box", false},
            {"Selection Edge Top", false}, {"Selection Edge Bottom", false},
            {"Selection Edge Left", false}, {"Selection Edge Right", false},
            {"Arrow Bolt", false}, {"Tower Bolt", false}, {"Keep Bolt", false},
            {"Enemy Bolt", false}, {"Hex Bolt", false}, {"Order Ping", false},
            {"Hit Spark", false}, {"Explosion FX", false},
            {"Build Pad", true}, {"Guard Tower", false}, {"Blue Vanguard", false},
            {"Blue Knight", true}, {"Blue Archer", true}, {"Blue Harvester", true},
            {"Blue Keep", true}, {"Red Raider", true}, {"Red Brute", true}, {"Red Archer", true}, {"Red Fortress", true},
        };
        std::map<GameLogicEntityId, std::string> IdToName;
        std::map<std::string, GameLogicEntityId> NameToId;
        std::vector<std::string> SoundsPlayed;
        std::map<std::string, std::string> UiText;
        std::map<std::string, float> UiProgress;
        std::map<std::string, bool> UiPanelVisible;
        std::map<std::string, std::set<std::string>> UiClasses;
        std::set<std::string> ClickedButtons;

        GameLogicEntityId EnsureId(const std::string& n)
        {
            if (auto it = NameToId.find(n); it != NameToId.end())
                return it->second;
            const GameLogicEntityId id = static_cast<GameLogicEntityId>(NameToId.size() + 1);
            NameToId[n] = id;
            IdToName[id] = n;
            return id;
        }
    };

    struct SimContext final : GameLogicRuntimeContext
    {
        WorldState& W;
        std::map<std::string, std::string> Locals;
        std::set<std::string> GlobalNames;
        GameLogicEntityId SelfId = 1;
        GameLogicPointerState Ptr{};
        std::string KeyPressed;
        std::string KeyHeld;
        int PressedGamepad = -1;
        std::string PressedGamepadButton;
        int StickGamepad = -1;
        float StickX = 0.0f;
        float StickY = 0.0f;
        float Dt = 0.25f;

        explicit SimContext(WorldState& w, const Graph::Model& m) : W(w)
        {
            for (const auto& v : m.Variables)
            {
                if (v.IsGlobal)
                {
                    GlobalNames.insert(v.Name);
                    W.Globals.emplace(v.Name, v.Value);
                }
                else
                {
                    Locals[v.Name] = v.Value;
                }
            }
        }

        std::map<std::string, std::string>& StoreFor(const std::string& k)
        {
            return GlobalNames.contains(k) ? W.Globals : Locals;
        }
        GameLogicEntityId Self() const override { return SelfId; }
        float GetDeltaTime() override { return Dt; }
        void PlaySound(std::string_view clip, float, float, bool, bool, GameLogicVec3, int, int) override
        {
            W.SoundsPlayed.emplace_back(clip);
        }
        bool GetBoolVariable(std::string_view n, bool fb = false) override
        {
            const std::string k(n);
            auto& s = StoreFor(k);
            auto it = s.find(k);
            return it == s.end() ? fb : (it->second == "true" || it->second == "1");
        }
        float GetFloatVariable(std::string_view n, float fb = 0.0f) override
        {
            const std::string k(n);
            auto& s = StoreFor(k);
            auto it = s.find(k);
            return it == s.end() ? fb : std::stof(it->second);
        }
        std::string GetStringVariable(std::string_view n, std::string_view fb = {}) override
        {
            const std::string k(n);
            auto& s = StoreFor(k);
            auto it = s.find(k);
            return it == s.end() ? std::string(fb) : it->second;
        }
        void SetVariable(std::string_view n, std::string_view v) override
        {
            const std::string k(n);
            StoreFor(k)[k] = std::string(v);
        }
        GameLogicEntityId FindEntityByName(std::string_view n) override { return n.empty() ? 0 : W.EnsureId(std::string(n)); }
        GameLogicVec3 GetPosition(GameLogicEntityId id) override
        {
            auto it = W.IdToName.find(id);
            return it == W.IdToName.end() ? GameLogicVec3{} : W.Positions[it->second];
        }
        void SetPosition(GameLogicEntityId id, GameLogicVec3 p) override
        {
            if (auto it = W.IdToName.find(id); it != W.IdToName.end())
                W.Positions[it->second] = p;
        }
        void Translate(GameLogicEntityId id, GameLogicVec3 d) override
        {
            const auto c = GetPosition(id);
            SetPosition(id, {c.X + d.X, c.Y + d.Y, c.Z + d.Z});
        }
        void SetScale(GameLogicEntityId id, GameLogicVec3 s) override
        {
            if (auto it = W.IdToName.find(id); it != W.IdToName.end())
                W.Scales[it->second] = s;
        }
        void SetSpriteTint(GameLogicEntityId id, GameLogicVec3 c, float) override
        {
            if (auto it = W.IdToName.find(id); it != W.IdToName.end())
                W.Tints[it->second] = c;
        }
        void SetEntityEnabled(GameLogicEntityId id, bool en) override
        {
            if (auto it = W.IdToName.find(id); it != W.IdToName.end())
                W.Enabled[it->second] = en;
        }
        GameLogicPointerState GetPointerWorldPos(std::string_view, float) override { return Ptr; }
        bool IsKeyPressed(std::string_view key, std::string_view mode) override
        {
            return mode == "held" ? key == KeyHeld : key == KeyPressed;
        }
        float GetGamepadAxis(int pad, std::string_view axis) override
        {
            if (pad != StickGamepad) return 0.0f;
            if (axis == "LeftX") return StickX;
            if (axis == "LeftY") return StickY;
            return 0.0f;
        }
        bool IsGamepadButtonPressed(int pad, std::string_view button, std::string_view) override
        {
            return pad == PressedGamepad && button == PressedGamepadButton;
        }
        void ShowPanel(std::string_view panel) override { W.UiPanelVisible[std::string(panel)] = true; }
        void HidePanel(std::string_view panel) override { W.UiPanelVisible[std::string(panel)] = false; }
        void SetText(std::string_view element, std::string_view text) override
        {
            W.UiText[std::string(element)] = std::string(text);
        }
        void SetProgress(std::string_view element, float value) override
        {
            W.UiProgress[std::string(element)] = value;
        }
        void SetElementClass(std::string_view element, std::string_view className, bool enabled) override
        {
            auto& cls = W.UiClasses[std::string(element)];
            if (enabled)
                cls.insert(std::string(className));
            else
                cls.erase(std::string(className));
        }
        bool WasUIButtonClicked(std::string_view element) override
        {
            return W.ClickedButtons.contains(std::string(element));
        }
    };

    WorldState world;
    SimContext cmdCtx(world, commander);
    SimContext redCmdCtx(world, redCommander);
    SimContext combatCtx(world, combat);
    SimContext hudCtx(world, hud);
    SimContext harvCtx(world, harvester);
    SimContext prodCtx(world, production);
    SimContext waveCtx(world, waves);
    SimContext patrolCtx(world, patrol);
    SimContext guardCtx(world, guard);
    SimContext casterCtx(world, caster);
    harvCtx.SelfId = world.EnsureId("Blue Harvester");
    patrolCtx.SelfId = world.EnsureId("Red Raider");
    guardCtx.SelfId = world.EnsureId("Red Brute");
    casterCtx.SelfId = world.EnsureId("Red Archer");

    GameLogicGraphExecutor exec;
    GameLogicExecutionTrace trace;
    auto hasSound = [&](const std::string& s) {
        return std::find(world.SoundsPlayed.begin(), world.SoundsPlayed.end(), s) != world.SoundsPlayed.end();
    };

    // 1. Drag-box group selection selects BOTH Sunblade and Starweaver.
    cmdCtx.Ptr = {{-4.2f, -1.5f, -0.1f}, true, true, false, true, false, false};
    ASSERT_TRUE(exec.Execute(commander, cmdCtx, &trace));
    EXPECT_FALSE(trace.StepLimitReached);
    cmdCtx.Ptr = {{-3.0f, 1.4f, -0.1f}, true, false, false, true, false, false};
    ASSERT_TRUE(exec.Execute(commander, cmdCtx, &trace));
    EXPECT_TRUE(world.Enabled["Selection Box"]);
    EXPECT_TRUE(world.Enabled["Selection Edge Top"]);
    EXPECT_TRUE(world.Enabled["Selection Edge Bottom"]);
    EXPECT_TRUE(world.Enabled["Selection Edge Left"]);
    EXPECT_TRUE(world.Enabled["Selection Edge Right"]);
    EXPECT_NEAR(world.Scales["Selection Edge Top"].Y, 0.055f, 1e-4f);
    EXPECT_NEAR(world.Scales["Selection Edge Left"].X, 0.055f, 1e-4f);
    cmdCtx.Ptr = {{-3.0f, 1.4f, -0.1f}, true, false, false, false, false, true};
    ASSERT_TRUE(exec.Execute(commander, cmdCtx, &trace));
    EXPECT_FALSE(world.Enabled["Selection Box"]);
    EXPECT_EQ(world.Globals["SelKnight"], "true");
    EXPECT_EQ(world.Globals["SelArcher"], "true");
    EXPECT_EQ(world.Globals["SelHarvester"], "false");
    EXPECT_TRUE(hasSound("Audio/select.wav"));

    // 2. Right-click open ground moves group in formation and triggers Order Ping!
    world.SoundsPlayed.clear();
    cmdCtx.Ptr = {{0.0f, 0.0f, -0.1f}, true, false, true, false, false, false};
    ASSERT_TRUE(exec.Execute(commander, cmdCtx, &trace));
    EXPECT_FALSE(trace.StepLimitReached);
    EXPECT_TRUE(hasSound("Audio/order.wav"));
    EXPECT_TRUE(world.Enabled["Order Ping"]);
    EXPECT_GT(std::stof(world.Globals["OrderPingTimer"]), 0.0f);
    EXPECT_NE(world.Globals["KnightTarget"], world.Globals["ArcherTarget"]);

    // 3. Right-click Emberimp issues attack order (attack_order.wav + FocusEnemy=1 + hostile ping).
    world.SoundsPlayed.clear();
    cmdCtx.Ptr = {world.Positions["Red Raider"], true, false, true, false, false, false};
    ASSERT_TRUE(exec.Execute(commander, cmdCtx, &trace));
    EXPECT_EQ(world.Globals["FocusEnemy"], "1");
    EXPECT_EQ(world.Globals["OrderPingHostile"], "true");
    EXPECT_TRUE(hasSound("Audio/attack_order.wav"));

    // 4. Automated Harvester shuttle loop (Crystal Grotto -> mine -> Sun Citadel -> +50 Gold).
    world.SoundsPlayed.clear();
    world.Globals["Gold"] = "100";
    world.Globals["HarvestState"] = "1";
    harvCtx.Dt = 0.5f;
    for (int i = 0; i < 20 && std::stof(world.Globals["Gold"]) < 149.0f; ++i)
        ASSERT_TRUE(exec.Execute(harvester, harvCtx, &trace));
    EXPECT_FALSE(trace.StepLimitReached);
    EXPECT_FLOAT_EQ(std::stof(world.Globals["Gold"]), 150.0f);
    EXPECT_TRUE(hasSound("Audio/gold.wav"));

    // 5. Timed unit training (Mosswarden) via HUD button -> TrainTimer -> deploys Blue Vanguard (130 HP).
    world.SoundsPlayed.clear();
    world.ClickedButtons = {"btn-reinforce"};
    ASSERT_TRUE(exec.Execute(hud, hudCtx, &trace));
    world.ClickedButtons.clear();
    prodCtx.Dt = 0.5f;
    ASSERT_TRUE(exec.Execute(production, prodCtx, &trace));
    EXPECT_FALSE(trace.StepLimitReached);
    EXPECT_GT(std::stof(world.Globals["TrainTimer"]), 0.0f);
    for (int i = 0; i < 8; ++i)
        ASSERT_TRUE(exec.Execute(production, prodCtx, &trace));
    EXPECT_FLOAT_EQ(std::stof(world.Globals["VanguardHP"]), 130.0f);
    EXPECT_TRUE(world.Enabled["Blue Vanguard"]);
    EXPECT_TRUE(hasSound("Audio/train.wav"));

    // 6. Base building: Sun Watchtower completes on Build Pad and fires Tower Bolt at enemies!
    world.Globals["Gold"] = "300";
    world.ClickedButtons = {"btn-build-tower"};
    ASSERT_TRUE(exec.Execute(hud, hudCtx, &trace));
    world.ClickedButtons.clear();
    for (int i = 0; i < 8; ++i)
        ASSERT_TRUE(exec.Execute(production, prodCtx, &trace));
    EXPECT_EQ(world.Globals["TowerState"], "2");
    EXPECT_FLOAT_EQ(std::stof(world.Globals["TowerHP"]), 150.0f);
    EXPECT_TRUE(world.Enabled["Guard Tower"]);
    EXPECT_FALSE(world.Enabled["Build Pad"]);

    // 7. Sun Forge tech upgrade (+10 ATK).
    world.ClickedButtons = {"btn-upgrade-forge"};
    ASSERT_TRUE(exec.Execute(hud, hudCtx, &trace));
    world.ClickedButtons.clear();
    ASSERT_TRUE(exec.Execute(production, prodCtx, &trace));
    EXPECT_EQ(world.Globals["ForgeLevel"], "1");

    // 8. Combat: Knight sword, Archer Starbolt, Watchtower Tower Bolt, and health bars.
    world.SoundsPlayed.clear();
    world.Positions["Blue Knight"] = {1.8f, 0.35f, -0.1f};
    world.Positions["Blue Archer"] = {0.2f, 0.35f, -0.1f};
    world.Positions["Red Raider"] = {1.8f, -1.0f, -0.1f};
    combatCtx.Dt = 0.05f;
    ASSERT_TRUE(exec.Execute(combat, combatCtx, &trace));
    EXPECT_FALSE(trace.StepLimitReached);
    EXPECT_LT(std::stof(world.Globals["RaiderHP"]), 110.0f);
    EXPECT_TRUE(world.Enabled["Arrow Bolt"]);
    EXPECT_TRUE(world.Enabled["Tower Bolt"]);
    EXPECT_TRUE(world.Enabled["Hit Spark"]);

    // 9. Explicit Selection Readout in HUD (single unit, squad, Sun Citadel).
    world.Globals["SelKnight"] = "true"; world.Globals["SelArcher"] = "false";
    world.Globals["SelHarvester"] = "false"; world.Globals["SelVanguard"] = "false";
    world.Globals["SelBuilding"] = "0";
    ASSERT_TRUE(exec.Execute(hud, hudCtx, &trace));
    EXPECT_FALSE(trace.StepLimitReached);
    EXPECT_EQ(world.UiText["selected-name-label"], "SELECTED: SUNBLADE (MELEE)");
    world.Globals["SelArcher"] = "true";
    ASSERT_TRUE(exec.Execute(hud, hudCtx, &trace));
    EXPECT_EQ(world.UiText["selected-name-label"], "SELECTED: SQUAD (2 UNITS)");
    world.Globals["SelKnight"] = "false"; world.Globals["SelArcher"] = "false";
    world.Globals["SelBuilding"] = "1";
    ASSERT_TRUE(exec.Execute(hud, hudCtx, &trace));
    EXPECT_EQ(world.UiText["selected-name-label"], "SELECTED: SUN CITADEL");

    // 10. Full-size castle hover preselection.
    cmdCtx.Ptr = {world.Positions["Blue Keep"], false, false, false, false, false, false};
    ASSERT_TRUE(exec.Execute(commander, cmdCtx, &trace));
    EXPECT_TRUE(world.Enabled["Hover Ring Castle"]);
    cmdCtx.Ptr = {world.Positions["Red Fortress"], false, false, false, false, false, false};
    ASSERT_TRUE(exec.Execute(commander, cmdCtx, &trace));
    EXPECT_TRUE(world.Enabled["Target Reticle Castle"]);

    // 11. Enemy Wave AI increments wave and revives fallen Emberimp.
    world.Globals["RaiderHP"] = "0";
    world.Globals["WaveTimer"] = "0.1";
    waveCtx.Dt = 0.25f;
    ASSERT_TRUE(exec.Execute(waves, waveCtx, &trace));
    EXPECT_FALSE(trace.StepLimitReached);
    EXPECT_EQ(world.Globals["WaveNumber"], "2");
    EXPECT_FLOAT_EQ(std::stof(world.Globals["RaiderHP"]), 110.0f);
    EXPECT_GT(std::stof(world.Globals["WaveAssault"]), 0.0f);

    // 12. Kill Cinder Spire -> Victory + outcome overlay.
    world.SoundsPlayed.clear();
    world.Globals["FortressHP"] = "0";
    ASSERT_TRUE(exec.Execute(combat, combatCtx, &trace));
    EXPECT_FALSE(trace.StepLimitReached);
    EXPECT_EQ(world.Globals["GameResult"], "1");
    EXPECT_TRUE(hasSound("Audio/victory.wav"));
    ASSERT_TRUE(exec.Execute(hud, hudCtx, &trace));
    EXPECT_TRUE(world.UiPanelVisible["outcome-panel"]);
    EXPECT_EQ(world.UiText["outcome-title"], "BLUE VICTORY!");

    // 13. Enemy AI Patrol/Guard/Caster + AtmosphereFX all execute cleanly.
    ASSERT_TRUE(exec.Execute(patrol, patrolCtx, &trace));
    EXPECT_FALSE(trace.StepLimitReached);
    ASSERT_TRUE(exec.Execute(guard, guardCtx, &trace));
    EXPECT_FALSE(trace.StepLimitReached);
    ASSERT_TRUE(exec.Execute(caster, casterCtx, &trace));
    EXPECT_FALSE(trace.StepLimitReached);
    SimContext atmosCtx{world, atmos};
    atmosCtx.Dt = 0.25f;
    ASSERT_TRUE(exec.Execute(atmos, atmosCtx, &trace));
    EXPECT_FALSE(trace.StepLimitReached);

    // 14. Reset restores clean starting state.
    cmdCtx.KeyPressed = "R";
    ASSERT_TRUE(exec.Execute(commander, cmdCtx, &trace));
    EXPECT_FALSE(trace.StepLimitReached);
    EXPECT_FLOAT_EQ(std::stof(world.Globals["FortressHP"]), 240.0f);
    EXPECT_FLOAT_EQ(std::stof(world.Globals["VanguardHP"]), 0.0f);
    EXPECT_EQ(world.Globals["TowerState"], "0");
    EXPECT_EQ(world.Globals["ForgeLevel"], "0");
    EXPECT_EQ(world.Globals["WaveNumber"], "1");
    EXPECT_EQ(world.Globals["GameResult"], "0");
    EXPECT_TRUE(world.Enabled["Build Pad"]);
    EXPECT_FALSE(world.Enabled["Guard Tower"]);
    EXPECT_FALSE(world.Enabled["Blue Vanguard"]);

    // 15. 1v1 PvP Lobby: Host Blue, Join Red (full Red HUD + economy + orders + Forge), return to Solo.
    cmdCtx.KeyPressed.clear();
    world.ClickedButtons = {"btn-mp-host"};
    ASSERT_TRUE(exec.Execute(hud, hudCtx, &trace));
    world.ClickedButtons.clear();
    ASSERT_TRUE(exec.Execute(commander, cmdCtx, &trace));
    EXPECT_EQ(world.Globals["PvpMode"], "true");
    EXPECT_EQ(world.Globals["LocalTeam"], "1");
    // In PvP mode, AI patrol & wave graphs stand down.
    const float raiderBeforeAi = world.Positions["Red Raider"].X;
    ASSERT_TRUE(exec.Execute(patrol, patrolCtx, &trace));
    EXPECT_FLOAT_EQ(world.Positions["Red Raider"].X, raiderBeforeAi);

    world.ClickedButtons = {"btn-mp-join"};
    ASSERT_TRUE(exec.Execute(hud, hudCtx, &trace));
    world.ClickedButtons.clear();
    ASSERT_TRUE(exec.Execute(commander, cmdCtx, &trace));
    EXPECT_EQ(world.Globals["LocalTeam"], "2");
    ASSERT_TRUE(exec.Execute(hud, hudCtx, &trace));
    EXPECT_EQ(world.UiText["btn-select-knight"], "1 EMBRIP");
    EXPECT_EQ(world.UiText["selected-name-label"], "SELECTED: EMBERIMP (ROGUE)");
    // Red right-click sets RaiderTarget; next tick moves Red Raider toward it.
    redCmdCtx.Ptr = {{1.5f, 0.35f, -0.1f}, true, false, true, false, false, false};
    redCmdCtx.Dt = 0.5f;
    ASSERT_TRUE(exec.Execute(redCommander, redCmdCtx, &trace));
    EXPECT_FALSE(trace.StepLimitReached);
    redCmdCtx.Ptr = {};
    ASSERT_TRUE(exec.Execute(redCommander, redCmdCtx, &trace));
    EXPECT_LT(world.Positions["Red Raider"].X, raiderBeforeAi);
    world.Globals["RaiderHP"] = "0";
    world.Globals["RedGold"] = "250";
    world.ClickedButtons = {"btn-reinforce"};
    ASSERT_TRUE(exec.Execute(hud, hudCtx, &trace));
    world.ClickedButtons.clear();
    for (int i = 0; i < 8; ++i)
        ASSERT_TRUE(exec.Execute(redCommander, redCmdCtx, &trace));
    EXPECT_FLOAT_EQ(std::stof(world.Globals["RaiderHP"]), 110.0f);
    world.ClickedButtons = {"btn-upgrade-forge"};
    ASSERT_TRUE(exec.Execute(hud, hudCtx, &trace));
    world.ClickedButtons.clear();
    ASSERT_TRUE(exec.Execute(redCommander, redCmdCtx, &trace));
    EXPECT_EQ(world.Globals["RedForgeLevel"], "1");

    world.ClickedButtons = {"btn-mp-solo"};
    ASSERT_TRUE(exec.Execute(hud, hudCtx, &trace));
    world.ClickedButtons.clear();
    ASSERT_TRUE(exec.Execute(commander, cmdCtx, &trace));
    EXPECT_EQ(world.Globals["PvpMode"], "false");
    EXPECT_EQ(world.Globals["LocalTeam"], "0");
}
