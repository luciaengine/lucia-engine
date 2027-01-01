#include "Vegetation.h"

#include "VegetationPaint.h"
#include "FileSystem/SharedFileRead.h"
#include "Image/Decode.h"
#include "Image/ImageHeader.h"
#include "Image/Resample.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Vector3.h"
#include "Types/ColorUtils.h"
#include "Types/PathUtils.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include <nlohmann/json.hpp>

namespace GameEngine::ProcThreeTree
{
namespace
{

constexpr uint64_t kMaxFileBytes = 64u * 1024u * 1024u;
constexpr uint64_t kMaxPixels = 4096u * 4096u;
constexpr uint32_t kSampleEdge = 512;
constexpr float kPaperDistance = 0.10f * 0.10f;

float DistanceSquared(ColorSRGB a, ColorSRGB b)
{
    return Mathematics::Vector3(a.r - b.r, a.g - b.g, a.b - b.b).LengthSquared();
}

ColorSRGB Sample(const Image::Image8& image, size_t index)
{
    const uint8_t* pixel = image.Pixels.data() + index * 4;
    return ColorSRGB::FromSRGB255(pixel[0], pixel[1], pixel[2], pixel[3]);
}

// A sheet can have light or dark paper. Only discard a color shared by most of its border.
ColorSRGB FindPaper(const Image::Image8& image)
{
    const size_t width = image.Width;
    const size_t height = image.Height;
    const size_t last = width * height - 1;
    const size_t corners[] = {0, width - 1, last - width + 1, last};
    for (size_t corner : corners)
    {
        const ColorSRGB paper = Sample(image, corner);
        if (paper.a < 0.95f)
            continue;
        const auto matches = [&](size_t index) {
            const ColorSRGB color = Sample(image, index);
            return color.a >= 0.95f && DistanceSquared(paper, color) < kPaperDistance;
        };
        size_t count = 0;
        for (size_t x = 0; x < width; ++x)
            count += matches(x) + matches(last - x);
        for (size_t y = 0; y < height; ++y)
            count += matches(y * width) + matches(last - y * width);
        if (count * 3 > (width + height) * 4)
            return paper;
    }
    return {0, 0, 0, 0};
}

struct Swatch
{
    ColorSRGB Sum{};
    float Weight = 0.0f;

    void Add(ColorSRGB color, float weight)
    {
        Sum.r += color.r * weight;
        Sum.g += color.g * weight;
        Sum.b += color.b * weight;
        Weight += weight;
    }

    ColorSRGB Mean() const { return {Sum.r / Weight, Sum.g / Weight, Sum.b / Weight}; }
};

// Select common colors first, then reward separation so small accents survive.
std::vector<uint32_t> Palette(std::vector<Swatch>& bins)
{
    std::erase_if(bins, [](const Swatch& bin) { return bin.Weight == 0.0f; });
    std::vector<ColorSRGB> colors;
    while (colors.size() < kStylePaletteSize)
    {
        float best = 0.0f;
        ColorSRGB selected;
        for (const Swatch& bin : bins)
        {
            const ColorSRGB color = bin.Mean();
            float distance = 3.0f;
            for (const auto& center : colors)
                distance = std::min(distance, DistanceSquared(color, center));
            const float score = distance * std::sqrt(bin.Weight);
            if (score > best)
            {
                best = score;
                selected = color;
            }
        }
        if (best == 0.0f)
            break;
        colors.push_back(selected);
    }

    constexpr size_t kRefinements = 5;
    for (size_t pass = 0; pass < kRefinements; ++pass)
    {
        std::array<Swatch, kStylePaletteSize> groups{};
        for (const Swatch& bin : bins)
        {
            const ColorSRGB color = bin.Mean();
            const auto nearest = std::min_element(colors.begin(), colors.end(), [color](ColorSRGB a, ColorSRGB b) {
                return DistanceSquared(color, a) < DistanceSquared(color, b);
            });
            groups[static_cast<size_t>(nearest - colors.begin())].Add(color, bin.Weight);
        }
        for (size_t i = 0; i < colors.size(); ++i)
            if (groups[i].Weight > 0.0f)
                colors[i] = groups[i].Mean();
    }

    std::vector<uint32_t> result;
    for (const auto& color : colors)
        result.push_back(ColorUtils::PackArgbRounded(color.r, color.g, color.b, 0.0f));
    return result;
}

nlohmann::json Analyze(const Image::Image8& image, ColorSRGB paper)
{
    // One bin per four significant bits of each channel bounds the cost of palette fitting.
    std::vector<Swatch> bins(16 * 16 * 16);
    std::vector<float> above(image.Width, -1.0f);
    double sum = 0, squares = 0, edges = 0;
    uint32_t count = 0, pairs = 0;
    for (uint32_t y = 0; y < image.Height; ++y)
    {
        float left = -1.0f;
        for (uint32_t x = 0; x < image.Width; ++x)
        {
            const size_t index = y * image.Width + x;
            const auto color = Sample(image, index);
            if (color.a < 0.5f || (paper.a > 0 && DistanceSquared(paper, color) < kPaperDistance))
            {
                left = above[x] = -1.0f;
                continue;
            }

            const auto* pixel = image.Pixels.data() + index * 4;
            const size_t bin = ((pixel[0] >> 4) << 8) | ((pixel[1] >> 4) << 4) | (pixel[2] >> 4);
            bins[bin].Add(color, color.a);

            // Value gradients at the same sample scale separate broad washes from fine strokes.
            const float value = std::max({color.r, color.g, color.b});
            sum += value;
            squares += value * value;
            ++count;
            for (float neighbor : {left, above[x]})
            {
                if (neighbor >= 0)
                {
                    edges += std::abs(value - neighbor);
                    ++pairs;
                }
            }
            left = above[x] = value;
        }
    }
    if (count == 0)
        return nullptr;
    const double mean = sum / count;
    const double deviation = std::sqrt(std::max(0.0, squares / count - mean * mean));
    const double detail = edges / (std::max(1u, pairs) * std::max(0.08, deviation));
    return {{"palette", Palette(bins)}, {"contrast", Math::Clamp01(deviation * 3.2)},
            {"detail", Math::Clamp01(detail * 1.8)}};
}

} // namespace

bool ApplyStyleReference(const std::filesystem::path& path, std::string& recipeJson, std::string& outError)
{
    outError.clear();
    auto recipe = nlohmann::json::parse(recipeJson, nullptr, false);
    if (!recipe.is_object())
    {
        outError = "Choose a vegetation recipe before applying a reference.";
        return false;
    }

    ByteBuffer bytes;
    if (!ReadFileBytesShared(path, bytes, kMaxFileBytes))
    {
        outError = "Choose a readable PNG or JPEG up to 64 MiB.";
        return false;
    }
    const auto format = Image::ReadImageFileFormat(bytes);
    if (format != Image::ImageFileFormat::Png && format != Image::ImageFileFormat::Jpeg)
    {
        outError = "Choose a PNG or JPEG reference image.";
        return false;
    }
    const auto header = Image::ReadImageHeader(bytes);
    if (!header.Valid || !header.WithinDecoderLimits ||
        static_cast<uint64_t>(header.Width) * header.Height > kMaxPixels)
    {
        outError = "Choose a valid reference image with at most 16,777,216 pixels.";
        return false;
    }
    const auto name = PathToUtf8(path.filename());
    auto image = Image::Decode8(bytes, name, Image::DecodeChannels::Rgba);
    if (std::max(image.Width, image.Height) > kSampleEdge)
        image = Image::ResampleToLongEdge(image.Pixels, image.Width, image.Height, kSampleEdge,
                                          Image::ResampleColorSpace::Srgb);
    if (!image.Valid)
    {
        outError = "Could not decode the reference. Re-export it as a PNG or JPEG.";
        return false;
    }

    const auto paper = FindPaper(image);
    auto style = Analyze(image, paper);
    if (style.is_null() && paper.a > 0)
        style = Analyze(image, {0, 0, 0, 0});
    if (style.is_null())
    {
        outError = "Choose a reference with visible, opaque colors.";
        return false;
    }
    style["name"] = name;
    recipe["style"] = std::move(style);
    recipeJson = recipe.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    return true;
}

} // namespace GameEngine::ProcThreeTree
