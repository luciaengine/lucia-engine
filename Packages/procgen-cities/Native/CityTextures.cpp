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

bool WriteRoadSurface(const std::filesystem::path& path)
{
    constexpr int kSize = 256;
    std::vector<std::uint8_t> pixels(kSize * kSize * 4, 255);
    for (int y = 0; y < kSize; ++y)
    {
        for (int x = 0; x < kSize; ++x)
        {
            const bool edge = (x >= 6 && x <= 9) || (x >= 246 && x <= 249);
            const bool dash = x >= 126 && x <= 129 && y < 112;
            const auto shade = static_cast<std::uint8_t>(edge || dash ? 229 : 65 + ((x * 31 + y * 17) % 6));
            std::fill_n(pixels.data() + (y * kSize + x) * 4, 3, shade);
        }
    }
    return Image::WritePngFile(path, pixels, kSize, kSize);
}
} // namespace GameEngine::ProcgenCities
