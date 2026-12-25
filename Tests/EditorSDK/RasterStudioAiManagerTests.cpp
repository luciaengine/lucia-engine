#include "RasterStudioAiManager.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <string>

namespace rs = GameEngine::RasterStudio;

namespace
{

struct ScopedTempDir
{
    std::filesystem::path Path;

    explicit ScopedTempDir(const std::string& name)
        : Path(std::filesystem::temp_directory_path() / ("lucia_rs_ai_test_" + name))
    {
        std::error_code ec;
        std::filesystem::remove_all(Path, ec);
        std::filesystem::create_directories(Path, ec);
    }

    ~ScopedTempDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(Path, ec);
    }
};

void WriteFile(const std::filesystem::path& path, const std::string& content)
{
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

std::string ReadFile(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

} // namespace

TEST(RasterStudioAiManager, ValidatesHuggingFaceModelUrls)
{
    std::string error;
    EXPECT_TRUE(rs::ValidateHuggingFaceModelUrl(
        "https://huggingface.co/viliusl/minipaint-models/resolve/main/model_quantized.onnx", error));
    EXPECT_TRUE(rs::ValidateHuggingFaceModelUrl(
        "https://hf.co/org/repo/resolve/main/custom.onnx?download=true", error));

    EXPECT_FALSE(rs::ValidateHuggingFaceModelUrl("", error));
    EXPECT_FALSE(rs::ValidateHuggingFaceModelUrl(
        "http://huggingface.co/org/repo/resolve/main/model.onnx", error));
    EXPECT_FALSE(rs::ValidateHuggingFaceModelUrl(
        "https://example.com/model.onnx", error));
    EXPECT_FALSE(rs::ValidateHuggingFaceModelUrl(
        "https://huggingface.co/org/repo/resolve/main/model.bin", error));
    EXPECT_FALSE(rs::ValidateHuggingFaceModelUrl(
        "https://huggingface.co/org/repo/resolve/main/model name.onnx", error));
    EXPECT_FALSE(rs::ValidateHuggingFaceModelUrl(
        "https://huggingface.co/onlyonepart.onnx", error));
}

TEST(RasterStudioAiManager, ComputesSha256Hex)
{
    EXPECT_EQ(rs::ComputeSha256Hex("abc"),
              "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

TEST(RasterStudioAiManager, SyncPreservesDownloadedModelsAndRuntimeWasm)
{
    ScopedTempDir tmp("sync");
    const auto src = tmp.Path / "src";
    const auto dst = tmp.Path / "dst";

    WriteFile(src / "index.html", "<html>new</html>");
    WriteFile(src / "dist" / "bundle.js", "new-bundle");

    // Pre-populate downloaded AI runtime and model in dst.
    WriteFile(dst / "index.html", "<html>old</html>");
    WriteFile(dst / rs::kOnnxRuntimeWasmRelativePath, "fake-wasm-bytes");
    WriteFile(dst / rs::kBackgroundModelRelativePath, "fake-onnx-model");

    std::string error;
    ASSERT_TRUE(rs::SyncRuntimeWebApp(src, dst, error)) << error;
    EXPECT_EQ(ReadFile(dst / "index.html"), "<html>new</html>");
    EXPECT_EQ(ReadFile(dst / "dist" / "bundle.js"), "new-bundle");
    EXPECT_EQ(ReadFile(dst / rs::kOnnxRuntimeWasmRelativePath), "fake-wasm-bytes");
    EXPECT_EQ(ReadFile(dst / rs::kBackgroundModelRelativePath), "fake-onnx-model");
    EXPECT_TRUE(std::filesystem::is_regular_file(dst / rs::kAiModelsManifestRelativePath));
}

TEST(RasterStudioAiManager, WritesOfflineManifestAndRemovesModels)
{
    ScopedTempDir tmp("manifest");
    const auto dir = tmp.Path / "runtime";

    WriteFile(dir / rs::kOnnxRuntimeWasmRelativePath, "wasm");
    WriteFile(dir / rs::kBackgroundModelRelativePath, "abc");

    ASSERT_TRUE(rs::WriteAiModelsManifest(dir, "IS-Net (Hugging Face)"));
    const auto manifestJson = nlohmann::json::parse(ReadFile(dir / rs::kAiModelsManifestRelativePath));
    EXPECT_TRUE(manifestJson.at("runtimeInstalled").get<bool>());
    ASSERT_TRUE(manifestJson.contains("background"));
    EXPECT_EQ(manifestJson.at("background").at("url").get<std::string>(), rs::kBackgroundModelRelativePath);
    EXPECT_EQ(manifestJson.at("background").at("size").get<std::uint64_t>(), 3ULL);
    EXPECT_EQ(manifestJson.at("background").at("sha256").get<std::string>(),
              "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    EXPECT_TRUE(manifestJson.at("background").at("host").is_null());
    EXPECT_FALSE(manifestJson.contains("inpaint"));

    const auto status = rs::InspectInstalledModels(dir);
    EXPECT_TRUE(status.RuntimeInstalled);
    EXPECT_TRUE(status.BackgroundInstalled);
    EXPECT_FALSE(status.InpaintInstalled);

    std::string error;
    ASSERT_TRUE(rs::RemoveDownloadedModels(dir, error)) << error;
    const auto cleared = rs::InspectInstalledModels(dir);
    EXPECT_FALSE(cleared.RuntimeInstalled);
    EXPECT_FALSE(cleared.BackgroundInstalled);
    const auto emptyManifest = nlohmann::json::parse(ReadFile(dir / rs::kAiModelsManifestRelativePath));
    EXPECT_FALSE(emptyManifest.at("runtimeInstalled").get<bool>());
    EXPECT_FALSE(emptyManifest.contains("background"));
}
