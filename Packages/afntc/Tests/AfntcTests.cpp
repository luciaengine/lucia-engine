#include "AfntcCodec.h"
#include "AfntcComponent.h"
#include "AfntcGpuPack.h"
#include "AfntcRuntimeSystem.h"
#include "AfntcSceneSchema.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Rendering/Materials/MaterialBuildService.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Rendering/Materials/Shader/ShaderCompileService.h"
#include "Rendering/Materials/Shader/ShaderComposer.h"
#include "Scene/SceneSchemaRegistry.h"
#include "StagedTestPaths.h"
#include "TestTempDir.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

namespace GameEngine::Afntc
{
namespace
{

TEST(AfntcCodecTests, Float16RoundTrip)
{
    const std::vector<float> values{0.0f, 1.0f, -1.0f, 0.5f, 3.140625f, -0.0009765625f, 65504.0f};
    for (float v : values)
    {
        const std::uint16_t h = Float32ToFloat16(v);
        const float out = Float16ToFloat32(h);
        EXPECT_NEAR(out, v, 1e-3f);
    }
    EXPECT_TRUE(std::isnan(Float16ToFloat32(Float32ToFloat16(std::numeric_limits<float>::quiet_NaN()))));
    EXPECT_TRUE(std::isinf(Float16ToFloat32(Float32ToFloat16(std::numeric_limits<float>::infinity()))));
}

TEST(AfntcCodecTests, BitpackRoundTrip)
{
    std::string err;
    for (std::uint32_t bits = 4; bits <= 8; ++bits)
    {
        const std::uint8_t mask = static_cast<std::uint8_t>((1U << bits) - 1U);
        std::vector<std::uint8_t> src(37);
        for (std::size_t i = 0; i < src.size(); ++i)
        {
            src[i] = static_cast<std::uint8_t>((i * 19U + bits * 7U) & mask);
        }
        std::vector<std::uint8_t> packed;
        ASSERT_TRUE(PackBitsU8(src, bits, packed, &err)) << err;
        EXPECT_EQ(packed.size(), (src.size() * bits + 7U) / 8U);

        std::vector<std::uint8_t> unpacked;
        ASSERT_TRUE(UnpackBitsU8(packed, src.size(), bits, unpacked, &err)) << err;
        EXPECT_EQ(unpacked, src);
    }
}

TEST(AfntcCodecTests, PlanarResidualCodersRoundTrip)
{
    constexpr std::uint32_t kH = 8;
    constexpr std::uint32_t kW = 10;
    constexpr std::uint32_t kC = 4;
    const std::vector<std::uint32_t> chBits{7, 6, 5, 4};

    std::vector<std::uint8_t> src(kH * kW * kC);
    for (std::uint32_t y = 0; y < kH; ++y)
    {
        for (std::uint32_t x = 0; x < kW; ++x)
        {
            for (std::uint32_t c = 0; c < kC; ++c)
            {
                const std::uint8_t mask = static_cast<std::uint8_t>((1U << chBits[c]) - 1U);
                src[(y * kW + x) * kC + c] =
                    static_cast<std::uint8_t>((x * 3U + y * 5U + c * 11U + ((x ^ y) & 3U)) & mask);
            }
        }
    }

    std::string err;
    std::vector<std::uint8_t> medEnc;
    std::vector<std::uint8_t> medDec;
    ASSERT_TRUE(EncodePlanarMedU8(src, kH, kW, kC, chBits, medEnc, &err)) << err;
    ASSERT_TRUE(DecodePlanarMedU8(medEnc, kH, kW, kC, chBits, medDec, &err)) << err;
    EXPECT_EQ(medDec, src);

    std::vector<std::uint8_t> avgSrc(src.size());
    for (std::size_t i = 0; i < src.size(); ++i)
    {
        avgSrc[i] = static_cast<std::uint8_t>(src[i] & 0x3fU);
    }
    std::vector<std::uint8_t> avgEnc;
    std::vector<std::uint8_t> avgDec;
    ASSERT_TRUE(EncodePlanarAvgU8(avgSrc, kH, kW, kC, 6, avgEnc, &err)) << err;
    ASSERT_TRUE(DecodePlanarAvgU8(avgEnc, kH, kW, kC, 6, avgDec, &err)) << err;
    EXPECT_EQ(avgDec, avgSrc);
}

TEST(AfntcCodecTests, SerializeParseAndEvaluateRoundTrip)
{
    EncodeInput input{};
    AfntcHeader& hdr = input.Header;
    hdr.MaterialId = "synthetic_test";
    hdr.GenId = "unit_test";
    hdr.BaseRes = 8;
    hdr.PyrRes = 4;
    hdr.PyrChannels = 4;
    hdr.AuxRes = 8;
    hdr.AuxChannels = 1;
    hdr.QuantBits = 7;
    hdr.AuxQuantBits = 6;
    hdr.PyrChannelBits = {7, 7, 7, 7};
    hdr.AuxChannelBits = {6};
    hdr.MipU8Full = true;
    hdr.Entropy = EntropyMode::PlanarMed;
    hdr.Storage = MipStorage::BaseOnly;
    hdr.PyrNumMips = 3;
    hdr.AuxNumMips = 4;
    hdr.TapCount = 4;
    hdr.AuxTapCount = 2;
    hdr.TapScheme = "gauss_legendre";
    auto [tOff, tWt] = ComputeTapOffsetsAndWeights(4, "gauss_legendre");
    auto [aOff, aWt] = ComputeTapOffsetsAndWeights(2, "uniform");
    hdr.TapOffsets = std::move(tOff);
    hdr.TapWeights = std::move(tWt);
    hdr.AuxOffsets = std::move(aOff);
    hdr.AuxWeights = std::move(aWt);
    hdr.SpanScale = 1.0f;
    hdr.AuxSpanScale = 0.9f;
    hdr.LodBiasShift = -0.1f;
    hdr.Cond = CondMode::Trig6;
    hdr.MlpHidden = 4;
    hdr.MlpLayers = 2;
    hdr.Act = Activation::Gelu;
    hdr.UseSkip = true;
    hdr.UseFilm = true;
    hdr.DirectSkip = true;
    hdr.WeightQuant = WeightDtype::Fp16;

    MipLevel pyr{};
    pyr.Width = 4;
    pyr.Height = 4;
    pyr.Channels = 4;
    pyr.Data.resize(4 * 4 * 4);
    for (std::size_t i = 0; i < pyr.Data.size(); ++i)
    {
        pyr.Data[i] = static_cast<std::uint8_t>((i * 5U + 17U) & 127U);
    }
    input.PyramidQuantLevels.push_back(std::move(pyr));

    MipLevel aux{};
    aux.Width = 8;
    aux.Height = 8;
    aux.Channels = 1;
    aux.Data.resize(8 * 8);
    for (std::size_t i = 0; i < aux.Data.size(); ++i)
    {
        aux.Data[i] = static_cast<std::uint8_t>((i * 3U + 5U) & 63U);
    }
    input.AuxQuantLevels.push_back(std::move(aux));

    auto addTensor = [&](const std::string& name, std::vector<std::uint32_t> shape, bool isFilmBias) {
        std::size_t numel = 1;
        for (std::uint32_t d : shape)
        {
            numel *= d;
        }
        std::vector<float> vals(numel, 0.0f);
        for (std::size_t i = 0; i < numel; ++i)
        {
            vals[i] = isFilmBias ? (i < 4 ? 1.0f : 0.0f)
                                 : (static_cast<float>(static_cast<int>(i % 7) - 3) * 0.05f);
        }
        input.Weights.InsertOrAssign(name, std::move(vals));
        input.WeightShapes.InsertOrAssign(name, std::move(shape));
        input.WeightOrder.push_back(name);
    };

    addTensor("hidden.0.weight", {4, 11}, false);
    addTensor("hidden.0.bias", {4}, false);
    addTensor("hidden.1.weight", {4, 4}, false);
    addTensor("hidden.1.bias", {4}, false);
    addTensor("out.weight", {8, 4}, false);
    addTensor("out.bias", {8}, false);
    addTensor("direct.weight", {8, 5}, false);
    addTensor("film.0.weight", {8, 6}, false);
    addTensor("film.0.bias", {8}, true);
    addTensor("film.1.weight", {8, 6}, false);
    addTensor("film.1.bias", {8}, true);

    std::vector<std::uint8_t> bytes;
    std::string err;
    ASSERT_TRUE(SerializeAfntc(input, bytes, nullptr, &err)) << err;
    ASSERT_GT(bytes.size(), 10U);

    AfntcAsset parsed{};
    ASSERT_TRUE(ParseAfntc(bytes, parsed, &err)) << err;
    EXPECT_EQ(parsed.PyramidLevels.size(), 3U);
    EXPECT_EQ(parsed.AuxLevels.size(), 4U);
    EXPECT_GT(parsed.WeightVec4Count, 0U);

    DecodedPbr pbr{};
    ASSERT_TRUE(EvaluateAfntc(parsed, 0.35f, 0.62f, 0.5f, 4.0f, 0.7f, pbr, &err)) << err;
    for (float ch : pbr.Albedo)
    {
        EXPECT_GE(ch, 0.0f);
        EXPECT_LE(ch, 1.0f);
    }
    EXPECT_GE(pbr.Roughness, 0.0f);
    EXPECT_LE(pbr.Roughness, 1.0f);
    EXPECT_GE(pbr.Metallic, 0.0f);
    EXPECT_LE(pbr.Metallic, 1.0f);
    EXPECT_GE(pbr.AoHeight, 0.0f);
    EXPECT_LE(pbr.AoHeight, 1.0f);
}

TEST(AfntcCodecTests, FootprintAndCostMatchChampionSpec)
{
    const Footprint fp = ComputeAnisotropicFootprint({4.0f / 1024.0f, 0.0f}, {0.0f, 1.0f / 1024.0f}, 1024.0f);
    EXPECT_NEAR(fp.MinorLod, 0.0f, 1e-4f);
    EXPECT_NEAR(fp.Aspect, 4.0f, 1e-4f);
    EXPECT_NEAR(fp.Theta, 0.0f, 1e-4f);

    EXPECT_EQ(EncodeFootprint(1.0f, 4.0f, 0.3f, CondMode::Raw3).size(), 3U);
    EXPECT_EQ(EncodeFootprint(1.0f, 4.0f, 0.3f, CondMode::Trig4).size(), 4U);
    EXPECT_EQ(EncodeFootprint(1.0f, 4.0f, 0.3f, CondMode::Jacobian4).size(), 4U);
    EXPECT_EQ(EncodeFootprint(1.0f, 4.0f, 0.3f, CondMode::Trig6).size(), 6U);

    AfntcHeader champ{};
    champ.LevelBlend = LevelBlendMode::Trilinear;
    champ.TapCount = 4;
    champ.AuxRes = 1024;
    champ.AuxChannels = 1;
    champ.AuxTapCount = 2;
    champ.Agg = AggMode::Mean;
    champ.PyrChannels = 4;
    champ.Cond = CondMode::Trig6;
    champ.MlpLayers = 3;
    champ.MlpHidden = 48;
    champ.UseFilm = true;
    champ.DirectSkip = true;
    const WgslCost cost = ComputeWgslCost(champ);
    EXPECT_EQ(cost.Taps, 6U);
    EXPECT_EQ(cost.Macs, 7576U);
}

TEST(AfntcGpuTests, PackAndEvaluateGpuWeightsMatchCpuReference)
{
    EncodeInput input{};
    AfntcHeader& hdr = input.Header;
    hdr.MaterialId = "gpu_pack_parity";
    hdr.GenId = "unit_test";
    hdr.BaseRes = 8;
    hdr.PyrRes = 4;
    hdr.PyrChannels = 4;
    hdr.AuxRes = 8;
    hdr.AuxChannels = 1;
    hdr.QuantBits = 7;
    hdr.AuxQuantBits = 6;
    hdr.PyrChannelBits = {7, 7, 7, 7};
    hdr.AuxChannelBits = {6};
    hdr.MipU8Full = true;
    hdr.Entropy = EntropyMode::PlanarMed;
    hdr.Storage = MipStorage::BaseOnly;
    hdr.PyrNumMips = 3;
    hdr.AuxNumMips = 4;
    hdr.TapCount = 4;
    hdr.AuxTapCount = 2;
    hdr.TapScheme = "gauss_legendre";
    auto [tOff, tWt] = ComputeTapOffsetsAndWeights(4, "gauss_legendre");
    auto [aOff, aWt] = ComputeTapOffsetsAndWeights(2, "uniform");
    hdr.TapOffsets = std::move(tOff);
    hdr.TapWeights = std::move(tWt);
    hdr.AuxOffsets = std::move(aOff);
    hdr.AuxWeights = std::move(aWt);
    hdr.SpanScale = 1.0f;
    hdr.AuxSpanScale = 0.9f;
    hdr.LodBiasShift = -0.1f;
    hdr.Cond = CondMode::Trig6;
    hdr.MlpHidden = 4;
    hdr.MlpLayers = 2;
    hdr.Act = Activation::Gelu;
    hdr.UseSkip = true;
    hdr.UseFilm = true;
    hdr.DirectSkip = true;
    hdr.Normal = NormalMode::Oct;
    hdr.WeightQuant = WeightDtype::Fp16;

    MipLevel pyr{};
    pyr.Width = 4;
    pyr.Height = 4;
    pyr.Channels = 4;
    pyr.Data.resize(4 * 4 * 4);
    for (std::size_t i = 0; i < pyr.Data.size(); ++i)
        pyr.Data[i] = static_cast<std::uint8_t>((i * 5U + 17U) & 127U);
    input.PyramidQuantLevels.push_back(std::move(pyr));

    MipLevel aux{};
    aux.Width = 8;
    aux.Height = 8;
    aux.Channels = 1;
    aux.Data.resize(8 * 8);
    for (std::size_t i = 0; i < aux.Data.size(); ++i)
        aux.Data[i] = static_cast<std::uint8_t>((i * 3U + 5U) & 63U);
    input.AuxQuantLevels.push_back(std::move(aux));

    auto addTensor = [&](const std::string& name, std::vector<std::uint32_t> shape, bool isFilmBias) {
        std::size_t numel = 1;
        for (std::uint32_t d : shape)
            numel *= d;
        std::vector<float> vals(numel, 0.0f);
        for (std::size_t i = 0; i < numel; ++i)
        {
            vals[i] = isFilmBias ? (i < 4 ? 1.0f : 0.0f)
                                 : (static_cast<float>(static_cast<int>(i % 7) - 3) * 0.05f);
        }
        input.Weights.InsertOrAssign(name, std::move(vals));
        input.WeightShapes.InsertOrAssign(name, std::move(shape));
        input.WeightOrder.push_back(name);
    };

    addTensor("hidden.0.weight", {4, 11}, false);
    addTensor("hidden.0.bias", {4}, false);
    addTensor("hidden.1.weight", {4, 4}, false);
    addTensor("hidden.1.bias", {4}, false);
    addTensor("out.weight", {8, 4}, false);
    addTensor("out.bias", {8}, false);
    addTensor("direct.weight", {8, 5}, false);
    addTensor("film.0.weight", {8, 6}, false);
    addTensor("film.0.bias", {8}, true);
    addTensor("film.1.weight", {8, 6}, false);
    addTensor("film.1.bias", {8}, true);

    std::vector<std::uint8_t> bytes;
    std::string err;
    ASSERT_TRUE(SerializeAfntc(input, bytes, nullptr, &err)) << err;
    AfntcAsset asset{};
    ASSERT_TRUE(ParseAfntc(bytes, asset, &err)) << err;

    PackedAfntcGpuData packed{};
    ASSERT_TRUE(PackAfntcGpuData(asset, packed, &err)) << err;
    EXPECT_TRUE(packed.HasAux);
    EXPECT_EQ(packed.Weights.Width, kAfntcWeightTexWidth);
    EXPECT_GE(packed.Weights.Height, 1u);
    EXPECT_GE(packed.Weights.Hidden[0].BaseRow, 0);
    EXPECT_GE(packed.Weights.Hidden[1].BaseRow, 0);
    EXPECT_GE(packed.Weights.Film[0].BaseRow, 0);
    EXPECT_GE(packed.Weights.Out.BaseRow, 0);
    EXPECT_GE(packed.Weights.Direct.BaseRow, 0);

    DecodedPbr cpuRef{};
    DecodedPbr gpuRef{};
    ASSERT_TRUE(EvaluateAfntc(asset, 0.35f, 0.62f, 0.5f, 4.0f, 0.7f, cpuRef, &err)) << err;
    ASSERT_TRUE(EvaluatePackedAfntcGpuData(asset, packed, 0.35f, 0.62f, 0.5f, 4.0f, 0.7f, gpuRef, &err)) << err;

    constexpr float kTol = 5e-3f;
    for (int i = 0; i < 3; ++i)
        EXPECT_NEAR(gpuRef.Albedo[i], cpuRef.Albedo[i], kTol);
    EXPECT_NEAR(gpuRef.Roughness, cpuRef.Roughness, kTol);
    EXPECT_NEAR(gpuRef.Metallic, cpuRef.Metallic, kTol);
    EXPECT_NEAR(gpuRef.NormalEnc[0], cpuRef.NormalEnc[0], kTol);
    EXPECT_NEAR(gpuRef.NormalEnc[1], cpuRef.NormalEnc[1], kTol);
    EXPECT_NEAR(gpuRef.AoHeight, cpuRef.AoHeight, kTol);
}

TEST(AfntcGpuTests, AfntcSurfaceShaderCompilesWithShaderComposer)
{
    if (!Rendering::ShaderCompileService::IsCompilerAvailable())
        GTEST_SKIP() << "Shader compiler unavailable in this build";

    const std::filesystem::path shaderDir = TestPaths::StagedRenderingShadersDir();
    ASSERT_TRUE(std::filesystem::is_directory(shaderDir));
    const std::filesystem::path pkgShaderDir = std::filesystem::path(AFNTC_PACKAGE_ROOT_DIR) / "Assets" / "Shaders";
    ASSERT_TRUE(std::filesystem::is_directory(pkgShaderDir));

    const TestUtils::ScopedTempDir temp{TestUtils::MakeUniqueTempDirectory("afntc-shader-compile")};
    Rendering::MaterialBuildContext context{};
    context.AdapterShaderDir = shaderDir;
    context.IncludeDirs = {shaderDir, pkgShaderDir};
    context.PackageShaderDirs.push_back(pkgShaderDir);
    context.CacheRoot = temp.Path() / "Shaders";

    MaterialDocument doc{};
    doc.schemaVersion = 3;
    doc.materialName = "AfntcCompileProbe";
    doc.lightingModel = "StandardPBR";
    doc.surfaceShader = "Surfaces/afntc_pbr.glsl";
    doc.alphaMode = MaterialAlphaMode::Opaque;
    doc.textures["albedoMap"] = std::string{};
    doc.textures["normalMap"] = std::string{};
    doc.textures["metallicRoughnessMap"] = std::string{};
    doc.properties["afntcUvParams"] = std::vector<float>{1.0f, 1.0f, 0.0f, 0.0f};
    doc.properties["afntcArch0"] = std::vector<float>{1024.0f, 512.0f, 4.0f, 0.0f};
    doc.properties["afntcArch1"] = std::vector<float>{0.0f, 2.0f, 0.0f, 0.0f};
    doc.properties["afntcDims0"] = std::vector<float>{3.0f, 3.0f, 32.0f, 0.0f};
    doc.properties["afntcDims1"] = std::vector<float>{1.0f, 1.0f, 1.0f, 1.0f};
    doc.properties["afntcWeightLayout0"] = std::vector<float>{0.0f, 8.0f, 16.0f, -1.0f};
    doc.properties["afntcWeightLayout1"] = std::vector<float>{24.0f, 26.0f, 42.0f, -1.0f};
    doc.properties["afntcWeightLayout2"] = std::vector<float>{-1.0f, -1.0f, -1.0f, 44.0f};
    doc.properties["afntcPyrMeta"] = std::vector<float>{2.0f, 0.0f, 0.85f, 0.85f};
    doc.properties["afntcExtra0"] = std::vector<float>{0.0f, 0.0f, 0.0f, 0.0f};
    doc.properties["afntcTapOffsets"] = std::vector<float>{-0.5f, 0.5f, 0.0f, 0.0f};
    doc.properties["afntcTapWeights"] = std::vector<float>{0.5f, 0.5f, 0.0f, 0.0f};
    doc.properties["afntcAuxTapOffsets"] = std::vector<float>{-0.5f, 0.5f, 0.0f, 0.0f};
    doc.properties["afntcAuxTapWeights"] = std::vector<float>{0.5f, 0.5f, 0.0f, 0.0f};

    using K = Rendering::MaterialKeyword;
    const Rendering::MaterialBuildResult forwardRes = Rendering::BuildMaterialToShaderPackage(
        doc, temp.Path() / "AfntcCompileProbe.material", "AfntcCompileProbe", context,
        Rendering::ShaderSourceKind::SpirV, K::ForwardPlus | K::Shadows | K::IBL | K::Instanced,
        Rendering::VertexAttributeFlags::StandardMesh);
    ASSERT_TRUE(forwardRes.success) << (forwardRes.errors.empty() ? std::string{} : forwardRes.errors.front());

    const Rendering::MaterialBuildResult depthRes = Rendering::BuildMaterialToShaderPackage(
        doc, temp.Path() / "AfntcCompileProbe.material", "AfntcCompileProbeDepth", context,
        Rendering::ShaderSourceKind::SpirV, K::DepthOnlyFragment | K::Instanced,
        Rendering::VertexAttributeFlags::StandardMesh);
    ASSERT_TRUE(depthRes.success) << (depthRes.errors.empty() ? std::string{} : depthRes.errors.front());
}

TEST(AfntcGpuTests, AfntcSurfaceSchemaRoundTripAndIdleWorkGate)
{
    RegisterAfntcSceneSchemas();
    const Scene::ISceneComponentSchema* schema = Scene::SceneSchemaRegistry::Find("AfntcSurface");
    ASSERT_NE(schema, nullptr);

    ECS::World world;
    struct TestAfntcSystem final : AfntcRuntimeSystem
    {
        TestAfntcSystem() : AfntcRuntimeSystem(nullptr) {}
        bool PublicHasScheduledWork(ECS::World& w) { return HasScheduledWork(w); }
    };
    TestAfntcSystem sys;
    EXPECT_FALSE(sys.PublicHasScheduledWork(world));

    const ECS::EntityHandle entity = world.CreateEntity();
    std::string err;
    ASSERT_TRUE(schema->AddDefault(world, entity, &err)) << err;
    EXPECT_TRUE(sys.PublicHasScheduledWork(world));

    const Scene::SceneReadContext readCtx{};
    ASSERT_TRUE(schema->ApplyProperty(world, entity, readCtx, "assetPath", "\"Assets/test_brick.afntc\"", &err)) << err;
    ASSERT_TRUE(schema->ApplyProperty(world, entity, readCtx, "uvScaleX", "2.5", &err)) << err;
    ASSERT_TRUE(schema->ApplyProperty(world, entity, readCtx, "uvScaleY", "3.0", &err)) << err;
    ASSERT_TRUE(schema->ApplyProperty(world, entity, readCtx, "uvOffsetX", "0.25", &err)) << err;
    ASSERT_TRUE(schema->ApplyProperty(world, entity, readCtx, "uvOffsetY", "-0.5", &err)) << err;
    ASSERT_TRUE(schema->ApplyProperty(world, entity, readCtx, "lodBiasShift", "0.75", &err)) << err;
    ASSERT_TRUE(schema->ApplyProperty(world, entity, readCtx, "enabled", "false", &err)) << err;
    ASSERT_TRUE(schema->ApplyProperty(world, entity, readCtx, "revision", "7", &err)) << err;

    std::vector<std::string> lines;
    schema->Serialize(world, entity, Scene::SceneWriteContext::WithoutWorld(), lines);
    EXPECT_FALSE(lines.empty());

    const ECS::EntityHandle entity2 = world.CreateEntity();
    ASSERT_TRUE(schema->AddDefault(world, entity2, &err)) << err;
    for (const std::string& line : lines)
    {
        const std::size_t eq = line.find(" = ");
        ASSERT_NE(eq, std::string::npos) << line;
        const std::size_t dot = line.find('.');
        ASSERT_NE(dot, std::string::npos) << line;
        const std::string prop = line.substr(dot + 1u, eq - dot - 1u);
        const std::string val = line.substr(eq + 3u);
        ASSERT_TRUE(schema->ApplyProperty(world, entity2, readCtx, prop, val, &err)) << line << ": " << err;
    }

    const auto* c2 = world.GetComponent<Components::AfntcSurface>(entity2);
    ASSERT_NE(c2, nullptr);
    EXPECT_EQ(AfntcPathStore::Get().Resolve(c2->AssetPathHash), "Assets/test_brick.afntc");
    EXPECT_FLOAT_EQ(c2->UvScaleX, 2.5f);
    EXPECT_FLOAT_EQ(c2->UvScaleY, 3.0f);
    EXPECT_FLOAT_EQ(c2->UvOffsetX, 0.25f);
    EXPECT_FLOAT_EQ(c2->UvOffsetY, -0.5f);
    EXPECT_FLOAT_EQ(c2->LodBiasShift, 0.75f);
    EXPECT_FALSE(c2->Enabled);
    EXPECT_EQ(c2->Revision, 7u);
}

} // namespace
} // namespace GameEngine::Afntc
