#include "RavineCamera.h"
#include "RavineComponent.h"
#include "RavineRenderFeature.h"
#include "RavineSceneSchema.h"
#include "RavineSession.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/RenderServices.h"
#include "Scene/SceneSchemaRegistry.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace
{

float HalfToFloat(std::uint16_t h) noexcept
{
    const std::uint32_t sign = (static_cast<std::uint32_t>(h & 0x8000u)) << 16u;
    const std::uint32_t exp = (h >> 10u) & 0x1Fu;
    const std::uint32_t mant = h & 0x03FFu;
    std::uint32_t bits = 0u;
    if (exp == 0u)
    {
        if (mant == 0u)
            bits = sign;
        else
        {
            std::uint32_t m = mant;
            std::uint32_t e = 113u;
            while ((m & 0x0400u) == 0u)
            {
                m <<= 1u;
                --e;
            }
            m &= 0x03FFu;
            bits = sign | (e << 23u) | (m << 13u);
        }
    }
    else if (exp == 31u)
    {
        bits = sign | 0x7F800000u | (mant << 13u);
    }
    else
    {
        bits = sign | ((exp + 112u) << 23u) | (mant << 13u);
    }
    float out = 0.0f;
    std::memcpy(&out, &bits, sizeof(out));
    return out;
}

void WritePpmRgba8(const std::filesystem::path& path,
                   const std::vector<std::uint8_t>& rgba,
                   std::uint32_t width,
                   std::uint32_t height)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream f(path, std::ios::binary);
    ASSERT_TRUE(f.is_open()) << "Failed to open " << path;
    f << "P6\n" << width << " " << height << "\n255\n";
    for (std::size_t i = 0; i < static_cast<std::size_t>(width) * height; ++i)
    {
        const char rgb[3] = {
            static_cast<char>(rgba[i * 4u + 0u]),
            static_cast<char>(rgba[i * 4u + 1u]),
            static_cast<char>(rgba[i * 4u + 2u]),
        };
        f.write(rgb, 3);
    }
}

void WritePpmHdrPreview(const std::filesystem::path& path,
                        const std::vector<std::uint8_t>& hdrRgba16f,
                        std::uint32_t width,
                        std::uint32_t height)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream f(path, std::ios::binary);
    ASSERT_TRUE(f.is_open()) << "Failed to open " << path;
    f << "P6\n" << width << " " << height << "\n255\n";
    const auto* halfs = reinterpret_cast<const std::uint16_t*>(hdrRgba16f.data());
    auto toByte = [](float linear) -> char {
        const float x = std::max(0.0f, linear);
        const float tm = x / (1.0f + x);
        const float srgb = std::pow(std::clamp(tm, 0.0f, 1.0f), 1.0f / 2.2f);
        return static_cast<char>(std::lround(srgb * 255.0f));
    };
    for (std::size_t i = 0; i < static_cast<std::size_t>(width) * height; ++i)
    {
        const char rgb[3] = {
            toByte(HalfToFloat(halfs[i * 4u + 0u])),
            toByte(HalfToFloat(halfs[i * 4u + 1u])),
            toByte(HalfToFloat(halfs[i * 4u + 2u])),
        };
        f.write(rgb, 3);
    }
}

TEST(RavineTests, ComponentDefaultsAndSchemaRoundTrip)
{
    GameEngine::Ravine::RegisterRavineSceneSchemas();

    const auto* schema = GameEngine::Scene::SceneSchemaRegistry::Find("RavineGorge");
    ASSERT_NE(schema, nullptr);

    GameEngine::ECS::World srcWorld;
    const auto srcEntity = srcWorld.CreateEntity();
    GameEngine::Components::RavineGorge src{};
    src.Enabled = true;
    src.RenderInSceneView = false;
    src.Paused = true;
    src.IncludeSky = false;
    src.UpstreamFilmicLook = true;
    src.ResolutionScale = 0.5f;
    src.PlaybackSpeed = 1.75f;
    src.ExposureScale = 1.35f;
    srcWorld.AddComponentImmediate(srcEntity, src);

    std::vector<std::string> lines;
    const GameEngine::Scene::SceneWriteContext writeCtx = GameEngine::Scene::SceneWriteContext::WithoutWorld();
    schema->Serialize(srcWorld, srcEntity, writeCtx, lines);
    ASSERT_FALSE(lines.empty());

    GameEngine::ECS::World dstWorld;
    const auto dstEntity = dstWorld.CreateEntity();
    GameEngine::Scene::SceneReadContext readCtx{};
    for (const std::string& line : lines)
    {
        const std::size_t eq = line.find(" = ");
        ASSERT_NE(eq, std::string::npos);
        const std::string prop = line.substr(strlen("RavineGorge."), eq - strlen("RavineGorge."));
        const std::string val = line.substr(eq + 3u);
        std::string err;
        ASSERT_TRUE(schema->ApplyProperty(dstWorld, dstEntity, readCtx, prop, val, &err)) << err;
    }

    const auto* dst = dstWorld.GetComponent<GameEngine::Components::RavineGorge>(dstEntity);
    ASSERT_NE(dst, nullptr);
    EXPECT_EQ(dst->Enabled, src.Enabled);
    EXPECT_EQ(dst->RenderInSceneView, src.RenderInSceneView);
    EXPECT_EQ(dst->Paused, src.Paused);
    EXPECT_EQ(dst->IncludeSky, src.IncludeSky);
    EXPECT_EQ(dst->UpstreamFilmicLook, src.UpstreamFilmicLook);
    EXPECT_NEAR(dst->ResolutionScale, src.ResolutionScale, 1e-4f);
    EXPECT_NEAR(dst->PlaybackSpeed, src.PlaybackSpeed, 1e-4f);
    EXPECT_NEAR(dst->ExposureScale, src.ExposureScale, 1e-4f);
}

TEST(RavineTests, CameraMappingAndAxisParity)
{
    GameEngine::Ravine::RavineCameraMapping m{};
    const GameEngine::Mathematics::Vector3 eyeW{0.0f, 1.631f, 0.0f};
    const GameEngine::Mathematics::Vector3 fwdW{0.0f, 0.0f, 1.0f};
    const GameEngine::Mathematics::Vector3 rightW{1.0f, 0.0f, 0.0f};
    const GameEngine::Mathematics::Vector3 upW{0.0f, 1.0f, 0.0f};

    constexpr float kFovY = 1.04719755f; // 60 deg
    const float tanHalfY = std::tan(kFovY * 0.5f);
    const float tanHalfX = tanHalfY * (16.0f / 9.0f);

    ASSERT_TRUE(GameEngine::Ravine::MapLuciaCameraToRavine(
        eyeW, eyeW, fwdW, rightW, upW,
        1.0f / tanHalfX, 1.0f / tanHalfY,
        {0.0f, 0.0f, 0.0f},
        GameEngine::Mathematics::Quaternion::Identity(),
        {1.0f, 1.0f, 1.0f},
        m));

    EXPECT_NEAR(m.EyeRavine.x, 0.0f, 1e-4f);
    EXPECT_NEAR(m.EyeRavine.y, 1.631f, 1e-4f);
    EXPECT_NEAR(m.EyeRavine.z, 0.0f, 1e-4f);
    EXPECT_NEAR(m.ForwardRavine.x, 0.0f, 1e-4f);
    EXPECT_NEAR(m.ForwardRavine.y, 0.0f, 1e-4f);
    EXPECT_NEAR(m.ForwardRavine.z, -1.0f, 1e-4f);
    EXPECT_NEAR(m.UpRavine.y, 1.0f, 1e-4f);
    EXPECT_NEAR(m.FovYRad, kFovY, 1e-4f);
    EXPECT_NEAR(m.Aspect, 16.0f / 9.0f, 1e-4f);
    EXPECT_NEAR(m.UniformScale, 1.0f, 1e-4f);

    // Offset and scaled entity test: Lucia (0, 0, 10) with entity at (0, 0, 2) scale 2 -> local (0, 0, 4) -> Ravine (0, 0, -4).
    ASSERT_TRUE(GameEngine::Ravine::MapLuciaCameraToRavine(
        {0.0f, 2.0f, 10.0f}, {0.0f, 2.0f, 10.0f}, fwdW, rightW, upW,
        1.0f / tanHalfX, 1.0f / tanHalfY,
        {0.0f, 0.0f, 2.0f},
        GameEngine::Mathematics::Quaternion::Identity(),
        {2.0f, 2.0f, 2.0f},
        m));
    EXPECT_NEAR(m.EyeRavine.x, 0.0f, 1e-4f);
    EXPECT_NEAR(m.EyeRavine.y, 1.0f, 1e-4f);
    EXPECT_NEAR(m.EyeRavine.z, -4.0f, 1e-4f);
    EXPECT_NEAR(m.UniformScale, 2.0f, 1e-4f);
}

TEST(RavineTests, NativeRenderGorgeAndUnderwater)
{
#if !(defined(GE_RAVINE_HAS_RUST) && GE_RAVINE_HAS_RUST)
    GTEST_SKIP() << "Built without Rust ravine-ffi backend.";
#else
    auto session = std::make_shared<GameEngine::Ravine::RavineSession>();
    std::string err;
    constexpr std::uint32_t kWidth = 960u;
    constexpr std::uint32_t kHeight = 540u;
    ASSERT_TRUE(session->InitializeSync(kWidth, kHeight, &err)) << err;

    const float bedAtOrigin = session->SampleBedHeight(0.0f, -12.0f);
    EXPECT_TRUE(std::isfinite(bedAtOrigin));

    std::vector<std::uint8_t> hdr;
    std::vector<std::uint8_t> depth;
    std::vector<std::uint8_t> preview;

    GameEngine::Ravine::RavineRenderRequest gorgeReq{};
    gorgeReq.ViewKey = 1u;
    gorgeReq.Eye = {0.0f, 1.631f, 0.0f};
    gorgeReq.Forward = {0.0f, std::sin(0.101f), -std::cos(0.101f)};
    gorgeReq.Up = {0.0f, 1.0f, 0.0f};
    gorgeReq.FovYRad = 1.04719755f;
    gorgeReq.DtSeconds = 1.0f / 60.0f;
    gorgeReq.Width = kWidth;
    gorgeReq.Height = kHeight;
    gorgeReq.IncludeSky = true;
    gorgeReq.UpstreamFilmic = false;
    gorgeReq.ExposureScale = 1.0f;

    // Warm up water/TAA/exposure meter across several frames.
    for (int i = 0; i < 6; ++i)
    {
        ASSERT_TRUE(session->RenderHdrAndDepth(gorgeReq, hdr, depth, i == 5 ? &preview : nullptr));
    }

    ASSERT_EQ(hdr.size(), static_cast<std::size_t>(kWidth) * kHeight * 8u);
    ASSERT_EQ(depth.size(), static_cast<std::size_t>(kWidth) * kHeight * 4u);
    ASSERT_EQ(preview.size(), static_cast<std::size_t>(kWidth) * kHeight * 4u);

    const auto* halfs = reinterpret_cast<const std::uint16_t*>(hdr.data());
    const auto* depths = reinterpret_cast<const float*>(depth.data());
    double lumSum = 0.0;
    std::size_t finiteDepthCount = 0u;
    for (std::size_t i = 0; i < static_cast<std::size_t>(kWidth) * kHeight; ++i)
    {
        const float r = HalfToFloat(halfs[i * 4u + 0u]);
        const float g = HalfToFloat(halfs[i * 4u + 1u]);
        const float b = HalfToFloat(halfs[i * 4u + 2u]);
        const float a = HalfToFloat(halfs[i * 4u + 3u]);
        ASSERT_TRUE(std::isfinite(r) && std::isfinite(g) && std::isfinite(b) && std::isfinite(a));
        lumSum += 0.2126 * r + 0.7152 * g + 0.0722 * b;
        if (std::isfinite(depths[i]) && depths[i] > 0.03f && depths[i] <= 200.0f)
            ++finiteDepthCount;
    }
    EXPECT_GT(lumSum / static_cast<double>(kWidth * kHeight), 0.01);
    EXPECT_GT(finiteDepthCount, static_cast<std::size_t>(kWidth * kHeight) * 9u / 10u);

#if defined(__APPLE__)
    GameEngine::Ravine::RavineNativeTexturePair nativePair{};
    ASSERT_TRUE(session->RenderGpuOnly(gorgeReq, nativePair));
    EXPECT_NE(nativePair.Device, nullptr);
    EXPECT_NE(nativePair.Queue, nullptr);
    EXPECT_NE(nativePair.HdrTexture, nullptr);
    EXPECT_NE(nativePair.DepthTexture, nullptr);
    EXPECT_EQ(nativePair.Width, kWidth);
    EXPECT_EQ(nativePair.Height, kHeight);
    session->WaitIdle();
#endif

    const char* dumpDirEnv = std::getenv("GE_RAVINE_DUMP_DIR");
    if (dumpDirEnv && dumpDirEnv[0] != '\0')
    {
        const std::filesystem::path dumpDir(dumpDirEnv);
        WritePpmRgba8(dumpDir / "gorge_upstream_filmic.ppm", preview, kWidth, kHeight);
        WritePpmHdrPreview(dumpDir / "gorge_scene_hdr.ppm", hdr, kWidth, kHeight);
    }

    // Underwater plunge-pool pose looking toward waterfall bubbles.
    GameEngine::Ravine::RavineRenderRequest uwReq = gorgeReq;
    uwReq.Eye = {-1.2f, -0.6f, -20.5f};
    uwReq.Forward = {-0.15f, 0.22f, -0.96f};
    uwReq.Up = {0.0f, 1.0f, 0.0f};
    session->ResetTemporal(0.0f);
    for (int i = 0; i < 6; ++i)
    {
        ASSERT_TRUE(session->RenderHdrAndDepth(uwReq, hdr, depth, i == 5 ? &preview : nullptr));
    }
    if (dumpDirEnv && dumpDirEnv[0] != '\0')
    {
        const std::filesystem::path dumpDir(dumpDirEnv);
        WritePpmRgba8(dumpDir / "underwater_upstream_filmic.ppm", preview, kWidth, kHeight);
        WritePpmHdrPreview(dumpDir / "underwater_scene_hdr.ppm", hdr, kWidth, kHeight);
    }

    session->Shutdown();
#endif
}

TEST(RavineTests, TransparentSkyOutputsZeroRgbAndNoSkyContamination)
{
#if !(defined(GE_RAVINE_HAS_RUST) && GE_RAVINE_HAS_RUST)
    GTEST_SKIP() << "Built without Rust ravine-ffi backend.";
#else
    auto session = std::make_shared<GameEngine::Ravine::RavineSession>();
    std::string err;
    constexpr std::uint32_t kWidth = 480u;
    constexpr std::uint32_t kHeight = 270u;
    ASSERT_TRUE(session->InitializeSync(kWidth, kHeight, &err)) << err;

    GameEngine::Ravine::RavineRenderRequest req{};
    req.ViewKey = 2u;
    req.Eye = {0.0f, 1.631f, 0.0f};
    req.Forward = {0.0f, std::sin(0.101f), -std::cos(0.101f)};
    req.Up = {0.0f, 1.0f, 0.0f};
    req.FovYRad = 1.04719755f;
    req.DtSeconds = 1.0f / 60.0f;
    req.Width = kWidth;
    req.Height = kHeight;
    req.IncludeSky = false;
    req.UpstreamFilmic = false;
    req.ExposureScale = 1.0f;

    std::vector<std::uint8_t> hdr;
    std::vector<std::uint8_t> depth;
    for (int i = 0; i < 6; ++i)
    {
        ASSERT_TRUE(session->RenderHdrAndDepth(req, hdr, depth, nullptr));
    }

    ASSERT_EQ(hdr.size(), static_cast<std::size_t>(kWidth) * kHeight * 8u);
    ASSERT_EQ(depth.size(), static_cast<std::size_t>(kWidth) * kHeight * 4u);

    const auto* halfs = reinterpret_cast<const std::uint16_t*>(hdr.data());
    const auto* depths = reinterpret_cast<const float*>(depth.data());
    std::size_t skyCount = 0u;
    std::size_t fgEdgeCount = 0u;
    double fgEdgeLumSum = 0.0;
    std::size_t fgInteriorCount = 0u;
    double fgInteriorLumSum = 0.0;
    for (std::uint32_t y = 0u; y < kHeight; ++y)
    {
        for (std::uint32_t x = 0u; x < kWidth; ++x)
        {
            const std::size_t i = static_cast<std::size_t>(y) * kWidth + x;
            const float r = HalfToFloat(halfs[i * 4u + 0u]);
            const float g = HalfToFloat(halfs[i * 4u + 1u]);
            const float b = HalfToFloat(halfs[i * 4u + 2u]);
            const float a = HalfToFloat(halfs[i * 4u + 3u]);
            const float d = depths[i];
            ASSERT_TRUE(std::isfinite(r) && std::isfinite(g) && std::isfinite(b) && std::isfinite(a));
            if (d >= 100.0f)
            {
                ++skyCount;
                EXPECT_LE(a, 0.01f) << "pixel (" << x << "," << y << ") depth=" << d;
                EXPECT_LE(std::max({r, g, b}), 0.001f) << "pixel (" << x << "," << y << ") depth=" << d;
                continue;
            }
            const bool touchesSky =
                (x > 0u && depths[i - 1u] >= 100.0f) ||
                (x + 1u < kWidth && depths[i + 1u] >= 100.0f) ||
                (y > 0u && depths[i - kWidth] >= 100.0f) ||
                (y + 1u < kHeight && depths[i + kWidth] >= 100.0f);
            const double lum = 0.2126 * r + 0.7152 * g + 0.0722 * b;
            if (touchesSky)
            {
                ++fgEdgeCount;
                fgEdgeLumSum += lum;
            }
            else
            {
                ++fgInteriorCount;
                fgInteriorLumSum += lum;
            }
        }
    }
    EXPECT_GT(skyCount, 0u);
    EXPECT_GT(fgEdgeCount, 0u);
    EXPECT_GT(fgInteriorCount, 0u);
    if (fgEdgeCount > 0u && fgInteriorCount > 0u)
    {
        const double edgeMean = fgEdgeLumSum / static_cast<double>(fgEdgeCount);
        const double interiorMean = fgInteriorLumSum / static_cast<double>(fgInteriorCount);
        EXPECT_LT(edgeMean, interiorMean * 2.5 + 0.25);
    }

    session->Shutdown();
#endif
}

TEST(RavineTests, TransparentSkySilhouettesHaveSmoothCoverageWithoutJitterOrGhosting)
{
#if !(defined(GE_RAVINE_HAS_RUST) && GE_RAVINE_HAS_RUST)
    GTEST_SKIP() << "Built without Rust ravine-ffi backend.";
#else
    auto session = std::make_shared<GameEngine::Ravine::RavineSession>();
    std::string err;
    constexpr std::uint32_t kWidth = 480u;
    constexpr std::uint32_t kHeight = 270u;
    constexpr std::size_t kPixels = static_cast<std::size_t>(kWidth) * kHeight;
    ASSERT_TRUE(session->InitializeSync(kWidth, kHeight, &err)) << err;

    GameEngine::Ravine::RavineRenderRequest req{};
    req.ViewKey = 3u;
    req.Eye = {0.0f, 1.631f, 0.0f};
    req.Forward = {0.0f, std::sin(0.101f), -std::cos(0.101f)};
    req.Up = {0.0f, 1.0f, 0.0f};
    req.FovYRad = 1.04719755f;
    req.DtSeconds = 1.0f / 60.0f;
    req.Width = kWidth;
    req.Height = kHeight;
    req.IncludeSky = false;
    req.UpstreamFilmic = false;
    req.ExposureScale = 1.0f;

    std::vector<std::uint8_t> hdr;
    std::vector<std::uint8_t> depth;
    for (int i = 0; i < 8; ++i)
    {
        ASSERT_TRUE(session->RenderHdrAndDepth(req, hdr, depth, nullptr));
    }

    std::vector<float> prevAlpha(kPixels, 0.0f);
    std::vector<bool> prevSilhouette(kPixels, false);
    std::size_t totalPartialCount = 0u;
    std::size_t totalFlips = 0u;
    std::size_t totalSilhouetteSamples = 0u;
    std::size_t partialSamples = 0u;
    double partialUnpremulLumSum = 0.0;
    double interiorLumSum = 0.0;
    std::size_t interiorCount = 0u;

    for (int frame = 8; frame < 16; ++frame)
    {
        ASSERT_TRUE(session->RenderHdrAndDepth(req, hdr, depth, nullptr));
        const auto* halfs = reinterpret_cast<const std::uint16_t*>(hdr.data());
        const auto* depths = reinterpret_cast<const float*>(depth.data());

        for (std::uint32_t y = 0u; y < kHeight; ++y)
        {
            for (std::uint32_t x = 0u; x < kWidth; ++x)
            {
                const std::size_t i = static_cast<std::size_t>(y) * kWidth + x;
                const float r = HalfToFloat(halfs[i * 4u + 0u]);
                const float g = HalfToFloat(halfs[i * 4u + 1u]);
                const float b = HalfToFloat(halfs[i * 4u + 2u]);
                const float a = HalfToFloat(halfs[i * 4u + 3u]);
                const float d = depths[i];
                ASSERT_TRUE(std::isfinite(r) && std::isfinite(g) && std::isfinite(b) && std::isfinite(a));

                if (d >= 100.0f)
                {
                    EXPECT_LE(a, 0.01f) << "frame=" << frame << " pixel=(" << x << "," << y << ")";
                    EXPECT_LE(std::max({r, g, b}), 0.001f) << "frame=" << frame << " pixel=(" << x << "," << y << ")";
                }

                const bool isPartial = (a > 0.05f && a < 0.95f);
                if (isPartial)
                {
                    ++totalPartialCount;
                    const float invA = 1.0f / a;
                    partialUnpremulLumSum += 0.2126 * (r * invA) + 0.7152 * (g * invA) + 0.0722 * (b * invA);
                    ++partialSamples;
                }

                const bool touchesSky =
                    (x > 0u && depths[i - 1u] >= 100.0f) ||
                    (x + 1u < kWidth && depths[i + 1u] >= 100.0f) ||
                    (y > 0u && depths[i - kWidth] >= 100.0f) ||
                    (y + 1u < kHeight && depths[i + kWidth] >= 100.0f);
                const bool isSilhouette = isPartial || (d < 100.0f && touchesSky);
                if (frame > 8 && (isSilhouette || prevSilhouette[i]))
                {
                    ++totalSilhouetteSamples;
                    if (std::fabs(a - prevAlpha[i]) > 0.5f)
                        ++totalFlips;
                }
                if (frame == 15 && d < 100.0f && a >= 0.95f && !touchesSky)
                {
                    interiorLumSum += 0.2126 * r + 0.7152 * g + 0.0722 * b;
                    ++interiorCount;
                }
                prevAlpha[i] = a;
                prevSilhouette[i] = isSilhouette;
            }
        }
    }

    EXPECT_GT(totalPartialCount, 0u) << "Expected fractional anti-aliased silhouette coverage.";
    EXPECT_GT(totalSilhouetteSamples, 0u);
    if (totalSilhouetteSamples > 0u)
    {
        const double flipRatio = static_cast<double>(totalFlips) / static_cast<double>(totalSilhouetteSamples);
        EXPECT_LE(flipRatio, 0.005) << "flips=" << totalFlips << " silhouetteSamples=" << totalSilhouetteSamples;
    }
    ASSERT_GT(interiorCount, 0u);
    const double interiorMean = interiorLumSum / static_cast<double>(interiorCount);
    if (partialSamples > 0u)
    {
        const double partialMean = partialUnpremulLumSum / static_cast<double>(partialSamples);
        EXPECT_LT(partialMean, interiorMean * 2.5 + 0.25);
        EXPECT_GT(partialMean, interiorMean * 0.15);
    }

    // Record foreground pixels from the final stationary frame, then pan sideways
    // to ensure newly exposed sky clears cleanly without stuck ghost trails.
    const std::vector<float> oldAlpha = prevAlpha;
    req.Eye.x += 0.35f;
    for (int i = 0; i < 6; ++i)
    {
        ASSERT_TRUE(session->RenderHdrAndDepth(req, hdr, depth, nullptr));
    }
    const auto* halfs = reinterpret_cast<const std::uint16_t*>(hdr.data());
    const auto* depths = reinterpret_cast<const float*>(depth.data());
    std::size_t disoccludedSky = 0u;
    std::size_t ghostedSky = 0u;
    for (std::size_t i = 0u; i < kPixels; ++i)
    {
        if (oldAlpha[i] > 0.5f && depths[i] >= 100.0f)
        {
            ++disoccludedSky;
            const float a = HalfToFloat(halfs[i * 4u + 3u]);
            if (a > 0.02f)
                ++ghostedSky;
        }
    }
    EXPECT_GT(disoccludedSky, 0u);
    EXPECT_EQ(ghostedSky, 0u);

    session->Shutdown();
#endif
}

TEST(RavineRenderFeature, IdleFeatureReportsNoDynamicDepth)
{
    GameEngine::Engine::Renderer::RenderServices services;
    auto& feature = services.EnsureFeature<GameEngine::Ravine::RavineRenderFeature>(services);
    EXPECT_FALSE(feature.WritesDynamicDepth());

    GameEngine::Ravine::RavineSceneEntity entity{};
    entity.EntityKey = 1u;
    entity.WorldId = 7u;
    feature.SetActiveEntities(7u, {entity});
    EXPECT_TRUE(feature.WritesDynamicDepth());

    feature.ClearEntities(7u);
    EXPECT_FALSE(feature.WritesDynamicDepth());
}

} // namespace
