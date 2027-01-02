#include <gtest/gtest.h>

#include "AnimaJsAssetCache.h"
#include "AnimaJsCatalog.h"
#include "AnimaJsComponent.h"
#include "AnimaJsExtractionSystem.h"
#include "AnimaJsMeshBuilder.h"
#include "AnimaJsMotion.h"
#include "AnimaJsSceneSchema.h"
#include "AnimaJsThumbnailRaster.h"
#include "Assets/ModelAsset.h"
#include "Components/Rendering/LocalBounds.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Image/Decode.h"
#include "Image/Encode.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Types/FlatSet.h"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::AnimaJs;

TEST(AnimaJsCatalogTest, TaxonomyCountsAndUniquenessMatchUpstream)
{
    const auto packs = GetPacks();
    const auto species = GetSpeciesCatalog();

    EXPECT_EQ(packs.size(), 55u);
    EXPECT_EQ(species.size(), 329u);

    FlatSet<std::string_view> seenKeys;
    int birdCount = 0;
    int insectCount = 0;
    int mammalCount = 0;
    int amphibianCount = 0;
    int reptileCount = 0;
    int fishCount = 0;
    int molluscCount = 0;
    int annelidCount = 0;
    int cnidarianCount = 0;
    int crustaceanCount = 0;
    int echinodermCount = 0;
    int farmCount = 0;
    int regionalCount = 0;

    for (std::size_t i = 0; i < species.size(); ++i)
    {
        const SpeciesInfo& sp = species[i];
        EXPECT_EQ(sp.Index, static_cast<uint16_t>(i));
        EXPECT_TRUE(seenKeys.Insert(sp.Key)) << "Duplicate species key: " << sp.Key;
        EXPECT_NE(sp.Name[0], '\0');
        EXPECT_NE(sp.Latin[0], '\0');
        if (sp.IsFarmAnimal) ++farmCount;
        if (sp.IsRegional) ++regionalCount;

        switch (sp.Kind)
        {
            case AnimalKind::Bird:
                ++birdCount;
                EXPECT_GT(sp.LengthMeters, 0.0f);
                EXPECT_GT(sp.SpanMeters, 0.0f);
                EXPECT_GT(sp.WingbeatHz, 0.0f);
                break;
            case AnimalKind::Insect: ++insectCount; break;
            case AnimalKind::Mammal: ++mammalCount; break;
            case AnimalKind::Amphibian: ++amphibianCount; break;
            case AnimalKind::Reptile: ++reptileCount; break;
            case AnimalKind::Fish: ++fishCount; break;
            case AnimalKind::Mollusc: ++molluscCount; break;
            case AnimalKind::Annelid: ++annelidCount; break;
            case AnimalKind::Cnidarian: ++cnidarianCount; break;
            case AnimalKind::Crustacean: ++crustaceanCount; break;
            case AnimalKind::Echinoderm: ++echinodermCount; break;
            default: FAIL() << "Unexpected AnimalKind for " << sp.Key;
        }
    }

    EXPECT_EQ(birdCount, 82);
    EXPECT_EQ(insectCount, 88);
    EXPECT_EQ(mammalCount, 133);
    EXPECT_EQ(amphibianCount, 5);
    EXPECT_EQ(reptileCount, 6);
    EXPECT_EQ(fishCount, 9);
    EXPECT_EQ(molluscCount, 2);
    EXPECT_EQ(annelidCount, 1);
    EXPECT_EQ(cnidarianCount, 1);
    EXPECT_EQ(crustaceanCount, 1);
    EXPECT_EQ(echinodermCount, 1);
    EXPECT_EQ(farmCount, 98);
    EXPECT_EQ(regionalCount, 276);
}

TEST(AnimaJsCatalogTest, FindByKeyAndArchetypeProportionsValid)
{
    const SpeciesInfo* robin = FindSpeciesByKey("robin");
    ASSERT_NE(robin, nullptr);
    EXPECT_EQ(robin->Kind, AnimalKind::Bird);
    EXPECT_NEAR(robin->WingbeatHz, 14.7f, 0.01f);

    EXPECT_EQ(FindSpeciesByKey("nonexistent-creature-xyz"), nullptr);
    EXPECT_EQ(FindSpeciesIndexByKey("nonexistent-creature-xyz"), -1);

    for (const SpeciesInfo& sp : GetSpeciesCatalog())
    {
        const ArchetypeProportions p = GetArchetypeProportions(sp);
        EXPECT_GT(p.BodyLength, 0.0f) << sp.Key;
        EXPECT_GT(p.BodyWidth, 0.0f) << sp.Key;
        EXPECT_GT(p.BodyHeight, 0.0f) << sp.Key;
        EXPECT_TRUE(std::isfinite(p.WingSpan)) << sp.Key;
        EXPECT_TRUE(std::isfinite(p.DefaultBeatHz)) << sp.Key;
        EXPECT_TRUE(std::isfinite(p.DefaultStrideHz)) << sp.Key;
        EXPECT_LE(p.LegCount, kMaxAnimalLegs) << sp.Key;
    }
}

TEST(AnimaJsEcologyTest, BiomeFilteringRespectsWaterDayNightAndLight)
{
    const int32_t mallardIdx = FindSpeciesIndexByKey("mallard");
    const int32_t dragonflyIdx = FindSpeciesIndexByKey("dragonfly");
    const int32_t glowWormIdx = FindSpeciesIndexByKey("glow-worm");
    ASSERT_GE(mallardIdx, 0);
    ASSERT_GE(dragonflyIdx, 0);
    ASSERT_GE(glowWormIdx, 0);

    BiomeQuery pondDay{};
    pondDay.Biome = AnimalBiome::Pond;
    pondDay.Weather = AnimalWeather::Sun;
    pondDay.Month = 7u;
    pondDay.Hour = 13.0f;
    EXPECT_TRUE(EvaluateSpeciesActivity(static_cast<uint16_t>(mallardIdx), pondDay).Active);
    EXPECT_TRUE(EvaluateSpeciesActivity(static_cast<uint16_t>(dragonflyIdx), pondDay).Active);

    BiomeQuery pondNoWater = pondDay;
    pondNoWater.AutoNearWater = false;
    pondNoWater.NearWater = false;
    EXPECT_FALSE(EvaluateSpeciesActivity(static_cast<uint16_t>(mallardIdx), pondNoWater).Active);

    BiomeQuery hedgeNight{};
    hedgeNight.Biome = AnimalBiome::Hedgerow;
    hedgeNight.Weather = AnimalWeather::Sun;
    hedgeNight.Month = 6u;
    hedgeNight.Hour = 23.0f;
    hedgeNight.ArtificialLight = false;
    EXPECT_TRUE(EvaluateSpeciesActivity(static_cast<uint16_t>(glowWormIdx), hedgeNight).Active);

    hedgeNight.ArtificialLight = true;
    EXPECT_FALSE(EvaluateSpeciesActivity(static_cast<uint16_t>(glowWormIdx), hedgeNight).Active);

    const auto meadowList = SelectSpeciesForBiome({AnimalBiome::Meadow, AnimalWeather::Sun, 7u, 14.0f});
    EXPECT_FALSE(meadowList.empty());
}

TEST(AnimaJsMotionTest, PhaseAnimationEvaluatesDistinctGaitsAndWings)
{
    auto eval = [](const char* key, float phase, AnimalActivity act = AnimalActivity::Auto) {
        AnimalSettings s{};
        const int32_t idx = FindSpeciesIndexByKey(key);
        EXPECT_GE(idx, 0) << key;
        s.SpeciesIndex = static_cast<uint16_t>(std::max(0, idx));
        s.Activity = act;
        s.Phase = phase;
        s.Seed = 7u;
        return EvaluateAnimaPose(s);
    };

    const auto bird0 = eval("robin", 0.0f, AnimalActivity::Flight);
    const auto bird1 = eval("robin", 0.04f, AnimalActivity::Flight);
    EXPECT_NE(bird0.WingElevation, bird1.WingElevation);

    const auto horse0 = eval("horse", 0.0f);
    const auto horse1 = eval("horse", 0.35f);
    EXPECT_EQ(horse0.ActiveLegs, 4u);
    EXPECT_NE(horse0.LegSwings[0], horse1.LegSwings[0]);

    const auto beetle0 = eval("ground-beetle", 0.0f);
    const auto beetle1 = eval("ground-beetle", 0.14f);
    EXPECT_EQ(beetle0.ActiveLegs, 6u);
    EXPECT_NE(beetle0.LegSwings[0], beetle1.LegSwings[0]);

    const auto snake0 = eval("grass-snake", 0.0f);
    const auto snake1 = eval("grass-snake", 0.25f);
    EXPECT_NE(snake0.SpineBend, snake1.SpineBend);

    const auto frog0 = eval("common-frog", 0.10f);
    const auto frog1 = eval("common-frog", 0.55f);
    EXPECT_TRUE(std::isfinite(frog0.BodyHeave));
    EXPECT_NE(frog0.BodyHeave, frog1.BodyHeave);

    const auto fish0 = eval("roach", 0.0f);
    const auto fish1 = eval("roach", 0.11f);
    EXPECT_NE(fish0.TailYaw, fish1.TailYaw);
}

TEST(AnimaJsMeshBuilderTest, BuildsValidAnimatedMeshesAcrossKindsAndDetailLevels)
{
    const std::filesystem::path emptyCache =
        std::filesystem::temp_directory_path() / "lucia-anima-procedural-only-cache";
    std::error_code ec;
    std::filesystem::remove_all(emptyCache, ec);
    AnimaJsAssetCache::Get().SetCacheDirectoryOverride(emptyCache);
    struct CacheRestoreGuard
    {
        std::filesystem::path Dir;
        ~CacheRestoreGuard()
        {
            AnimaJsAssetCache::Get().SetCacheDirectoryOverride({});
            std::error_code rmEc;
            std::filesystem::remove_all(Dir, rmEc);
        }
    } guard{emptyCache};

    const char* samples[] = {
        "robin", "mallard", "dragonfly", "ground-beetle",
        "horse", "red-fox", "common-frog", "grass-snake",
        "roach", "roman-snail", "earthworm",
        "brown-trout", "common-stingray", "moon-jellyfish",
        "shore-crab", "common-starfish", "harbour-seal"
    };

    for (const char* key : samples)
    {
        const int32_t idx = FindSpeciesIndexByKey(key);
        ASSERT_GE(idx, 0) << key;

        Components::AnimaCreature comp{};
        comp.SpeciesIndex = static_cast<uint16_t>(idx);
        comp.DetailLevel = static_cast<uint8_t>(AnimalDetailLevel::Medium);
        comp.Phase = 0.0f;

        const AnimaCreatureCpuMesh built = BuildAnimaCreature(comp, /*allowNetworkDownload=*/false);
        EXPECT_FALSE(built.UsedUpstreamGlb) << key;
        ASSERT_NE(built.CpuMesh, nullptr) << key;
        EXPECT_FALSE(built.CpuMesh->Vertices.empty()) << key;
        EXPECT_FALSE(built.CpuMesh->Indices.empty()) << key;
        EXPECT_EQ(built.CpuMesh->Indices.size() % 3u, 0u) << key;

        for (const Vertex& v : built.CpuMesh->Vertices)
        {
            EXPECT_TRUE(std::isfinite(v.Position[0]));
            EXPECT_TRUE(std::isfinite(v.Position[1]));
            EXPECT_TRUE(std::isfinite(v.Position[2]));
            const float nLen = std::sqrt(v.Normal[0] * v.Normal[0] + v.Normal[1] * v.Normal[1] + v.Normal[2] * v.Normal[2]);
            EXPECT_NEAR(nLen, 1.0f, 1e-2f) << key;
        }
        for (uint32_t index : built.CpuMesh->Indices)
            EXPECT_LT(index, static_cast<uint32_t>(built.CpuMesh->Vertices.size())) << key;

        EXPECT_GT(built.LocalBounds.halfExtents.x, 0.0f) << key;
        EXPECT_GT(built.LocalBounds.halfExtents.y, 0.0f) << key;
        EXPECT_GT(built.LocalBounds.halfExtents.z, 0.0f) << key;
    }

    // Detail level changes vertex count cleanly on the procedural fallback builder.
    Components::AnimaCreature low{};
    low.SpeciesIndex = static_cast<uint16_t>(FindSpeciesIndexByKey("robin"));
    low.DetailLevel = static_cast<uint8_t>(AnimalDetailLevel::Low);
    Components::AnimaCreature high = low;
    high.DetailLevel = static_cast<uint8_t>(AnimalDetailLevel::High);
    EXPECT_LT(BuildAnimaCreature(low, /*allowNetworkDownload=*/false).CpuMesh->Vertices.size(),
              BuildAnimaCreature(high, /*allowNetworkDownload=*/false).CpuMesh->Vertices.size());

    // Hash changes deterministically when parameters change.
    const uint64_t h0 = HashAnimaCreature(low);
    low.Phase = 0.25f;
    const uint64_t h1 = HashAnimaCreature(low);
    EXPECT_NE(h0, h1);
}

TEST(AnimaJsSceneSchemaTest, RoundTripSerializationAndSpeciesKeyLookup)
{
    RegisterAnimaJsSceneSchemas();
    const auto* schema = Scene::SceneSchemaRegistry::Find("AnimaCreature");
    ASSERT_NE(schema, nullptr);

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();

    Scene::SceneReadContext readCtx{};
    std::string err;
    ASSERT_TRUE(schema->ApplyProperty(world, entity, readCtx, "speciesKey", "\"red-fox\"", &err)) << err;
    ASSERT_TRUE(schema->ApplyProperty(world, entity, readCtx, "scale", "1.75", &err)) << err;
    ASSERT_TRUE(schema->ApplyProperty(world, entity, readCtx, "playing", "false", &err)) << err;
    EXPECT_FALSE(schema->ApplyProperty(world, entity, readCtx, "speciesKey", "\"does-not-exist\"", &err));

    const auto* comp = world.GetComponent<Components::AnimaCreature>(entity);
    ASSERT_NE(comp, nullptr);
    EXPECT_EQ(comp->SpeciesIndex, static_cast<uint16_t>(FindSpeciesIndexByKey("red-fox")));
    EXPECT_NEAR(comp->Scale, 1.75f, 1e-4f);
    EXPECT_FALSE(comp->Playing);

    std::vector<std::string> lines;
    const Scene::SceneWriteContext writeCtx = Scene::SceneWriteContext::WithoutWorld();
    schema->Serialize(world, entity, writeCtx, lines);
    EXPECT_FALSE(lines.empty());
    bool foundKeyLine = false;
    for (const std::string& line : lines)
    {
        if (line.find("AnimaCreature.speciesKey = \"red-fox\"") != std::string::npos)
            foundKeyLine = true;
    }
    EXPECT_TRUE(foundKeyLine);
}

TEST(AnimaJsExtractionSystemTest, AdvancesPhaseAndCachesMeshHeadlessly)
{
    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();

    Components::AnimaCreature comp{};
    comp.SpeciesIndex = static_cast<uint16_t>(FindSpeciesIndexByKey("dragonfly"));
    comp.Playing = true;
    comp.Phase = 0.0f;
    comp.AnimationSpeed = 1.0f;
    world.AddComponentImmediate(entity, comp);

    AnimaJsExtractionSystem system(nullptr);
    system.Update(world, 0.05f);
    world.ProcessCommands();

    const auto* after1 = world.GetComponent<Components::AnimaCreature>(entity);
    ASSERT_NE(after1, nullptr);
    EXPECT_NEAR(after1->Phase, 0.05f, 1e-5f);
    EXPECT_TRUE(world.HasComponent<Components::LocalBounds>(entity));

    const uint64_t rev1 = Engine::Renderer::ProceduralMeshInstanceService::Get().GetGeometryRevision(
        kAnimaJsProviderId, world.GetWorldId(), entity);
    EXPECT_NE(rev1, 0u);

    system.Update(world, 0.05f);
    const auto* after2 = world.GetComponent<Components::AnimaCreature>(entity);
    ASSERT_NE(after2, nullptr);
    EXPECT_NEAR(after2->Phase, 0.10f, 1e-5f);

    const uint64_t rev2 = Engine::Renderer::ProceduralMeshInstanceService::Get().GetGeometryRevision(
        kAnimaJsProviderId, world.GetWorldId(), entity);
    EXPECT_NE(rev1, rev2);

    Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseProvider(kAnimaJsProviderId, nullptr);
}

namespace
{

void AppendU32LE(std::vector<uint8_t>& buf, uint32_t v)
{
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8u) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 16u) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 24u) & 0xFFu));
}

void AppendU16LE(std::vector<uint8_t>& buf, uint16_t v)
{
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8u) & 0xFFu));
}

void AppendF32LE(std::vector<uint8_t>& buf, float f)
{
    uint32_t bits = 0u;
    std::memcpy(&bits, &f, sizeof(bits));
    AppendU32LE(buf, bits);
}

std::vector<uint8_t> AssembleGlb(const nlohmann::json& j, const std::vector<uint8_t>& bin)
{
    std::string jsonStr = j.dump();
    while (jsonStr.size() % 4u != 0u)
        jsonStr.push_back(' ');

    std::vector<uint8_t> binPadded = bin;
    while (binPadded.size() % 4u != 0u)
        binPadded.push_back(0u);

    const uint32_t totalLen = static_cast<uint32_t>(12u + 8u + jsonStr.size() + 8u + binPadded.size());
    std::vector<uint8_t> out;
    out.reserve(totalLen);
    AppendU32LE(out, 0x46546C67u);
    AppendU32LE(out, 2u);
    AppendU32LE(out, totalLen);

    AppendU32LE(out, static_cast<uint32_t>(jsonStr.size()));
    AppendU32LE(out, 0x4E4F534Au);
    out.insert(out.end(), jsonStr.begin(), jsonStr.end());

    AppendU32LE(out, static_cast<uint32_t>(binPadded.size()));
    AppendU32LE(out, 0x004E4942u);
    out.insert(out.end(), binPadded.begin(), binPadded.end());
    return out;
}

std::vector<uint8_t> BuildSyntheticVertexColorPackGlb(const char* speciesKey)
{
    std::vector<uint8_t> bin;
    const size_t posOff = bin.size();
    const float pos[9] = {-0.5f, 0.2f, 0.0f, 0.5f, 0.2f, 0.0f, 0.0f, 1.0f, 0.0f};
    for (float v : pos) AppendF32LE(bin, v);
    const size_t posLen = bin.size() - posOff;

    const size_t nrmOff = bin.size();
    const float nrm[9] = {0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f};
    for (float v : nrm) AppendF32LE(bin, v);
    const size_t nrmLen = bin.size() - nrmOff;

    // Linear normalized u16 RGB vertex colors (bright orange-red)
    const size_t colOff = bin.size();
    const uint16_t col[9] = {58000u, 14000u, 4000u, 58000u, 14000u, 4000u, 58000u, 14000u, 4000u};
    for (uint16_t v : col) AppendU16LE(bin, v);
    const size_t colLen = bin.size() - colOff;
    while (bin.size() % 4u != 0u) bin.push_back(0u);

    const size_t idxOff = bin.size();
    const uint16_t idx[3] = {0u, 1u, 2u};
    for (uint16_t v : idx) AppendU16LE(bin, v);
    const size_t idxLen = bin.size() - idxOff;

    nlohmann::json j = {
        {"asset", {{"version", "2.0"}}},
        {"bufferViews", {
            {{"buffer", 0}, {"byteOffset", posOff}, {"byteLength", posLen}},
            {{"buffer", 0}, {"byteOffset", nrmOff}, {"byteLength", nrmLen}},
            {{"buffer", 0}, {"byteOffset", colOff}, {"byteLength", colLen}},
            {{"buffer", 0}, {"byteOffset", idxOff}, {"byteLength", idxLen}},
        }},
        {"accessors", {
            {{"bufferView", 0}, {"componentType", 5126}, {"count", 3}, {"type", "VEC3"}},
            {{"bufferView", 1}, {"componentType", 5126}, {"count", 3}, {"type", "VEC3"}},
            {{"bufferView", 2}, {"componentType", 5123}, {"count", 3}, {"type", "VEC3"}, {"normalized", true}},
            {{"bufferView", 3}, {"componentType", 5123}, {"count", 3}, {"type", "SCALAR"}},
        }},
        {"meshes", {
            {{"primitives", {{
                {"attributes", {{"POSITION", 0}, {"NORMAL", 1}, {"COLOR_0", 2}}},
                {"indices", 3}
            }}}}
        }},
        {"nodes", {
            {{"mesh", 0}, {"extras", {{"part", "body"}}}}
        }},
        {"scenes", {
            // LOD 1 should be skipped in favor of LOD 0 for the same speciesKey
            {{"extras", {{"key", speciesKey}, {"lod", 1}, {"foot", 0.2f}}}, {"nodes", {0}}},
            {{"extras", {{"key", speciesKey}, {"lod", 0}, {"foot", 0.2f}}}, {"nodes", {0}}},
        }},
        {"buffers", {{{"byteLength", bin.size()}}}}
    };
    return AssembleGlb(j, bin);
}

std::vector<uint8_t> BuildSyntheticTexturedSculptGlb()
{
    std::vector<uint8_t> imgRgba(4u * 4u * 4u, 255u);
    for (size_t i = 0u; i < 16u; ++i)
    {
        // Vivid teal texture (sRGB)
        imgRgba[i * 4u + 0u] = 20u;
        imgRgba[i * 4u + 1u] = 210u;
        imgRgba[i * 4u + 2u] = 195u;
        imgRgba[i * 4u + 3u] = 255u;
    }
    const std::vector<uint8_t> pngBytes = Image::EncodePng(imgRgba, 4u, 4u);

    std::vector<uint8_t> bin;
    const size_t posOff = bin.size();
    const float pos[9] = {-0.5f, 0.0f, 0.0f, 0.5f, 0.0f, 0.0f, 0.0f, 0.8f, 0.0f};
    for (float v : pos) AppendF32LE(bin, v);
    const size_t posLen = bin.size() - posOff;

    const size_t uvOff = bin.size();
    const float uvs[6] = {0.0f, 0.0f, 1.0f, 0.0f, 0.5f, 1.0f};
    for (float v : uvs) AppendF32LE(bin, v);
    const size_t uvLen = bin.size() - uvOff;

    const size_t idxOff = bin.size();
    const uint16_t idx[3] = {0u, 1u, 2u};
    for (uint16_t v : idx) AppendU16LE(bin, v);
    const size_t idxLen = bin.size() - idxOff;
    while (bin.size() % 4u != 0u) bin.push_back(0u);

    const size_t imgOff = bin.size();
    bin.insert(bin.end(), pngBytes.begin(), pngBytes.end());
    const size_t imgLen = pngBytes.size();

    nlohmann::json j = {
        {"asset", {{"version", "2.0"}}},
        {"bufferViews", {
            {{"buffer", 0}, {"byteOffset", posOff}, {"byteLength", posLen}},
            {{"buffer", 0}, {"byteOffset", uvOff}, {"byteLength", uvLen}},
            {{"buffer", 0}, {"byteOffset", idxOff}, {"byteLength", idxLen}},
            {{"buffer", 0}, {"byteOffset", imgOff}, {"byteLength", imgLen}},
        }},
        {"accessors", {
            {{"bufferView", 0}, {"componentType", 5126}, {"count", 3}, {"type", "VEC3"}},
            {{"bufferView", 1}, {"componentType", 5126}, {"count", 3}, {"type", "VEC2"}},
            {{"bufferView", 2}, {"componentType", 5123}, {"count", 3}, {"type", "SCALAR"}},
        }},
        {"images", {{{"bufferView", 3}, {"mimeType", "image/png"}}}},
        {"textures", {{{"source", 0}}}},
        {"materials", {{
            {"pbrMetallicRoughness", {
                {"baseColorTexture", {{"index", 0}}},
                {"roughnessFactor", 0.55f},
                {"metallicFactor", 0.0f}
            }}
        }}},
        {"meshes", {{
            {"primitives", {{
                {"attributes", {{"POSITION", 0}, {"TEXCOORD_0", 1}}},
                {"indices", 2},
                {"material", 0}
            }}}
        }}},
        {"nodes", {{{"mesh", 0}}}},
        {"scenes", {{{"nodes", {0}}}}},
        {"buffers", {{{"byteLength", bin.size()}}}}
    };
    return AssembleGlb(j, bin);
}

void WriteBinaryFile(const std::filesystem::path& path, const std::vector<uint8_t>& bytes)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(static_cast<bool>(out));
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

} // namespace

TEST(AnimaJsAssetCacheTest, PackAndSculptUrlsMatchLuciaFork)
{
    EXPECT_EQ(GetPackUrl(AnimalPack::Core),
              "https://raw.githubusercontent.com/lucia-engine/animaJS/main/assets/insects.glb");
    EXPECT_EQ(GetPackUrl(AnimalPack::Meadow),
              "https://raw.githubusercontent.com/lucia-engine/animaJS/main/assets/insects-meadow.glb");
    EXPECT_EQ(GetPackUrl(AnimalPack::WoodlandEdge),
              "https://raw.githubusercontent.com/lucia-engine/animaJS/main/assets/animals-woodlandEdge.glb");
    EXPECT_EQ(GetPackUrl(AnimalPack::FarmWater),
              "https://raw.githubusercontent.com/lucia-engine/animaJS/main/assets/animals-farmWater.glb");
    EXPECT_EQ(GetPackUrl(AnimalPack::Coast),
              "https://raw.githubusercontent.com/lucia-engine/animaJS/main/assets/animals-coast.glb");

    const char* sculpts[12] = {
        "brown-bear", "brown-hare", "cow", "domestic-cat", "european-bison", "foal",
        "horse", "kitten", "norwegian-forest-cat", "persian-cat", "roe-fawn", "siamese-cat"
    };
    for (const char* key : sculpts)
    {
        EXPECT_TRUE(HasSculptedVariant(key)) << key;
        EXPECT_EQ(GetSculptUrl(key),
                  std::string("https://raw.githubusercontent.com/lucia-engine/animaJS/main/extras/sculpts/") +
                      key + ".glb");
    }
    EXPECT_FALSE(HasSculptedVariant("robin"));
    EXPECT_FALSE(HasSculptedVariant("dragonfly"));
}

TEST(AnimaJsAssetCacheTest, GlbParserLoadsVertexColorsAndEmbeddedTexture)
{
    const auto packBytes = BuildSyntheticVertexColorPackGlb("robin");
    std::unordered_map<std::string, std::shared_ptr<AnimaGlbSpeciesAsset>> parsed;
    std::string err;
    ASSERT_TRUE(ParseAnimaGlbPack(packBytes, parsed, &err)) << err;
    ASSERT_EQ(parsed.count("robin"), 1u);
    ASSERT_TRUE(parsed["robin"]->Parts[0].HasVertexColors);
    EXPECT_NEAR(parsed["robin"]->Parts[0].Colors[0], 58000.0f / 65535.0f, 1e-3f);

    const auto sculptBytes = BuildSyntheticTexturedSculptGlb();
    std::shared_ptr<AnimaGlbSpeciesAsset> sculpt;
    ASSERT_TRUE(ParseAnimaGlbSculpt(sculptBytes, "domestic-cat", sculpt, &err)) << err;
    ASSERT_NE(sculpt, nullptr);
    EXPECT_TRUE(sculpt->IsSculpted);
    ASSERT_NE(sculpt->AlbedoTexture, nullptr);
    EXPECT_EQ(sculpt->AlbedoTexture->Width, 4u);
    EXPECT_EQ(sculpt->AlbedoTexture->Height, 4u);

    const std::filesystem::path tmpCache =
        std::filesystem::temp_directory_path() / "lucia-anima-unit-cache";
    std::error_code ec;
    std::filesystem::remove_all(tmpCache, ec);

    AnimaJsAssetCache::Get().SetCacheDirectoryOverride(tmpCache);
    const int32_t robinIdx = FindSpeciesIndexByKey("robin");
    const int32_t catIdx = FindSpeciesIndexByKey("domestic-cat");
    ASSERT_GE(robinIdx, 0);
    ASSERT_GE(catIdx, 0);

    WriteBinaryFile(tmpCache / GetPackRelativePath(GetSpeciesByIndex(static_cast<uint16_t>(robinIdx)).Pack), packBytes);
    WriteBinaryFile(tmpCache / GetSculptRelativePath("domestic-cat"), sculptBytes);

    Components::AnimaCreature robinComp{};
    robinComp.SpeciesIndex = static_cast<uint16_t>(robinIdx);
    const AnimaCreatureCpuMesh robinMesh = BuildAnimaCreature(robinComp, /*allowNetworkDownload=*/false);
    ASSERT_TRUE(robinMesh.UsedUpstreamGlb);
    EXPECT_FALSE(robinMesh.IsSculpted);
    ASSERT_NE(robinMesh.CpuMesh, nullptr);
    ASSERT_EQ(robinMesh.CpuMesh->Color0.size(), robinMesh.CpuMesh->Vertices.size() * 4u);
    EXPECT_NEAR(robinMesh.CpuMesh->Color0[0], 58000.0f / 65535.0f, 1e-3f);

    Components::AnimaCreature catComp{};
    catComp.SpeciesIndex = static_cast<uint16_t>(catIdx);
    catComp.PreferSculpted = true;
    const AnimaCreatureCpuMesh catMesh = BuildAnimaCreature(catComp, /*allowNetworkDownload=*/false);
    ASSERT_TRUE(catMesh.UsedUpstreamGlb);
    EXPECT_TRUE(catMesh.IsSculpted);
    ASSERT_NE(catMesh.AlbedoTexture, nullptr);

    AnimaJsAssetCache::Get().SetCacheDirectoryOverride({});
    std::filesystem::remove_all(tmpCache, ec);
}

TEST(AnimaJsAssetCacheTest, RenderAnimaSpeciesThumbnailUsesVertexColorsAndTexture)
{
    const std::filesystem::path tmpCache =
        std::filesystem::temp_directory_path() / "lucia-anima-thumb-unit-cache";
    std::error_code ec;
    std::filesystem::remove_all(tmpCache, ec);

    AnimaJsAssetCache::Get().SetCacheDirectoryOverride(tmpCache);
    const int32_t robinIdx = FindSpeciesIndexByKey("robin");
    const int32_t catIdx = FindSpeciesIndexByKey("domestic-cat");
    ASSERT_GE(robinIdx, 0);
    ASSERT_GE(catIdx, 0);

    WriteBinaryFile(tmpCache / GetPackRelativePath(GetSpeciesByIndex(static_cast<uint16_t>(robinIdx)).Pack),
                    BuildSyntheticVertexColorPackGlb("robin"));
    WriteBinaryFile(tmpCache / GetSculptRelativePath("domestic-cat"),
                    BuildSyntheticTexturedSculptGlb());

    const auto robinPng = tmpCache / "robin.png";
    const auto catPng = tmpCache / "domestic-cat.png";
    bool usedGlb = false, isSculpt = false;
    ASSERT_TRUE(RenderAnimaSpeciesThumbnailPng(static_cast<uint16_t>(robinIdx), robinPng, true, false, &usedGlb, &isSculpt));
    EXPECT_TRUE(usedGlb);
    EXPECT_FALSE(isSculpt);
    ASSERT_TRUE(RenderAnimaSpeciesThumbnailPng(static_cast<uint16_t>(catIdx), catPng, true, false, &usedGlb, &isSculpt));
    EXPECT_TRUE(usedGlb);
    EXPECT_TRUE(isSculpt);

    auto readPng = [](const std::filesystem::path& p) -> Image::Image8 {
        std::ifstream f(p, std::ios::binary | std::ios::ate);
        const auto sz = f.tellg();
        f.seekg(0, std::ios::beg);
        std::vector<uint8_t> buf(static_cast<size_t>(sz));
        f.read(reinterpret_cast<char*>(buf.data()), sz);
        return Image::Decode8(buf, p.string(), Image::DecodeChannels::Rgba);
    };

    const Image::Image8 robinImg = readPng(robinPng);
    ASSERT_TRUE(robinImg.Valid);
    EXPECT_EQ(robinImg.Width, 144u);
    EXPECT_EQ(robinImg.Height, 96u);
    const size_t centerOff = (static_cast<size_t>(48u) * 144u + 72u) * 4u;
    EXPECT_GT(robinImg.Pixels[centerOff + 0u], robinImg.Pixels[centerOff + 2u] + 30u);

    const Image::Image8 catImg = readPng(catPng);
    ASSERT_TRUE(catImg.Valid);
    EXPECT_EQ(catImg.Width, 144u);
    EXPECT_EQ(catImg.Height, 96u);
    EXPECT_GT(catImg.Pixels[centerOff + 1u], catImg.Pixels[centerOff + 0u] + 30u);

    AnimaJsAssetCache::Get().SetCacheDirectoryOverride({});
    std::filesystem::remove_all(tmpCache, ec);
}

TEST(AnimaJsSceneSchemaTest, PreferSculptedSceneSchemaRoundTrip)
{
    RegisterAnimaJsSceneSchemas();
    const auto* schema = Scene::SceneSchemaRegistry::Find("AnimaCreature");
    ASSERT_NE(schema, nullptr);

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();

    Scene::SceneReadContext readCtx{};
    std::string err;
    ASSERT_TRUE(schema->ApplyProperty(world, entity, readCtx, "preferSculpted", "false", &err)) << err;
    const auto* comp = world.GetComponent<Components::AnimaCreature>(entity);
    ASSERT_NE(comp, nullptr);
    EXPECT_FALSE(comp->PreferSculpted);

    std::vector<std::string> lines;
    schema->Serialize(world, entity, Scene::SceneWriteContext::WithoutWorld(), lines);
    bool foundLine = false;
    for (const std::string& line : lines)
    {
        if (line == "AnimaCreature.preferSculpted = false")
            foundLine = true;
    }
    EXPECT_TRUE(foundLine);
}

TEST(AnimaJsThumbnailTest, BundledThumbnailsPresentForAll329Species)
{
    const std::filesystem::path dir = std::filesystem::path(GE_ANIMA_SOURCE_DIR) / "Assets" / "Thumbnails";
    const auto catalog = GetSpeciesCatalog();
    ASSERT_EQ(catalog.size(), 329u);

    for (const SpeciesInfo& sp : catalog)
    {
        const std::filesystem::path p = dir / (SanitizeAnimaSpeciesKey(sp.Key) + ".png");
        ASSERT_TRUE(std::filesystem::is_regular_file(p)) << "Missing thumbnail: " << p.string();
        std::ifstream f(p, std::ios::binary | std::ios::ate);
        const auto sz = f.tellg();
        ASSERT_GT(sz, 100) << "Empty thumbnail: " << p.string();
        f.seekg(0, std::ios::beg);
        std::vector<uint8_t> buf(static_cast<size_t>(sz));
        ASSERT_TRUE(static_cast<bool>(f.read(reinterpret_cast<char*>(buf.data()), sz)));
        const Image::Image8 img = Image::Decode8(buf, p.string(), Image::DecodeChannels::Rgba);
        ASSERT_TRUE(img.Valid) << "Invalid PNG: " << p.string();
        EXPECT_EQ(img.Width, 144u) << sp.Key;
        EXPECT_EQ(img.Height, 96u) << sp.Key;
    }
}

TEST(AnimaJsThumbnailBaker, DISABLED_BakeAll329SpeciesThumbnailsFromFork)
{
    AnimaJsAssetCache::Get().SetCacheDirectoryOverride({});
    const std::filesystem::path outDir = std::filesystem::path(GE_ANIMA_SOURCE_DIR) / "Assets" / "Thumbnails";
    std::error_code ec;
    std::filesystem::create_directories(outDir, ec);

    const auto catalog = GetSpeciesCatalog();
    ASSERT_EQ(catalog.size(), 329u);

    int glbCount = 0;
    int sculptCount = 0;
    for (const SpeciesInfo& sp : catalog)
    {
        std::string err;
        const bool ok = AnimaJsAssetCache::Get().DownloadAndCacheSync(sp.Index, /*preferSculpted=*/true, &err);
        ASSERT_TRUE(ok) << "Failed downloading " << sp.Key << ": " << err;

        const std::filesystem::path dest = outDir / (SanitizeAnimaSpeciesKey(sp.Key) + ".png");
        bool usedGlb = false;
        bool isSculpt = false;
        ASSERT_TRUE(RenderAnimaSpeciesThumbnailPng(sp.Index, dest, /*preferSculpted=*/true,
                                                   /*allowNetworkDownload=*/false, &usedGlb, &isSculpt))
            << "Failed rendering " << sp.Key;
        ASSERT_TRUE(usedGlb) << "Species fell back to procedural: " << sp.Key;
        ++glbCount;
        if (HasSculptedVariant(sp.Key))
        {
            ASSERT_TRUE(isSculpt) << "Expected sculpted variant for " << sp.Key;
            ++sculptCount;
        }
    }
    EXPECT_EQ(glbCount, 329);
    EXPECT_EQ(sculptCount, 12);
}
