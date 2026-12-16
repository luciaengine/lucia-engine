#include "Engine/Rendering/VirtualMaterial/VirtualMaterialAssetCook.h"

#include "Core/Engine.h"
#include "FileSystem/SharedFileRead.h"
#include "Image/Decode.h"
#include "Image/Resample.h"
#include "ProceduralMaterial/MaterialGraphCompiler.h"
#include "ProceduralMaterial/MaterialGraphEvaluator.h"
#include "ProceduralMaterial/MaterialGraphExporter.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <vector>

namespace GameEngine::Engine::Renderer
{
namespace
{

bool LoadImageRgba8File(const std::filesystem::path& path, const char* label,
                        Image::Image8& outImage, std::string& outError)
{
    ByteBuffer encodedBytes;
    if (!ReadFileBytesShared(path, encodedBytes))
    {
        outError = std::string("Failed to read ") + label + " '" + path.string() + "'";
        return false;
    }

    outImage = Image::Decode8(encodedBytes, path.string(), Image::DecodeChannels::Rgba);
    if (!outImage.Valid || outImage.Width == 0u || outImage.Height == 0u ||
        outImage.Channels != 4u ||
        outImage.Pixels.size() <
            static_cast<size_t>(outImage.Width) * outImage.Height * 4u)
    {
        outError = std::string("Failed to decode RGBA8 ") + label + " from '" + path.string() + "'";
        return false;
    }
    return true;
}

std::vector<uint8_t> MakeSolidRgba8Plane(uint32_t width, uint32_t height, uint8_t r, uint8_t g,
                                         uint8_t b, uint8_t a)
{
    const size_t pixelCount = static_cast<size_t>(width) * height;
    std::vector<uint8_t> plane(pixelCount * 4u);
    for (size_t i = 0; i < pixelCount; ++i)
    {
        const size_t base = i * 4u;
        plane[base + 0u] = r;
        plane[base + 1u] = g;
        plane[base + 2u] = b;
        plane[base + 3u] = a;
    }
    return plane;
}

bool LoadAndMatchOptionalPlane(const std::filesystem::path& path, const char* label,
                                 uint32_t targetWidth, uint32_t targetHeight, uint8_t defR,
                                 uint8_t defG, uint8_t defB, uint8_t defA,
                                 Image::ResampleColorSpace colorSpace,
                                 std::vector<uint8_t>& outRgba8, std::string& outError)
{
    if (path.empty())
    {
        outRgba8 = MakeSolidRgba8Plane(targetWidth, targetHeight, defR, defG, defB, defA);
        return true;
    }

    Image::Image8 decoded;
    if (!LoadImageRgba8File(path, label, decoded, outError))
        return false;

    if (decoded.Width == targetWidth && decoded.Height == targetHeight)
    {
        outRgba8 = std::move(decoded.Pixels);
        return true;
    }

    outRgba8.resize(static_cast<size_t>(targetWidth) * targetHeight * 4u);
    if (!Image::ResampleRgba8(decoded.Pixels, decoded.Width, decoded.Height, outRgba8, targetWidth,
                              targetHeight, colorSpace))
    {
        outError = std::string("Failed to resample ") + label + " from '" + path.string() + "'";
        return false;
    }
    return true;
}

bool WriteBytesAtomic(const std::filesystem::path& outputPath, std::span<const uint8_t> bytes,
                      std::string& outError)
{
    std::error_code ec;
    if (outputPath.has_parent_path())
        std::filesystem::create_directories(outputPath.parent_path(), ec);
    if (ec)
    {
        outError = "Failed to create output directory for '" + outputPath.string() + "': " +
                   ec.message();
        return false;
    }

    std::filesystem::path tempPath = outputPath;
    tempPath += ".tmp";
    {
        std::ofstream out(tempPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open())
        {
            outError = "Failed to open temporary file '" + tempPath.string() + "' for writing";
            return false;
        }
        out.write(reinterpret_cast<const char*>(bytes.data()),
                  static_cast<std::streamsize>(bytes.size()));
        if (!out.good())
        {
            outError = "Failed while writing virtual material bundle '" + tempPath.string() + "'";
            return false;
        }
    }

    std::filesystem::rename(tempPath, outputPath, ec);
    if (ec)
    {
        std::error_code removeEc;
        std::filesystem::remove(outputPath, removeEc);
        ec.clear();
        std::filesystem::rename(tempPath, outputPath, ec);
    }
    if (ec)
    {
        std::error_code removeTempEc;
        std::filesystem::remove(tempPath, removeTempEc);
        outError = "Failed to finalize output file '" + outputPath.string() + "': " + ec.message();
        return false;
    }
    return true;
}

bool CookAndWriteVirtualMaterialBundle(uint32_t bundleId, uint32_t width, uint32_t height,
                                       std::span<const uint8_t> colorRgba8,
                                       std::span<const uint8_t> normalRgba8,
                                       std::span<const uint8_t> ormRgba8,
                                       const std::filesystem::path& outputVmatPath,
                                       PageStreaming::VirtualMaterialEncoding encoding,
                                       PageStreaming::VirtualMaterialWrapMode wrapMode,
                                       bool fallbackToRgba8,
                                       JobSystem::WorkStealingThreadPool* jobPool, bool parallel,
                                       std::string& outError)
{
    if (encoding == PageStreaming::VirtualMaterialEncoding::Bc7Bc5 &&
        !PageStreaming::IsVirtualMaterialBc7Available())
    {
        if (!fallbackToRgba8)
        {
            outError = "BC7/BC5 virtual material encoding requested but BC7 encoder is unavailable";
            return false;
        }
        encoding = PageStreaming::VirtualMaterialEncoding::Rgba8;
    }

    PageStreaming::VirtualMaterialCookInput cookInput{};
    cookInput.BundleId = bundleId;
    cookInput.Width = width;
    cookInput.Height = height;
    cookInput.ColorRgba8 = colorRgba8;
    cookInput.NormalRgba8 = normalRgba8;
    cookInput.OrmRgba8 = ormRgba8;
    cookInput.Encoding = encoding;
    cookInput.WrapMode = wrapMode;
    cookInput.Parallel = parallel;
    cookInput.JobPool =
        jobPool ? jobPool : (parallel ? GameEngine::EngineCore::GetInstance().FindJobSystem() : nullptr);

    PageStreaming::CookedVirtualMaterialBundle cooked{};
    if (!PageStreaming::CookVirtualMaterialBundle(cookInput, cooked, outError))
        return false;

    const std::vector<uint8_t> serialized = PageStreaming::SerializeVirtualMaterialBundle(cooked);
    if (serialized.empty())
    {
        outError = "Failed to serialize cooked virtual material bundle";
        return false;
    }

    return WriteBytesAtomic(outputVmatPath, serialized, outError);
}

} // namespace

bool CookVirtualMaterialBundleFromFiles(const VirtualMaterialFileCookRequest& request,
                                        std::string& outError)
{
    outError.clear();
    if (request.BundleId == 0u)
    {
        outError = "VirtualMaterialFileCookRequest: BundleId must be non-zero";
        return false;
    }
    if (request.AlbedoPath.empty() || request.OutputVmatPath.empty())
    {
        outError = "VirtualMaterialFileCookRequest: AlbedoPath and OutputVmatPath are required";
        return false;
    }

    Image::Image8 albedo;
    if (!LoadImageRgba8File(request.AlbedoPath, "albedo", albedo, outError))
        return false;

    std::vector<uint8_t> normalRgba8;
    if (!LoadAndMatchOptionalPlane(request.NormalPath, "normal", albedo.Width, albedo.Height, 128u,
                                   128u, 255u, 255u, Image::ResampleColorSpace::Linear, normalRgba8,
                                   outError))
    {
        return false;
    }

    std::vector<uint8_t> ormRgba8;
    if (!LoadAndMatchOptionalPlane(request.OrmPath, "orm", albedo.Width, albedo.Height, 255u, 128u,
                                   0u, 255u, Image::ResampleColorSpace::Linear, ormRgba8,
                                   outError))
    {
        return false;
    }

    return CookAndWriteVirtualMaterialBundle(
        request.BundleId, albedo.Width, albedo.Height, albedo.Pixels, normalRgba8, ormRgba8,
        request.OutputVmatPath, request.Encoding, request.WrapMode, request.FallbackToRgba8,
        request.JobPool, request.Parallel, outError);
}

bool CookVirtualMaterialBundleFromProceduralGraph(
    const ProceduralMaterial::CompiledMaterialGraph& graph,
    const VirtualMaterialProceduralCookRequest& request,
    std::string& outError)
{
    outError.clear();
    if (request.BundleId == 0u)
    {
        outError = "VirtualMaterialProceduralCookRequest: BundleId must be non-zero";
        return false;
    }
    if (request.OutputVmatPath.empty())
    {
        outError = "VirtualMaterialProceduralCookRequest: OutputVmatPath is required";
        return false;
    }

    JobSystem::WorkStealingThreadPool* jobPool =
        request.JobPool
            ? request.JobPool
            : (request.Parallel ? GameEngine::EngineCore::GetInstance().FindJobSystem() : nullptr);

    ProceduralMaterial::MaterialEvalOptions evalOpts{};
    evalOpts.ThreadPool = request.Parallel ? jobPool : nullptr;
    evalOpts.SizeOverride = request.SizeOverride;

    ProceduralMaterial::BakedMaterialOutputs baked{};
    if (!ProceduralMaterial::EvaluateMaterialGraph(graph, baked, evalOpts))
    {
        outError = "Failed to evaluate procedural material graph '" + graph.Name + "'";
        return false;
    }

    ProceduralMaterial::PackedVirtualMaterialPlanes planes{};
    if (!ProceduralMaterial::PackBakedMaterialToVirtualPlanes(baked, graph.Material, planes,
                                                              outError))
    {
        return false;
    }

    return CookAndWriteVirtualMaterialBundle(
        request.BundleId, planes.Width, planes.Height, planes.AlbedoSrgbRgba8,
        planes.NormalLinearRgba8, planes.OrmLinearRgba8, request.OutputVmatPath, request.Encoding,
        request.WrapMode, request.FallbackToRgba8, jobPool, request.Parallel, outError);
}

bool CookVirtualMaterialBundleFromProceduralGraphFile(
    const VirtualMaterialProceduralCookRequest& request,
    std::string& outError)
{
    outError.clear();
    std::string jsonText;
    if (!request.GraphJsonPath.empty())
    {
        ByteBuffer rawBytes;
        if (!ReadFileBytesShared(request.GraphJsonPath, rawBytes))
        {
            outError =
                "Failed to read procedural material graph '" + request.GraphJsonPath.string() + "'";
            return false;
        }
        jsonText.assign(reinterpret_cast<const char*>(rawBytes.Data()), rawBytes.Size());
    }
    else
    {
        jsonText = request.GraphJsonText;
    }

    if (jsonText.empty())
    {
        outError =
            "VirtualMaterialProceduralCookRequest: GraphJsonPath or GraphJsonText is required";
        return false;
    }

    ProceduralMaterial::CompiledMaterialGraph compiled{};
    if (!ProceduralMaterial::CompileMaterialGraphJson(jsonText, compiled, outError))
        return false;

    return CookVirtualMaterialBundleFromProceduralGraph(compiled, request, outError);
}

} // namespace GameEngine::Engine::Renderer
