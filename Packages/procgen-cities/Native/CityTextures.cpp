#include "CityTextures.h"

#include "Image/Encode.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace GameEngine::ProcgenCities
{
namespace
{
constexpr int kTile = 128;
constexpr int kWidth = 4 * kTile;
constexpr int kHeight = 2 * kTile;

void Paint(std::vector<std::uint8_t>& pixels, int tile, int x, int y, int width, int height, std::uint32_t rgb)
{
    for (int row = y; row < y + height; ++row)
    {
        for (int col = x; col < x + width; ++col)
        {
            const int index = ((tile / 4 * kTile + row) * kWidth + tile % 4 * kTile + col) * 4;
            pixels[index] = static_cast<std::uint8_t>(rgb >> 16);
            pixels[index + 1] = static_cast<std::uint8_t>(rgb >> 8);
            pixels[index + 2] = static_cast<std::uint8_t>(rgb);
        }
    }
}
} // namespace

bool WriteFacadeAtlas(const std::filesystem::path& path)
{
    // Top row contains the exterior plaster, recess, frame and door. The lower row is room scenery.
    std::vector<std::uint8_t> pixels(kWidth * kHeight * 4, 255);
    Paint(pixels, 0, 0, 0, 64, 64, 0x94bbca);
    Paint(pixels, 0, 64, 0, 64, 64, 0xf6e6cd);
    Paint(pixels, 0, 0, 64, 64, 64, 0xcb8967);
    Paint(pixels, 0, 64, 64, 64, 64, 0xd7dedd);
    Paint(pixels, 1, 0, 0, 128, 128, 0x52667a);
    Paint(pixels, 2, 0, 0, 128, 128, 0x192737);
    Paint(pixels, 3, 0, 0, 128, 128, 0x593e32);
    Paint(pixels, 3, 24, 18, 80, 48, 0x233d4d);
    Paint(pixels, 3, 94, 72, 10, 5, 0xe7b869);
    constexpr std::uint32_t kWalls[] = {0xffcf87, 0x547694, 0x29465e, 0xffe6bd};
    for (int room = 0; room < 4; ++room)
    {
        const int tile = room + 4;
        Paint(pixels, tile, 0, 0, 128, 128, kWalls[room]);
        Paint(pixels, tile, 0, 102, 128, 26, 0x233440);
        const int lamp = room % 2 ? 92 : 33;
        Paint(pixels, tile, lamp, 0, 3, 30, 0x263542);
        Paint(pixels, tile, lamp - 12, 27, 27, 11, 0x283641);
        Paint(pixels, tile, lamp - 10, 38, 23, 4, room == 2 ? 0x416178 : 0xfffadc);
        const int shelf = lamp > 60 ? 22 : 78;
        Paint(pixels, tile, shelf, 22, 29, 82, 0x243040);
        for (int y = 28; y < 98; y += 18)
            for (int x = 4; x < 24; x += 5)
                Paint(pixels, tile, shelf + x, y, 4, 12, ((x + y + room) % 3) ? 0x4f7480 : 0xc98d5c);
        Paint(pixels, tile, 21, 82, 83, 27, 0x162638);
        Paint(pixels, tile, 26, 76, 35, 18, 0x345268);
        Paint(pixels, tile, 65, 76, 34, 18, 0x345268);
        for (int x : {0, 110})
            Paint(pixels, tile, x, 0, 18, 128, 0x233c51);
    }
    return Image::WritePngFile(path, pixels, kWidth, kHeight);
}

bool WriteRoadSurface(const std::filesystem::path& path, RoadSurface surface, float wear, std::uint32_t seed)
{
    if (surface >= RoadSurface::Count)
        return false;
    wear = ClampFinite(wear, 0.0f, 1.0f, 0.35f);
    DeterministicRng rng(seed);
    constexpr int kSize = 512;
    std::vector<std::uint8_t> pixels(kSize * kSize * 4, 255);

    // All octaves wrap at four world meters, including the fracture mask.
    std::vector<float> noise(kSize * kSize);
    for (auto& sample : noise)
        sample = rng.Range(-1, 1);
    auto field = [&](int x, int y, int period) {
        const int col = x / period;
        const int row = y / period;
        const int count = kSize / period;
        const float u = static_cast<float>(x % period) / period;
        const float v = static_cast<float>(y % period) / period;
        const auto at = [&](int i, int j) { return noise[(j % count) * kSize + i % count]; };
        const float t = u * u * (3 - 2 * u);
        return std::lerp(std::lerp(at(col, row), at(col + 1, row), t),
                         std::lerp(at(col, row + 1), at(col + 1, row + 1), t), v * v * (3 - 2 * v));
    };
    for (int y = 0; y < kSize; ++y)
    {
        for (int x = 0; x < kSize; ++x)
        {
            const float grain = noise[y * kSize + x];
            const float grit = field(x, y, 4);
            const float stone = field(x, y, 16);
            const float patch = field(x, y, 64);
            const float fracture = std::abs(patch + 0.16f * stone + 0.036f * grit);
            const float crack = std::max(0.0f, 1.0f - fracture * 32.0f) * wear;
            float shade = grain * 12 + grit * 5 + stone * 3 + patch * (4 + 16 * wear) - crack * 55;
            Mathematics::Vector3 base;
            switch (surface)
            {
            case RoadSurface::Race:
                base = {47, 49, 54};
                shade *= 0.65f;
                break;
            case RoadSurface::Asphalt:
                base = {69, 71, 74};
                break;
            case RoadSurface::Worn:
                base = {97, 96, 93};
                shade += 13 * grit + 9 * stone - crack * 45;
                break;
            case RoadSurface::Concrete:
                base = {163, 161, 152};
                shade *= 0.7f;
                if (x % 256 < 2 || y % 256 < 2)
                    shade -= 57;
                break;
            case RoadSurface::Pavers:
            {
                const int offset = (x + (y / 16 % 2) * 16) % kSize;
                base = {151, 100, 79};
                shade += noise[(y / 16) * kSize + offset / 32] * 21;
                if (offset % 32 < 2 || y % 16 < 2)
                    base = {76, 71, 66};
                break;
            }
            case RoadSurface::Gravel:
                base = {134, 125, 108};
                shade += 36 * grit + 12 * grain + (grit > 0.4f ? 18 : -7);
                break;
            case RoadSurface::Dirt:
                base = {147, 104, 67};
                shade += 13 * stone + 9 * patch + (grain > 0.95f ? 28 : 0);
                break;
            case RoadSurface::Count:
                return false;
            }
            auto* pixel = pixels.data() + (y * kSize + x) * 4;
            for (float channel : {base.x, base.y, base.z})
                *pixel++ = static_cast<std::uint8_t>(std::clamp(channel + shade, 0.0f, 255.0f));
        }
    }
    return Image::WritePngFile(path, pixels, kSize, kSize);
}
} // namespace GameEngine::ProcgenCities
