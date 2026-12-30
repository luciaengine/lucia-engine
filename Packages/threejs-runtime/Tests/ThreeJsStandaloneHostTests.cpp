#include "Host/StandaloneHostCompatibilityReport.h"
#include "Host/StandaloneHostDevWatcher.h"
#include "Host/StandaloneHostFrameBudget.h"
#include "Host/StandaloneHostHud.h"
#include "Host/StandaloneHostManifest.h"
#include "Host/StandaloneHostOptions.h"
#include "Host/StandaloneThreeHostPackager.h"

#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

namespace
{

using namespace GameEngine::ThreeJsRuntime;

class ScopedTempDir
{
public:
    explicit ScopedTempDir(std::string_view tag)
    {
        m_Path = std::filesystem::temp_directory_path() /
                 ("lucia_threejs_standalone_host_" + std::string(tag));
        std::error_code fsError;
        std::filesystem::remove_all(m_Path, fsError);
        std::filesystem::create_directories(m_Path, fsError);
    }

    ~ScopedTempDir()
    {
        std::error_code fsError;
        std::filesystem::remove_all(m_Path, fsError);
    }

    ScopedTempDir(const ScopedTempDir&) = delete;
    ScopedTempDir& operator=(const ScopedTempDir&) = delete;

    const std::filesystem::path& Path() const { return m_Path; }

private:
    std::filesystem::path m_Path;
};

void WriteTextFile(const std::filesystem::path& filePath, std::string_view content)
{
    std::error_code fsError;
    std::filesystem::create_directories(filePath.parent_path(), fsError);
    std::ofstream output(filePath, std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(output.is_open()) << "Failed to open " << filePath;
    output.write(content.data(), static_cast<std::streamsize>(content.size()));
    ASSERT_TRUE(output.good());
}

TEST(ThreeJsStandaloneHostTests, ParsesAllSupportedCliOptions)
{
    const std::array<std::string_view, 14> args = {
        "--entry",
        "bundle/game.js",
        "--renderer=PathTrace",
        "--width",
        "1920",
        "--height=1080",
        "--title",
        "Demo Scene",
        "--hud",
        "--headless",
        "--frames",
        "120",
        "--manifest",
        "bundle/manifest.json",
    };

    StandaloneHostOptions options{};
    std::string error;
    ASSERT_TRUE(ParseStandaloneHostArgs(args, options, error)) << error;
    EXPECT_EQ(options.EntryScript, std::filesystem::path("bundle/game.js"));
    EXPECT_EQ(options.ManifestPath, std::filesystem::path("bundle/manifest.json"));
    EXPECT_EQ(options.Renderer, HostRendererMode::PathTrace);
    EXPECT_TRUE(options.RendererSpecified);
    EXPECT_EQ(options.Width, 1920u);
    EXPECT_TRUE(options.WidthSpecified);
    EXPECT_EQ(options.Height, 1080u);
    EXPECT_TRUE(options.HeightSpecified);
    EXPECT_EQ(options.Title, "Demo Scene");
    EXPECT_TRUE(options.TitleSpecified);
    EXPECT_TRUE(options.ShowHud);
    EXPECT_TRUE(options.Headless);
    EXPECT_EQ(options.MaxFrames, 120u);
    EXPECT_FALSE(options.ShowHelp);
    EXPECT_TRUE(ValidateStandaloneHostOptions(options, error)) << error;
}

TEST(ThreeJsStandaloneHostTests, RejectsInvalidCliArgumentsAndBounds)
{
    StandaloneHostOptions options{};
    std::string error;

    EXPECT_FALSE(ParseStandaloneHostArgs(std::array<std::string_view, 1>{"--bogus"}, options, error));
    EXPECT_FALSE(ParseStandaloneHostArgs(std::array<std::string_view, 1>{"--entry"}, options, error));
    EXPECT_FALSE(ParseStandaloneHostArgs(std::array<std::string_view, 1>{"--entry="}, options, error));
    EXPECT_FALSE(ParseStandaloneHostArgs(std::array<std::string_view, 2>{"--renderer", "raster"}, options, error));
    EXPECT_FALSE(ParseStandaloneHostArgs(std::array<std::string_view, 2>{"--width", "32"}, options, error));
    EXPECT_FALSE(ParseStandaloneHostArgs(std::array<std::string_view, 2>{"--height", "32768"}, options, error));
    EXPECT_FALSE(ParseStandaloneHostArgs(std::array<std::string_view, 2>{"--frames", "-5"}, options, error));
    EXPECT_FALSE(ParseStandaloneHostArgs(std::array<std::string_view, 2>{"--title", ""}, options, error));

    StandaloneHostOptions missingEntry{};
    EXPECT_FALSE(ValidateStandaloneHostOptions(missingEntry, error));

    EXPECT_TRUE(ParseStandaloneHostArgs(std::array<std::string_view, 1>{"--help"}, options, error));
    EXPECT_TRUE(options.ShowHelp);
    EXPECT_TRUE(ValidateStandaloneHostOptions(options, error));
}

TEST(ThreeJsStandaloneHostTests, SelectsRendererModeWithDeterministicFallback)
{
    const HostRendererSelection nativeWebGpu = SelectHostRendererMode(HostRendererMode::WebGpu, true, true);
    EXPECT_EQ(nativeWebGpu.ActiveMode, HostRendererMode::WebGpu);
    EXPECT_FALSE(nativeWebGpu.UsedFallback);
    EXPECT_TRUE(nativeWebGpu.BackendAvailable);

    const HostRendererSelection nativePathTrace = SelectHostRendererMode(HostRendererMode::PathTrace, true, true);
    EXPECT_EQ(nativePathTrace.ActiveMode, HostRendererMode::PathTrace);
    EXPECT_FALSE(nativePathTrace.UsedFallback);
    EXPECT_TRUE(nativePathTrace.BackendAvailable);

    const HostRendererSelection fallbackToWebGpu = SelectHostRendererMode(HostRendererMode::PathTrace, true, false);
    EXPECT_EQ(fallbackToWebGpu.ActiveMode, HostRendererMode::WebGpu);
    EXPECT_TRUE(fallbackToWebGpu.UsedFallback);
    EXPECT_TRUE(fallbackToWebGpu.BackendAvailable);
    EXPECT_FALSE(fallbackToWebGpu.Reason.empty());

    const HostRendererSelection fallbackToPathTrace = SelectHostRendererMode(HostRendererMode::WebGpu, false, true);
    EXPECT_EQ(fallbackToPathTrace.ActiveMode, HostRendererMode::PathTrace);
    EXPECT_TRUE(fallbackToPathTrace.UsedFallback);
    EXPECT_TRUE(fallbackToPathTrace.BackendAvailable);
    EXPECT_FALSE(fallbackToPathTrace.Reason.empty());

    const HostRendererSelection noneAvailable = SelectHostRendererMode(HostRendererMode::PathTrace, false, false);
    EXPECT_TRUE(noneAvailable.UsedFallback);
    EXPECT_FALSE(noneAvailable.BackendAvailable);
    EXPECT_FALSE(noneAvailable.Reason.empty());
}

TEST(ThreeJsStandaloneHostTests, RoundTripsManifestAndAppliesCliPrecedence)
{
    StandaloneHostManifest source{};
    source.SchemaVersion = StandaloneHostManifest::kSupportedSchemaVersion;
    source.Title = "Standalone Demo";
    source.Entry = "game.js";
    source.DefaultRenderer = HostRendererMode::PathTrace;
    source.Width = 1600u;
    source.Height = 900u;
    source.Assets = {"assets/model.glb", "THREE-LICENSE.txt"};

    const std::string json = SerializeStandaloneHostManifest(source);
    StandaloneHostManifest loaded{};
    std::string error;
    ASSERT_TRUE(LoadStandaloneHostManifestFromJson(json, loaded, error)) << error;
    EXPECT_EQ(loaded.SchemaVersion, 1u);
    EXPECT_EQ(loaded.Title, "Standalone Demo");
    EXPECT_EQ(loaded.Entry, "game.js");
    EXPECT_EQ(loaded.DefaultRenderer, HostRendererMode::PathTrace);
    EXPECT_EQ(loaded.Width, 1600u);
    EXPECT_EQ(loaded.Height, 900u);
    EXPECT_EQ(loaded.Assets, source.Assets);

    StandaloneHostOptions defaultsOnly{};
    ApplyManifestDefaults(loaded, std::filesystem::path("/pkg/bundle"), defaultsOnly);
    EXPECT_EQ(defaultsOnly.EntryScript, std::filesystem::path("/pkg/bundle/game.js"));
    EXPECT_EQ(defaultsOnly.Renderer, HostRendererMode::PathTrace);
    EXPECT_EQ(defaultsOnly.Width, 1600u);
    EXPECT_EQ(defaultsOnly.Height, 900u);
    EXPECT_EQ(defaultsOnly.Title, "Standalone Demo");

    StandaloneHostOptions overridden{};
    overridden.Renderer = HostRendererMode::WebGpu;
    overridden.RendererSpecified = true;
    overridden.Width = 800u;
    overridden.WidthSpecified = true;
    overridden.Title = "Custom Title";
    overridden.TitleSpecified = true;
    ApplyManifestDefaults(loaded, std::filesystem::path("/pkg/bundle"), overridden);
    EXPECT_EQ(overridden.Renderer, HostRendererMode::WebGpu);
    EXPECT_EQ(overridden.Width, 800u);
    EXPECT_EQ(overridden.Height, 900u);
    EXPECT_EQ(overridden.Title, "Custom Title");
}

TEST(ThreeJsStandaloneHostTests, RejectsUnsafeAndMalformedManifestEntries)
{
    EXPECT_FALSE(IsSafeBundleRelativePath(""));
    EXPECT_FALSE(IsSafeBundleRelativePath("."));
    EXPECT_FALSE(IsSafeBundleRelativePath("../secret.js"));
    EXPECT_FALSE(IsSafeBundleRelativePath("assets/../../secret.js"));
    EXPECT_FALSE(IsSafeBundleRelativePath("/etc/passwd"));
    EXPECT_FALSE(IsSafeBundleRelativePath("C:/Windows/System32/cmd.exe"));
    EXPECT_FALSE(IsSafeBundleRelativePath("assets\\scene.glb"));
    EXPECT_FALSE(IsSafeBundleRelativePath("assets//scene.glb"));
    EXPECT_FALSE(IsSafeBundleRelativePath("assets/%2e%2e/secret.js"));
    EXPECT_FALSE(IsSafeBundleRelativePath("assets/a%2fb.js"));
    EXPECT_FALSE(IsSafeBundleRelativePath("CON.js"));
    EXPECT_TRUE(IsSafeBundleRelativePath("game.js"));
    EXPECT_TRUE(IsSafeBundleRelativePath("assets/models/scene.glb"));

    StandaloneHostManifest manifest{};
    std::string error;
    EXPECT_FALSE(LoadStandaloneHostManifestFromJson("{bad json", manifest, error));
    EXPECT_FALSE(LoadStandaloneHostManifestFromJson(R"({"schemaVersion":99,"entry":"game.js"})", manifest, error));
    EXPECT_FALSE(LoadStandaloneHostManifestFromJson(R"({"entry":"../escape.js"})", manifest, error));
    EXPECT_FALSE(LoadStandaloneHostManifestFromJson(
        R"({"entry":"game.js","assets":["assets/ok.bin","assets/../escape.bin"]})", manifest, error));
    EXPECT_FALSE(LoadStandaloneHostManifestFromJson(
        R"({"entry":"game.js","assets":["assets/dup.bin","assets/dup.bin"]})", manifest, error));
    EXPECT_FALSE(LoadStandaloneHostManifestFromJson(R"({"entry":"game.js","renderer":"software"})", manifest, error));
    EXPECT_FALSE(LoadStandaloneHostManifestFromJson(R"({"entry":"game.js","width":10})", manifest, error));
}

TEST(ThreeJsStandaloneHostTests, ValidatesManifestFilesAndRejectsSymlinkEscape)
{
    ScopedTempDir root("manifest_files");
    const std::filesystem::path bundleDir = root.Path() / "bundle";
    const std::filesystem::path outsideFile = root.Path() / "outside.js";
    WriteTextFile(bundleDir / "game.js", "export default 1;\n");
    WriteTextFile(bundleDir / "assets/data.bin", "payload");
    WriteTextFile(outsideFile, "secret");

    StandaloneHostManifest valid{};
    valid.Entry = "game.js";
    valid.Assets = {"assets/data.bin"};
    std::string error;
    EXPECT_TRUE(ValidateStandaloneHostManifestFiles(bundleDir, valid, error)) << error;

    StandaloneHostManifest missingAsset = valid;
    missingAsset.Assets.push_back("assets/missing.bin");
    EXPECT_FALSE(ValidateStandaloneHostManifestFiles(bundleDir, missingAsset, error));

#if !defined(_WIN32)
    std::error_code symlinkError;
    const std::filesystem::path symlinkPath = bundleDir / "assets/link.js";
    std::filesystem::create_symlink(outsideFile, symlinkPath, symlinkError);
    if (!symlinkError)
    {
        StandaloneHostManifest escapeManifest = valid;
        escapeManifest.Assets.push_back("assets/link.js");
        EXPECT_FALSE(ValidateStandaloneHostManifestFiles(bundleDir, escapeManifest, error));
    }
#endif
}

TEST(ThreeJsStandaloneHostTests, ComputesHudEmaP95AndFormatsOverlay)
{
    StandaloneHostHudConfig config{};
    config.Enabled = true;
    config.EmaAlpha = 0.5;
    config.WindowCapacity = 20u;
    StandaloneHostHud hud(config);
    hud.SetRendererInfo(HostRendererMode::WebGpu, "Test GPU");

    const StandaloneHostHudSnapshot emptySnapshot = hud.GetSnapshot();
    EXPECT_EQ(emptySnapshot.FrameCount, 0u);
    EXPECT_EQ(emptySnapshot.P95FrameMs, 0.0);
    EXPECT_NE(hud.FormatOverlayText().find("warming up"), std::string::npos);

    for (uint32_t sampleIndex = 1; sampleIndex <= 20; ++sampleIndex)
        hud.RecordFrame(static_cast<double>(sampleIndex), 10u, 128ull * 1024ull * 1024ull, 1024ull * 1024ull * 1024ull);

    // Invalid samples must be ignored without corrupting EMA or window.
    hud.RecordFrame(-5.0, 99u, 0u, 0u);
    hud.RecordFrame(std::numeric_limits<double>::quiet_NaN(), 99u, 0u, 0u);
    hud.RecordFrame(std::numeric_limits<double>::infinity(), 99u, 0u, 0u);

    const StandaloneHostHudSnapshot snapshot = hud.GetSnapshot();
    EXPECT_EQ(snapshot.FrameCount, 20u);
    EXPECT_DOUBLE_EQ(snapshot.P95FrameMs, 19.0);
    EXPECT_GT(snapshot.EmaFrameMs, 18.0);
    EXPECT_LT(snapshot.EmaFrameMs, 20.0);
    EXPECT_GT(snapshot.Fps, 50.0);
    EXPECT_EQ(snapshot.DrawCount, 10u);

    const std::string overlay = hud.FormatOverlayText();
    EXPECT_NE(overlay.find("WebGPU"), std::string::npos);
    EXPECT_NE(overlay.find("p95 19 ms"), std::string::npos);
    EXPECT_NE(overlay.find("10 draws"), std::string::npos);
    EXPECT_NE(overlay.find("VRAM 128 MB / 1 GB"), std::string::npos);
    EXPECT_NE(overlay.find("Test GPU"), std::string::npos);

    hud.RecordFrame(100.0, 1u, 64ull * 1024ull * 1024ull, 0u);
    const std::string singleDrawOverlay = hud.FormatOverlayText();
    EXPECT_NE(singleDrawOverlay.find("1 draw"), std::string::npos);
    EXPECT_EQ(singleDrawOverlay.find(" / "), std::string::npos);

    hud.Reset();
    EXPECT_EQ(hud.GetSnapshot().FrameCount, 0u);
}

TEST(ThreeJsStandaloneHostTests, StagesBundleAssetsManifestAndHostExecutable)
{
    ScopedTempDir root("packager");
    const std::filesystem::path bundleDir = root.Path() / "source_bundle";
    const std::filesystem::path hostDir = root.Path() / "host_bin";
    const std::filesystem::path outputDir = root.Path() / "packaged";
    const std::filesystem::path hostExe = hostDir / "ThreeJsStandaloneHost";
    const std::filesystem::path runtimeLib = hostDir / "libEngine.dylib";
    const std::filesystem::path unrelatedFile = hostDir / "notes.txt";

    WriteTextFile(bundleDir / "game.js", "console.log('hello');\n");
    WriteTextFile(bundleDir / "assets/mesh.glb", "glb-bytes");
    WriteTextFile(bundleDir / "THREE-LICENSE.txt", "MIT");
    WriteTextFile(hostExe, "#!/bin/sh\n");
    WriteTextFile(runtimeLib, "dylib-stub");
    WriteTextFile(unrelatedFile, "ignore-me");

#if !defined(_WIN32)
    std::error_code permError;
    std::filesystem::permissions(
        hostExe,
        std::filesystem::perms::owner_read | std::filesystem::perms::owner_write |
            std::filesystem::perms::owner_exec,
        std::filesystem::perm_options::replace,
        permError);
#endif

    StandaloneThreeHostPackageRequest request{};
    request.BundleDir = bundleDir;
    request.OutputDir = outputDir;
    request.HostExecutable = hostExe;
    request.EntryRelativePath = "game.js";
    request.Title = "Packaged App";
    request.DefaultRenderer = HostRendererMode::WebGpu;
    request.Width = 1280u;
    request.Height = 720u;
    request.CopyHostRuntimeLibraries = true;

    StandaloneThreeHostPackageResult result{};
    std::string error;
    ASSERT_TRUE(StageStandaloneThreeHostPackage(request, result, error)) << error;
    EXPECT_EQ(result.StagedAssetCount, 2u);
    EXPECT_EQ(result.StagedLibraryCount, 1u);
    EXPECT_TRUE(std::filesystem::is_regular_file(result.StagedHostPath));
    EXPECT_TRUE(std::filesystem::is_regular_file(outputDir / "libEngine.dylib"));
    EXPECT_FALSE(std::filesystem::exists(outputDir / "notes.txt"));
    EXPECT_TRUE(std::filesystem::is_regular_file(result.StagedBundleDir / "game.js"));
    EXPECT_TRUE(std::filesystem::is_regular_file(result.StagedBundleDir / "assets/mesh.glb"));
    EXPECT_TRUE(std::filesystem::is_regular_file(result.ManifestPath));

    StandaloneHostManifest stagedManifest{};
    ASSERT_TRUE(LoadStandaloneHostManifest(result.ManifestPath, stagedManifest, error)) << error;
    EXPECT_EQ(stagedManifest.Title, "Packaged App");
    EXPECT_EQ(stagedManifest.Entry, "game.js");
    EXPECT_EQ(stagedManifest.Assets, (std::vector<std::string>{"THREE-LICENSE.txt", "assets/mesh.glb"}));
    EXPECT_TRUE(ValidateStandaloneHostManifestFiles(result.StagedBundleDir, stagedManifest, error)) << error;

    // Reject output directory nested inside the source bundle directory.
    StandaloneThreeHostPackageRequest nestedRequest = request;
    nestedRequest.OutputDir = bundleDir / "nested_output";
    EXPECT_FALSE(StageStandaloneThreeHostPackage(nestedRequest, result, error));

    // Reject unsafe entry path.
    StandaloneThreeHostPackageRequest traversalRequest = request;
    traversalRequest.EntryRelativePath = "../game.js";
    EXPECT_FALSE(StageStandaloneThreeHostPackage(traversalRequest, result, error));
}

TEST(ThreeJsStandaloneHostTests, ConvertsRgba8ToBgra8PreservingGreenAndAlpha)
{
    const std::vector<uint8_t> srcTight = {
        255u, 128u, 16u, 200u,
        10u, 20u, 30u, 255u,
        0u, 255u, 64u, 0u,
        120u, 90u, 240u, 127u,
    };
    std::vector<uint8_t> dstTight(srcTight.size(), 0u);
    ASSERT_TRUE(ConvertRgba8ToBgra8(srcTight.data(), dstTight.data(), 2u, 2u));
    const std::vector<uint8_t> expectedTight = {
        16u, 128u, 255u, 200u,
        30u, 20u, 10u, 255u,
        64u, 255u, 0u, 0u,
        240u, 90u, 120u, 127u,
    };
    EXPECT_EQ(dstTight, expectedTight);

    // Padded row pitches must skip trailing padding bytes without disturbing destination padding.
    constexpr size_t kPaddedPitch = 12u;
    std::vector<uint8_t> srcPadded(kPaddedPitch * 2u, 0xAAu);
    std::vector<uint8_t> dstPadded(kPaddedPitch * 2u, 0x55u);
    srcPadded[0u] = 1u;
    srcPadded[1u] = 2u;
    srcPadded[2u] = 3u;
    srcPadded[3u] = 4u;
    srcPadded[kPaddedPitch + 0u] = 11u;
    srcPadded[kPaddedPitch + 1u] = 22u;
    srcPadded[kPaddedPitch + 2u] = 33u;
    srcPadded[kPaddedPitch + 3u] = 44u;
    ASSERT_TRUE(ConvertRgba8ToBgra8(srcPadded.data(), dstPadded.data(), 1u, 2u, kPaddedPitch, kPaddedPitch));
    EXPECT_EQ(dstPadded[0u], 3u);
    EXPECT_EQ(dstPadded[1u], 2u);
    EXPECT_EQ(dstPadded[2u], 1u);
    EXPECT_EQ(dstPadded[3u], 4u);
    EXPECT_EQ(dstPadded[4u], 0x55u);
    EXPECT_EQ(dstPadded[kPaddedPitch + 0u], 33u);
    EXPECT_EQ(dstPadded[kPaddedPitch + 1u], 22u);
    EXPECT_EQ(dstPadded[kPaddedPitch + 2u], 11u);
    EXPECT_EQ(dstPadded[kPaddedPitch + 3u], 44u);

    // Reject invalid pointers, zero dimensions, and undersized row pitch.
    EXPECT_FALSE(ConvertRgba8ToBgra8(nullptr, dstTight.data(), 2u, 2u));
    EXPECT_FALSE(ConvertRgba8ToBgra8(srcTight.data(), nullptr, 2u, 2u));
    EXPECT_FALSE(ConvertRgba8ToBgra8(srcTight.data(), dstTight.data(), 0u, 2u));
    EXPECT_FALSE(ConvertRgba8ToBgra8(srcTight.data(), dstTight.data(), 2u, 0u));
    EXPECT_FALSE(ConvertRgba8ToBgra8(srcTight.data(), dstTight.data(), 2u, 2u, 4u, 8u));
}

TEST(ThreeJsStandaloneHostTests, ManifestRoundTripsOptionalPathTracingConfig)
{
    StandaloneHostManifest source;
    source.Title = "RT Showcase";
    source.Entry = "index.html";
    source.DefaultRenderer = HostRendererMode::PathTrace;
    source.Assets = {"game.js"};
    source.PathTracing.HasConfig = true;
    source.PathTracing.Enabled = true;
    source.PathTracing.MaxBounces = 6u;
    source.PathTracing.SamplesPerPixel = 2u;
    source.PathTracing.Accumulate = true;
    source.PathTracing.Denoise = true;
    source.PathTracing.DenoiseStrength = 0.85f;
    source.PathTracing.DenoiseIterations = 4u;
    source.PathTracing.SkyIntensity = 1.4f;
    source.PathTracing.RadianceClamp = 48.0f;
    source.PathTracing.Exposure = 1.15f;

    const std::string json = SerializeStandaloneHostManifest(source);
    StandaloneHostManifest parsed;
    std::string error;
    ASSERT_TRUE(LoadStandaloneHostManifestFromJson(json, parsed, error)) << error;
    EXPECT_EQ(parsed.DefaultRenderer, HostRendererMode::PathTrace);
    EXPECT_TRUE(parsed.PathTracing.HasConfig);
    EXPECT_TRUE(parsed.PathTracing.Enabled);
    EXPECT_EQ(parsed.PathTracing.MaxBounces, 6u);
    EXPECT_EQ(parsed.PathTracing.SamplesPerPixel, 2u);
    EXPECT_TRUE(parsed.PathTracing.Accumulate);
    EXPECT_TRUE(parsed.PathTracing.Denoise);
    EXPECT_NEAR(parsed.PathTracing.DenoiseStrength, 0.85f, 1.0e-5f);
    EXPECT_EQ(parsed.PathTracing.DenoiseIterations, 4u);
    EXPECT_NEAR(parsed.PathTracing.SkyIntensity, 1.4f, 1.0e-5f);
    EXPECT_NEAR(parsed.PathTracing.RadianceClamp, 48.0f, 1.0e-5f);
    EXPECT_NEAR(parsed.PathTracing.Exposure, 1.15f, 1.0e-5f);

    // Manifests without pathTracing keep HasConfig = false and Enabled = false.
    const char* kLegacyJson = R"({"schemaVersion":1,"title":"Raster","entry":"index.html","defaultRenderer":"webgpu","assets":["game.js"]})";
    StandaloneHostManifest legacy;
    ASSERT_TRUE(LoadStandaloneHostManifestFromJson(kLegacyJson, legacy, error)) << error;
    EXPECT_FALSE(legacy.PathTracing.HasConfig);
    EXPECT_FALSE(legacy.PathTracing.Enabled);
}

TEST(ThreeJsStandaloneHostTests, CompatibilityReportScrubsSensitiveDataAndEvaluatesVerdict)
{
    const std::string scrubbed = StandaloneHostCompatibilityReport::ScrubSensitiveText(
        "Failed at /Users/alice/dev/app.js and /home/bob/proj and C:\\Users\\carol\\file.js "
        "contact alice@example.com url https://user:secret@example.org/assets/a.glb?token=12345#frag");
    EXPECT_EQ(scrubbed.find("alice"), std::string::npos);
    EXPECT_EQ(scrubbed.find("bob"), std::string::npos);
    EXPECT_EQ(scrubbed.find("carol"), std::string::npos);
    EXPECT_EQ(scrubbed.find("example.com"), std::string::npos);
    EXPECT_EQ(scrubbed.find("secret"), std::string::npos);
    EXPECT_EQ(scrubbed.find("token=12345"), std::string::npos);
    EXPECT_NE(scrubbed.find("/Users/<user>/dev/app.js"), std::string::npos);
    EXPECT_NE(scrubbed.find("/home/<user>/proj"), std::string::npos);
    EXPECT_NE(scrubbed.find("C:\\Users\\<user>\\file.js"), std::string::npos);
    EXPECT_NE(scrubbed.find("<email>"), std::string::npos);
    EXPECT_NE(scrubbed.find("?<redacted>#frag"), std::string::npos);

    StandaloneHostCompatibilityReport okReport;
    okReport.SetRendererSelection(SelectHostRendererMode(HostRendererMode::WebGpu, true, true));
    okReport.SetDeviceInfo("Metal", "TestGPU", 1024ull * 1024ull * 1024ull, true);
    okReport.RecordFeature("webgpu", true, true, true);
    EXPECT_EQ(okReport.EvaluateVerdict(), CompatibilityVerdict::Ok);

    okReport.AddWarning("Fallback shader used at /Users/dave/shader.wgsl");
    okReport.AddWarning("Fallback shader used at /Users/eve/shader.wgsl");
    EXPECT_EQ(okReport.EvaluateVerdict(), CompatibilityVerdict::Limited);
    ASSERT_EQ(okReport.Warnings().size(), 1u);
    EXPECT_EQ(okReport.Warnings()[0].Count, 2u);

    okReport.RecordFeature("ray_query", true, true, false);
    EXPECT_EQ(okReport.EvaluateVerdict(), CompatibilityVerdict::Blocked);

    okReport.AddError("Fatal init error", true);
    EXPECT_EQ(okReport.EvaluateVerdict(), CompatibilityVerdict::Failed);

    const std::string json = okReport.FormatJson();
    EXPECT_NE(json.find("\"verdict\": \"failed\""), std::string::npos);
    EXPECT_EQ(json.find("dave"), std::string::npos);
    const std::string text = okReport.FormatText();
    EXPECT_NE(text.find("Compatibility Verdict: failed"), std::string::npos);
}

TEST(ThreeJsStandaloneHostTests, ParsesBenchmarkCompatBudgetAndDevWatchCliFlags)
{
    const std::array<std::string_view, 7> args = {
        "--entry",
        "game.js",
        "--offscreen-bench",
        "--compat-report",
        "reports/compat.json",
        "--frame-budget-ms=16.5",
        "--dev-watch",
    };
    StandaloneHostOptions options{};
    std::string error;
    ASSERT_TRUE(ParseStandaloneHostArgs(args, options, error)) << error;
    EXPECT_EQ(options.BenchmarkMode, HostBenchmarkMode::Offscreen);
    EXPECT_TRUE(options.Headless);
    EXPECT_EQ(options.CompatReportPath, std::filesystem::path("reports/compat.json"));
    EXPECT_NEAR(options.FrameBudgetMs, 16.5, 1e-6);
    EXPECT_TRUE(options.DevWatch);
    EXPECT_TRUE(options.SuspendWhenOccluded);
    EXPECT_TRUE(ValidateStandaloneHostOptions(options, error)) << error;

    const std::array<std::string_view, 3> noSuspendArgs = {"--entry", "game.js", "--no-suspend-when-occluded"};
    ASSERT_TRUE(ParseStandaloneHostArgs(noSuspendArgs, options, error)) << error;
    EXPECT_FALSE(options.SuspendWhenOccluded);

    EXPECT_FALSE(ParseStandaloneHostArgs(
        std::array<std::string_view, 4>{"--entry", "game.js", "--bench", "--window-bench"}, options, error));
    EXPECT_FALSE(ParseStandaloneHostArgs(
        std::array<std::string_view, 4>{"--entry", "game.js", "--frame-budget-ms", "0.2"}, options, error));
    EXPECT_FALSE(ParseStandaloneHostArgs(
        std::array<std::string_view, 4>{"--entry", "game.js", "--compat-report", ""}, options, error));
}

TEST(ThreeJsStandaloneHostTests, FrameBudgetAdaptsScaleAndSppWithHysteresis)
{
    FrameBudgetConfig cfg{};
    cfg.TargetBudgetMs = 16.0;
    cfg.MinScale = 0.5;
    cfg.MaxScale = 1.0;
    cfg.StepDown = 0.1;
    cfg.StepUp = 0.1;
    cfg.CooldownFrames = 4;
    cfg.EmaAlpha = 1.0;
    cfg.MaxSpp = 2;
    StandaloneHostFrameBudget budget(cfg);

    bool scaledDown = false;
    for (int i = 0; i < 6; ++i)
    {
        const auto d = budget.Update(FrameTimingSample{.CpuMs = 20.0, .GpuMs = 21.0, .PresentMs = 2.0});
        if (d.ScaleChanged)
            scaledDown = true;
    }
    EXPECT_TRUE(scaledDown);
    EXPECT_LT(budget.CurrentScale(), 1.0);

    bool recovered = false;
    for (int i = 0; i < 20; ++i)
    {
        const auto d = budget.Update(FrameTimingSample{.CpuMs = 5.0, .GpuMs = 6.0, .PresentMs = 1.0});
        if (d.ScaleChanged && d.RenderScale >= 1.0)
            recovered = true;
    }
    EXPECT_TRUE(recovered);
    EXPECT_DOUBLE_EQ(budget.CurrentScale(), 1.0);
    EXPECT_EQ(budget.CurrentSpp(), 2u);

    // Present-deadline overrun pushes effective frame time over budget and drops SPP first.
    for (int i = 0; i < 6; ++i)
        budget.Update(FrameTimingSample{.CpuMs = 10.0, .GpuMs = 10.0, .PresentMs = 24.0});
    EXPECT_EQ(budget.CurrentSpp(), 1u);
}

TEST(ThreeJsStandaloneHostTests, DevWatcherDebouncesAndIgnoresNodeModules)
{
    ScopedTempDir tmp("dev_watcher");
    const std::filesystem::path appJs = tmp.Path() / "app.js";
    const std::filesystem::path ignoredJs = tmp.Path() / "node_modules" / "pkg" / "index.js";
    const std::filesystem::path ignoredTxt = tmp.Path() / "notes.txt";
    WriteTextFile(appJs, "export const v = 1;\n");
    WriteTextFile(ignoredJs, "export const n = 1;\n");
    WriteTextFile(ignoredTxt, "ignore me\n");

    StandaloneHostDevWatcher watcher(150u);
    watcher.AddWatchRoot(tmp.Path());
    watcher.RefreshBaseline();
    EXPECT_EQ(watcher.TrackedFileCount(), 1u);

    std::vector<std::filesystem::path> changed;
    EXPECT_FALSE(watcher.Poll(100u, changed));

    WriteTextFile(appJs, "export const v = 2;\n");
    std::filesystem::last_write_time(appJs, std::filesystem::last_write_time(appJs) + std::chrono::seconds(2));
    WriteTextFile(ignoredJs, "export const n = 2;\n");
    WriteTextFile(ignoredTxt, "still ignored\n");

    EXPECT_FALSE(watcher.Poll(200u, changed));
    EXPECT_FALSE(watcher.Poll(300u, changed));
    EXPECT_TRUE(watcher.Poll(400u, changed));
    ASSERT_EQ(changed.size(), 1u);
    EXPECT_EQ(changed[0].filename(), "app.js");
}

TEST(ThreeJsStandaloneHostTests, HudBenchmarkSummaryComputesPercentilesAndTimingMeans)
{
    StandaloneHostHud hud({});
    hud.SetRendererInfo(HostRendererMode::WebGpu, "TestGPU");
    hud.RecordSuspendedFrame();
    for (int i = 1; i <= 10; ++i)
    {
        hud.RecordBenchmarkSample(HostBenchmarkSample{
            .FrameMs = static_cast<double>(i * 2),
            .SubmitMs = 1.0,
            .PresentMs = 2.0,
            .GpuWaitMs = 3.0,
            .AcquireAttempts = 1u,
        });
    }
    const HostBenchmarkSummary s = hud.GetBenchmarkSummary();
    EXPECT_EQ(s.FrameCount, 10u);
    EXPECT_EQ(s.SuspendedFrames, 1u);
    EXPECT_EQ(s.TotalAcquireAttempts, 10u);
    EXPECT_NEAR(s.MeanMs, 11.0, 1e-6);
    EXPECT_NEAR(s.P50Ms, 10.0, 1e-6);
    EXPECT_NEAR(s.P95Ms, 20.0, 1e-6);
    EXPECT_NEAR(s.MeanSubmitMs, 1.0, 1e-6);
    EXPECT_NEAR(s.MeanPresentMs, 2.0, 1e-6);
    EXPECT_NEAR(s.MeanGpuWaitMs, 3.0, 1e-6);

    const std::string json = hud.FormatBenchmarkSummaryJson("bench");
    EXPECT_NE(json.find("\"mode\": \"bench\""), std::string::npos);
    EXPECT_NE(json.find("\"suspendedFrames\": 1"), std::string::npos);
}

} // namespace
