#include "Vegetation.h"

#include "MaterialStudy.h"
#include "PlantIllustration.h"
#include "VegetationPaint.h"
#include "Image/Encode.h"
#include "Image/Resample.h"

#include <algorithm>
#include <cmath>

#include <nlohmann/json.hpp>

namespace GameEngine::ProcThreeTree
{
namespace
{
using Json = nlohmann::json;

bool RenderSpecimen(Json recipe, int resolution, bool pixel,
                    GeneratedMip& image, std::string& error)
{
    recipe["output"] = "model";
    GenerationOptions options;
    options.GenerateColliders = false;
    options.GenerateLODs = false;
    options.GenerateMaps = false;
    GeneratedAsset asset;
    if (!GrowVegetation(recipe, options, asset, error))
        return false;
    PlantIllustration illustration(asset, resolution, pixel, recipe["specimen"].get<int>());
    GeneratedTextureSet surfaces;
    VegetationPaint(recipe).Generate(surfaces, pixel, &asset);
    illustration.PaintLayers(asset, surfaces.Albedo);
    image = illustration.Composite();
    return true;
}

void Contact(GeneratedMip& paper, const GeneratedMip& image, int center, int bottom, int w, int h, bool pixel)
{
    int left = w, right = 0;
    for (uint32_t y = image.Height * 85 / 100; y < image.Height; ++y)
        for (uint32_t x = 0; x < image.Width; ++x)
            if (image.Data[(y * image.Width + x) * 4 + 3] != 0)
            {
                const int projected = int(x * w / image.Width);
                left = std::min(left, projected);
                right = std::max(right, projected);
            }
    const float radius = std::max(0.23f * w, (right - left) * 0.63f);
    const int foot = center + (left + right - w) / 2;
    const int baseline = bottom - std::max(1, h / 60);
    for (int y = -10; y <= 10; ++y)
    {
        for (int x = -int(radius); x <= radius; ++x)
        {
            if (foot + x < 0 || foot + x >= int(paper.Width))
                continue;
            const float dx = x / radius;
            const float dy = y / 9.0f;
            float opacity = std::max(0.0f, 1 - dx * dx - dy * dy);
            opacity = opacity * opacity * 0.29f;
            if (pixel)
                opacity = std::round(opacity * 9) / 9;
            auto* p = &paper.Data[((baseline + y) * paper.Width + foot + x) * 4];
            p[0] = uint8_t(std::lerp(float(p[0]), 87.0f, opacity));
            p[1] = uint8_t(std::lerp(float(p[1]), 49.0f, opacity));
            p[2] = uint8_t(std::lerp(float(p[2]), 60.0f, opacity));
        }
    }
}

void Place(GeneratedMip& paper, const GeneratedMip& image, int center, int bottom, int width, int height, bool pixel, bool grounded = false)
{
    const float scale = std::min(float(width) / image.Width, float(height) / image.Height);
    const auto w = std::max(1u, uint32_t(image.Width * scale));
    const auto h = std::max(1u, uint32_t(image.Height * scale));
    if (grounded)
        Contact(paper, image, center, bottom, w, h, pixel);
    std::vector<uint8_t> filtered;
    if (!pixel)
    {
        filtered.resize(w * h * 4);
        Image::ResampleRgba8(image.Data, image.Width, image.Height, filtered, w, h, Image::ResampleColorSpace::Srgb);
    }
    for (uint32_t y = 0; y < h; ++y)
    {
        for (uint32_t x = 0; x < w; ++x)
        {
            const size_t source = ((y * image.Height / h) * image.Width + x * image.Width / w) * 4;
            const auto* rgb = pixel ? &image.Data[source] : &filtered[(y * w + x) * 4];
            auto* paperColor = &paper.Data[((bottom - h + y) * paper.Width + center - w / 2 + x) * 4];
            for (int c = 0; c < 3; ++c)
                paperColor[c] = uint8_t(std::lerp(float(paperColor[c]), float(rgb[c]), rgb[3] / 255.0f));
        }
    }
}

// A tall, leaning crown can overhang the next column. Compare the
// occupied edge of each scanline in paper coordinates before expanding it.
int Overhang(const GeneratedMip& image, const GeneratedMip& neighbor, int width, int height,
             int nextWidth, int nextHeight)
{
    const auto edges = [](const GeneratedMip& source, bool right) {
        std::vector<int> result(source.Height);
        for (uint32_t y = 0; y < source.Height; ++y)
            for (uint32_t i = 0; i < source.Width; ++i)
            {
                const uint32_t x = right ? source.Width - i - 1 : i;
                if (source.Data[(y * source.Width + x) * 4 + 3] > 4)
                {
                    result[y] = right ? int(x + 1) : int(source.Width - x);
                    break;
                }
            }
        return result;
    };
    const auto right = edges(image, true);
    const auto left = edges(neighbor, false);
    const float nextScale = std::min(float(nextWidth) / neighbor.Width, float(nextHeight) / neighbor.Height);
    const float limit = width + (nextWidth + nextScale * neighbor.Width) * 0.5f;
    const int maximum = std::min(width + nextWidth, int(height * float(image.Width) / image.Height));
    for (int extra = maximum - width; extra > 0; extra -= 2)
    {
        const float scale = float(width + extra) / image.Width;
        bool fits = true;
        for (int y = 1; y <= std::min(image.Height * scale, neighbor.Height * nextScale); ++y)
        {
            const int a = std::max(0, int(image.Height - y / scale));
            const int b = std::max(0, int(neighbor.Height - y / nextScale));
            if (right[a] && left[b] && right[a] * scale + left[b] * nextScale > limit)
            {
                fits = false;
                break;
            }
        }
        if (fits)
            return extra;
    }
    return 0;
}

bool WriteImage(const GeneratedMip& image, const std::filesystem::path& path, std::string& error)
{
    if (Image::WritePngFile(path, image.Data, image.Width, image.Height))
        return true;
    error = "Could not write the vegetation PNG. Choose a writable folder.";
    return false;
}
}

bool ExportVegetationTexture(std::string_view recipe, int surface, int channel,
                             const std::filesystem::path& path, std::string& error)
{
    if (surface < -1 || surface > static_cast<int>(Paint::Snow) || channel < 0 || channel > 3)
    {
        error = "Choose a material and texture channel.";
        return false;
    }
    std::string resolved;
    if (!ResolveVegetation(recipe, resolved, error))
        return false;
    const auto j = Json::parse(resolved);
    GeneratedTextureSet surfaces;
    VegetationPaint(j).Generate(surfaces, j["output"] == "pixel");
    const GeneratedTexture* maps[] = {&surfaces.Albedo, &surfaces.Normal, &surfaces.Orm, &surfaces.Scatter};
    const auto& image = maps[channel]->Mips.front();
    if (surface == -1)
        return WriteImage(image, path, error);
    const uint32_t size = image.Width / 4;
    const uint32_t left = (surface % 4) * size;
    const uint32_t top = (surface / 4) * size;
    GeneratedMip tile{size, size, std::vector<uint8_t>(size * size * 4)};
    for (uint32_t row = 0; row < size; ++row)
        std::copy_n(image.Data.data() + ((row + top) * image.Width + left) * 4, size * 4,
                    tile.Data.data() + row * size * 4);
    return WriteImage(tile, path, error);
}

bool ExportVegetationThumbnail(std::string_view recipe, const std::filesystem::path& path, std::string& error)
{
    std::string resolved;
    if (!ResolveVegetation(recipe, resolved, error))
        return false;
    const auto j = Json::parse(resolved);
    const bool pixel = j["output"] == "pixel";
    GeneratedMip image;
    return RenderSpecimen(j, pixel ? j["pixels"].get<int>() : 320, pixel, image, error)
           && WriteImage(image, path, error);
}

bool ExportVegetationSheet(std::string_view recipe, const std::filesystem::path& path, std::string& error)
{
    std::string resolved;
    if (!ResolveVegetation(recipe, resolved, error))
        return false;
    auto j = Json::parse(resolved);
    const int habitat = SpecimenHabitat(j["specimen"].get<int>());
    const bool pixel = j["output"] == "pixel";
    const int resolution = pixel ? j["pixels"].get<int>() : 768;
    GeneratedMip paper{1536,1024,std::vector<uint8_t>(1536 * 1024 * 4)};
    for (size_t i = 0; i < paper.Data.size(); i += 4)
    {
        paper.Data[i] = 255;
        paper.Data[i + 1] = 244;
        paper.Data[i + 2] = 226;
        paper.Data[i + 3] = 255;
    }

    std::array<GeneratedMip, 9> images;
    for (int slot = 0; slot < static_cast<int>(images.size()); ++slot)
    {
        j["specimen"] = SpecimenIndex(habitat, slot);
        if (!RenderSpecimen(j, resolution, pixel, images[slot], error))
            return false;
    }
    // Scale each lineup together to retain the measured hierarchy of the four crowns
    // and the independent, enlarged scale of the five ground studies.
    // Respect each sheet's ground line while keeping a gap between the two rows.
    constexpr int kGroundLift[kHabitatCount] = {0, 27, 14, 29, 10, 25, 8, 17, 30, 7, 18};
    const int lift = kGroundLift[habitat];
    for (int first : {0, 4})
    {
        const int end = first == 0 ? 4 : 9;
        float budget = 0;
        for (int slot = first; slot < end; ++slot)
            budget += ConceptFor(SpecimenIndex(habitat, slot)).Width;
        float left = 5;
        for (int slot = first; slot < end; ++slot)
        {
            const auto rule = ConceptFor(SpecimenIndex(habitat, slot));
            const float span = rule.Width * 1526 / budget;
            const int height = std::min(rule.Height, first == 0 ? 454 - lift : 298);
            const int baseline = (first == 0 ? 465 : 766) - lift;
            int extra = 0;
            if (habitat == 5 && slot == 1)
            {
                const auto next = ConceptFor(SpecimenIndex(habitat, slot + 1));
                extra = Overhang(images[slot], images[slot + 1], int(span) - 5, height,
                                 int(next.Width * 1526 / budget) - 5, std::min(next.Height, 454 - lift));
            }
            Place(paper, images[slot], int(left + (span + extra) * 0.5f), baseline, int(span) - 5 + extra, height, pixel, true);
            left += span;
        }
    }
    for (int i = 0; i < 6; ++i)
    {
        Place(paper, PaintStudy(j, i, pixel), 128 + i * 256, 1020, 246, 246, pixel);
    }
    if (pixel)
    {
        // Sample at the center of each cell on a single page-wide grid.
        // Include contact shadows and the six material studies in that grid.
        const uint32_t cell = resolution <= 48 ? 8 : resolution <= 96 ? 4 : resolution <= 192 ? 2 : 1;
        for (uint32_t y = 0; y < paper.Height; y += cell)
            for (uint32_t x = 0; x < paper.Width; x += cell)
            {
                const auto center = ((y + cell / 2) * paper.Width + x + cell / 2) * 4;
                const auto* rgb = paper.Data.data() + center;
                for (uint32_t j = y; j < y + cell; ++j)
                    for (uint32_t i = x; i < x + cell; ++i)
                    {
                        const auto dst = (j * paper.Width + i) * 4;
                        if (dst != center)
                            std::copy_n(rgb, 4, paper.Data.data() + dst);
                    }
            }
    }
    return WriteImage(paper, path, error);
}
}
