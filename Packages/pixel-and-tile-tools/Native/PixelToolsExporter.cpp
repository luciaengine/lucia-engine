#include "PixelToolsExporter.h"

#include "Image/Encode.h"

#include <fstream>
#include <limits>

namespace GameEngine::PixelAndTileTools
{
namespace
{

void SetError(std::string* outError, const std::string& message)
{
    if (outError)
        *outError = message;
}

bool ValidateExtentBytes(std::uint32_t width, std::uint32_t height, std::size_t& outBytes)
{
    if (width == 0u || height == 0u)
        return false;
    const std::size_t maxPixels = std::numeric_limits<std::size_t>::max() / 4u;
    if (static_cast<std::size_t>(width) > maxPixels / static_cast<std::size_t>(height))
        return false;
    outBytes = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u;
    return true;
}

void BlitScaledFrame(const PixelCanvas& canvas,
                     std::size_t frameIndex,
                     std::uint32_t scale,
                     std::uint32_t dstOffsetX,
                     std::uint32_t dstWidth,
                     std::vector<std::uint8_t>& dstRgba)
{
    const std::uint32_t frameW = static_cast<std::uint32_t>(canvas.Width());
    const std::uint32_t frameH = static_cast<std::uint32_t>(canvas.Height());
    for (std::uint32_t y = 0u; y < frameH; ++y)
    {
        for (std::uint32_t x = 0u; x < frameW; ++x)
        {
            const Rgba8 px = canvas.ResolvePixelRgba(frameIndex, static_cast<int>(x), static_cast<int>(y));
            const std::uint32_t baseDstX = dstOffsetX + x * scale;
            const std::uint32_t baseDstY = y * scale;
            for (std::uint32_t sy = 0u; sy < scale; ++sy)
            {
                const std::size_t rowOffset = static_cast<std::size_t>(baseDstY + sy) * static_cast<std::size_t>(dstWidth);
                for (std::uint32_t sx = 0u; sx < scale; ++sx)
                {
                    const std::size_t dst = (rowOffset + static_cast<std::size_t>(baseDstX + sx)) * 4u;
                    dstRgba[dst + 0u] = px.R;
                    dstRgba[dst + 1u] = px.G;
                    dstRgba[dst + 2u] = px.B;
                    dstRgba[dst + 3u] = px.A;
                }
            }
        }
    }
}

} // namespace

bool ExportPixelRgbaToPng(const std::filesystem::path& outputPath,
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

    std::size_t expectedBytes = 0u;
    if (!ValidateExtentBytes(width, height, expectedBytes))
    {
        SetError(outError, "PNG dimensions are zero or overflow.");
        return false;
    }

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

bool ExportCanvasSpriteSheetToPng(const PixelCanvas& canvas,
                                  const std::filesystem::path& outputPath,
                                  std::uint32_t scale,
                                  std::uint32_t* outWidth,
                                  std::uint32_t* outHeight,
                                  std::string* outError)
{
    if (canvas.Width() <= 0 || canvas.Height() <= 0 || canvas.FrameCount() == 0u)
    {
        SetError(outError, "Pixel canvas is empty.");
        return false;
    }
    if (scale == 0u)
    {
        SetError(outError, "Export scale must be at least 1.");
        return false;
    }

    const std::uint64_t frameW = static_cast<std::uint64_t>(canvas.Width());
    const std::uint64_t frameH = static_cast<std::uint64_t>(canvas.Height());
    const std::uint64_t scaledFrameW = frameW * static_cast<std::uint64_t>(scale);
    const std::uint64_t sheetW64 = scaledFrameW * static_cast<std::uint64_t>(canvas.FrameCount());
    const std::uint64_t sheetH64 = frameH * static_cast<std::uint64_t>(scale);
    if (sheetW64 > std::numeric_limits<std::uint32_t>::max() ||
        sheetH64 > std::numeric_limits<std::uint32_t>::max())
    {
        SetError(outError, "Scaled sprite sheet dimensions exceed uint32_t range.");
        return false;
    }

    const std::uint32_t sheetW = static_cast<std::uint32_t>(sheetW64);
    const std::uint32_t sheetH = static_cast<std::uint32_t>(sheetH64);
    std::size_t totalBytes = 0u;
    if (!ValidateExtentBytes(sheetW, sheetH, totalBytes))
    {
        SetError(outError, "Scaled sprite sheet buffer size overflows.");
        return false;
    }

    std::vector<std::uint8_t> rgba(totalBytes, 0u);
    const std::uint32_t frameStrideX = static_cast<std::uint32_t>(scaledFrameW);
    for (std::size_t f = 0u; f < canvas.FrameCount(); ++f)
        BlitScaledFrame(canvas, f, scale, static_cast<std::uint32_t>(f) * frameStrideX, sheetW, rgba);

    if (!ExportPixelRgbaToPng(outputPath, sheetW, sheetH, rgba, outError))
        return false;

    if (outWidth)
        *outWidth = sheetW;
    if (outHeight)
        *outHeight = sheetH;
    return true;
}

bool ExportCanvasFrameToPng(const PixelCanvas& canvas,
                            std::size_t frameIndex,
                            const std::filesystem::path& outputPath,
                            std::uint32_t scale,
                            std::uint32_t* outWidth,
                            std::uint32_t* outHeight,
                            std::string* outError)
{
    if (canvas.Width() <= 0 || canvas.Height() <= 0 || frameIndex >= canvas.FrameCount())
    {
        SetError(outError, "Invalid canvas dimensions or frame index.");
        return false;
    }
    if (scale == 0u)
    {
        SetError(outError, "Export scale must be at least 1.");
        return false;
    }

    const std::uint64_t width64 = static_cast<std::uint64_t>(canvas.Width()) * static_cast<std::uint64_t>(scale);
    const std::uint64_t height64 = static_cast<std::uint64_t>(canvas.Height()) * static_cast<std::uint64_t>(scale);
    if (width64 > std::numeric_limits<std::uint32_t>::max() ||
        height64 > std::numeric_limits<std::uint32_t>::max())
    {
        SetError(outError, "Scaled frame dimensions exceed uint32_t range.");
        return false;
    }

    const std::uint32_t width = static_cast<std::uint32_t>(width64);
    const std::uint32_t height = static_cast<std::uint32_t>(height64);
    std::size_t totalBytes = 0u;
    if (!ValidateExtentBytes(width, height, totalBytes))
    {
        SetError(outError, "Scaled frame buffer size overflows.");
        return false;
    }

    std::vector<std::uint8_t> rgba(totalBytes, 0u);
    BlitScaledFrame(canvas, frameIndex, scale, 0u, width, rgba);

    if (!ExportPixelRgbaToPng(outputPath, width, height, rgba, outError))
        return false;

    if (outWidth)
        *outWidth = width;
    if (outHeight)
        *outHeight = height;
    return true;
}

} // namespace GameEngine::PixelAndTileTools
