#include "AssetBakerExporter.h"

#include "AssetBakers.h"
#include "Image/Encode.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <limits>

namespace GameEngine::AssetBakers
{
namespace
{

void SetError(std::string* outError, const std::string& message)
{
    if (outError)
        *outError = message;
}

std::uint8_t LinearFloatToByte(float v)
{
    const float clamped = std::clamp(std::isfinite(v) ? v : 0.0f, 0.0f, 1.0f);
    return static_cast<std::uint8_t>(std::clamp(static_cast<int>(clamped * 255.0f + 0.5f), 0, 255));
}

bool ImageBufferToRgba8(const ImageBuffer& image, std::vector<std::uint8_t>& outRgba)
{
    if (!image.IsValid())
        return false;
    const std::size_t pixelCount = static_cast<std::size_t>(image.Width) * static_cast<std::size_t>(image.Height);
    if (image.Pixels.size() != pixelCount)
        return false;
    outRgba.resize(pixelCount * 4u);
    for (std::size_t i = 0; i < pixelCount; ++i)
    {
        const ColorLinear& c = image.Pixels[i];
        outRgba[i * 4u + 0u] = LinearFloatToByte(c.r);
        outRgba[i * 4u + 1u] = LinearFloatToByte(c.g);
        outRgba[i * 4u + 2u] = LinearFloatToByte(c.b);
        outRgba[i * 4u + 3u] = LinearFloatToByte(c.a);
    }
    return true;
}

} // namespace

bool ExportBakedRgbaToPng(const std::filesystem::path& outputPath,
                          std::uint32_t width,
                          std::uint32_t height,
                          const std::vector<std::uint8_t>& rgbaPixels,
                          std::string* outError)
{
    if (outputPath.empty())
    {
        SetError(outError, "Output PNG path is empty.");
        return false;
    }
    if (width == 0u || height == 0u)
    {
        SetError(outError, "PNG dimensions must be non-zero.");
        return false;
    }

    const std::size_t maxPixels = std::numeric_limits<std::size_t>::max() / 4u;
    if (static_cast<std::size_t>(width) > maxPixels / static_cast<std::size_t>(height))
    {
        SetError(outError, "PNG buffer dimensions overflow.");
        return false;
    }

    const std::size_t expectedBytes =
        static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u;
    if (rgbaPixels.size() != expectedBytes)
    {
        SetError(outError, "RGBA8 buffer size does not match width * height * 4.");
        return false;
    }

    const std::vector<std::uint8_t> pngBytes = Image::EncodePng(rgbaPixels, width, height);
    if (pngBytes.empty())
    {
        SetError(outError, "Image::EncodePng failed for " + outputPath.string());
        return false;
    }

    const std::filesystem::path parent = outputPath.parent_path();
    if (!parent.empty())
    {
        std::error_code ec;
        std::filesystem::create_directories(parent, ec);
        if (ec)
        {
            SetError(outError, "Failed to create directory " + parent.string() + ": " + ec.message());
            return false;
        }
    }

    std::ofstream out(outputPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
    {
        SetError(outError, "Failed to open PNG output file: " + outputPath.string());
        return false;
    }
    out.write(reinterpret_cast<const char*>(pngBytes.data()), static_cast<std::streamsize>(pngBytes.size()));
    out.close();
    if (out.fail())
    {
        SetError(outError, "Failed to write PNG output file: " + outputPath.string());
        return false;
    }
    return true;
}

bool ExportSampleBakeSetToDirectory(const std::filesystem::path& dir,
                                    const std::string& baseName,
                                    std::uint32_t resolution,
                                    std::vector<std::filesystem::path>* outFiles,
                                    std::string* outError)
{
    if (dir.empty())
    {
        SetError(outError, "Output directory is empty.");
        return false;
    }
    if (resolution == 0u)
    {
        SetError(outError, "Bake resolution must be non-zero.");
        return false;
    }

    const std::string prefix = baseName.empty() ? "sample" : baseName;
    const std::uint32_t clampedRes = std::clamp(resolution, 4u, 2048u);

    MeshBakeParams params;
    params.AtlasWidth = clampedRes;
    params.AtlasHeight = clampedRes;
    params.AoSamples = 16u;
    params.GutterPixels = 2u;
    params.BakeAo = true;
    params.BakeCurvature = true;
    params.BakeEmission = false;
    params.BakeAlbedo = false;

    const MeshData mesh = MakeCreaseCornerMesh();
    const MeshBakeResult baked = BakeMeshTextures(mesh, params);

    std::vector<std::uint8_t> aoRgba;
    if (!ImageBufferToRgba8(baked.AmbientOcclusion, aoRgba))
    {
        SetError(outError, "Baked ambient occlusion buffer is invalid.");
        return false;
    }

    std::vector<std::uint8_t> curvatureRgba;
    if (!ImageBufferToRgba8(baked.Curvature, curvatureRgba))
    {
        SetError(outError, "Baked curvature buffer is invalid.");
        return false;
    }

    const std::filesystem::path aoPath = dir / (prefix + "_ao.png");
    if (!ExportBakedRgbaToPng(aoPath, baked.AmbientOcclusion.Width, baked.AmbientOcclusion.Height, aoRgba, outError))
        return false;

    const std::filesystem::path curvaturePath = dir / (prefix + "_curvature.png");
    if (!ExportBakedRgbaToPng(curvaturePath, baked.Curvature.Width, baked.Curvature.Height, curvatureRgba, outError))
        return false;

    if (outFiles)
    {
        outFiles->push_back(aoPath);
        outFiles->push_back(curvaturePath);
    }
    return true;
}

} // namespace GameEngine::AssetBakers
