#include "Sprite2D/PixelArt/PaletteAsset.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>

namespace GameEngine::Sprite2D::PixelArt
{
namespace
{

constexpr std::array<float32, 16> kBayer4x4 = {
    0.0f / 16.0f, 8.0f / 16.0f, 2.0f / 16.0f, 10.0f / 16.0f,
    12.0f / 16.0f, 4.0f / 16.0f, 14.0f / 16.0f, 6.0f / 16.0f,
    3.0f / 16.0f, 11.0f / 16.0f, 1.0f / 16.0f, 9.0f / 16.0f,
    15.0f / 16.0f, 7.0f / 16.0f, 13.0f / 16.0f, 5.0f / 16.0f,
};

std::string Trim(std::string_view sv)
{
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front())))
        sv.remove_prefix(1);
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back())))
        sv.remove_suffix(1);
    return std::string(sv);
}

bool ParseHexColor(std::string_view token, PaletteColor& out)
{
    std::string s = Trim(token);
    if (!s.empty() && s[0] == '#')
        s.erase(s.begin());
    if (s.size() != 6 && s.size() != 8)
        return false;
    for (char c : s)
    {
        if (!std::isxdigit(static_cast<unsigned char>(c)))
            return false;
    }
    const auto parseByte = [&](size_t off) {
        return static_cast<uint8>(std::stoul(s.substr(off, 2), nullptr, 16));
    };
    out.R = parseByte(0);
    out.G = parseByte(2);
    out.B = parseByte(4);
    out.A = (s.size() == 8) ? parseByte(6) : 255;
    return true;
}

} // namespace

bool PaletteAsset::ParseGpl(std::string_view text, PaletteAsset& outPalette)
{
    std::istringstream iss{std::string(text)};
    std::string line;
    PaletteAsset pal{};
    bool sawHeader = false;

    while (std::getline(iss, line))
    {
        const std::string t = Trim(line);
        if (t.empty() || t[0] == '#')
            continue;
        if (!sawHeader)
        {
            if (t.rfind("GIMP Palette", 0) == 0)
            {
                sawHeader = true;
                continue;
            }
            return false;
        }
        if (t.rfind("Name:", 0) == 0)
        {
            pal.Name = Trim(std::string_view(t).substr(5));
            continue;
        }
        if (t.rfind("Columns:", 0) == 0)
            continue;

        std::istringstream ls(t);
        int32 r = 0, g = 0, b = 0;
        if (ls >> r >> g >> b)
        {
            pal.Colors.push_back(PaletteColor{
                static_cast<uint8>(std::clamp(r, 0, 255)),
                static_cast<uint8>(std::clamp(g, 0, 255)),
                static_cast<uint8>(std::clamp(b, 0, 255)),
                255,
            });
        }
    }
    if (!sawHeader)
        return false;
    outPalette = std::move(pal);
    return !outPalette.Colors.empty();
}

bool PaletteAsset::ParseHex(std::string_view text, PaletteAsset& outPalette)
{
    std::istringstream iss{std::string(text)};
    std::string line;
    PaletteAsset pal{};
    while (std::getline(iss, line))
    {
        PaletteColor c{};
        if (ParseHexColor(line, c))
            pal.Colors.push_back(c);
    }
    if (pal.Colors.empty())
        return false;
    outPalette = std::move(pal);
    return true;
}

bool PaletteAsset::ParseLospecJson(std::string_view jsonText, PaletteAsset& outPalette)
{
    nlohmann::json doc;
    try
    {
        doc = nlohmann::json::parse(jsonText.begin(), jsonText.end());
    }
    catch (...)
    {
        return false;
    }
    if (!doc.is_object() || !doc.contains("colors") || !doc["colors"].is_array())
        return false;

    PaletteAsset pal{};
    pal.Name = doc.value("name", std::string{});
    for (const auto& entry : doc["colors"])
    {
        if (!entry.is_string())
            continue;
        PaletteColor c{};
        if (ParseHexColor(entry.get<std::string>(), c))
            pal.Colors.push_back(c);
    }
    if (pal.Colors.empty())
        return false;
    outPalette = std::move(pal);
    return true;
}

std::string PaletteAsset::ToGpl() const
{
    std::ostringstream oss;
    oss << "GIMP Palette\n";
    if (!Name.empty())
        oss << "Name: " << Name << "\n";
    oss << "#\n";
    for (const auto& c : Colors)
        oss << static_cast<int>(c.R) << ' ' << static_cast<int>(c.G) << ' ' << static_cast<int>(c.B) << "\n";
    return oss.str();
}

std::string PaletteAsset::ToHex() const
{
    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    for (const auto& c : Colors)
    {
        oss << std::setw(2) << static_cast<int>(c.R)
            << std::setw(2) << static_cast<int>(c.G)
            << std::setw(2) << static_cast<int>(c.B) << "\n";
    }
    return oss.str();
}

size_t PaletteAsset::FindNearestColor(const PaletteColor& color) const
{
    if (Colors.empty())
        return 0;
    size_t bestIdx = 0;
    int32 bestDist = std::numeric_limits<int32>::max();
    for (size_t i = 0; i < Colors.size(); ++i)
    {
        const int32 dr = static_cast<int32>(color.R) - static_cast<int32>(Colors[i].R);
        const int32 dg = static_cast<int32>(color.G) - static_cast<int32>(Colors[i].G);
        const int32 db = static_cast<int32>(color.B) - static_cast<int32>(Colors[i].B);
        const int32 dist = dr * dr + dg * dg + db * db;
        if (dist < bestDist)
        {
            bestDist = dist;
            bestIdx = i;
        }
    }
    return bestIdx;
}

bool PaletteAsset::ContainsColor(const PaletteColor& color) const
{
    for (const auto& c : Colors)
    {
        if (c.R == color.R && c.G == color.G && c.B == color.B)
            return true;
    }
    return false;
}

void ApplyPalette(std::vector<uint8>& rgbaPixels,
                  int32 width,
                  int32 height,
                  const PaletteAsset& palette,
                  bool orderedDither,
                  float32 ditherStrength)
{
    if (palette.Colors.empty() || width <= 0 || height <= 0)
        return;

    const float32 spread = ditherStrength * 64.0f;
    for (int32 y = 0; y < height; ++y)
    {
        for (int32 x = 0; x < width; ++x)
        {
            const size_t idx = (static_cast<size_t>(y) * width + x) * 4u;
            if (rgbaPixels[idx + 3] == 0)
                continue;
            float32 bias = 0.0f;
            if (orderedDither)
                bias = (kBayer4x4[static_cast<size_t>((y & 3) * 4 + (x & 3))] - 0.5f) * spread;

            const PaletteColor sample{
                static_cast<uint8>(std::clamp(std::lround(rgbaPixels[idx + 0] + bias), 0L, 255L)),
                static_cast<uint8>(std::clamp(std::lround(rgbaPixels[idx + 1] + bias), 0L, 255L)),
                static_cast<uint8>(std::clamp(std::lround(rgbaPixels[idx + 2] + bias), 0L, 255L)),
                rgbaPixels[idx + 3],
            };
            const PaletteColor& mapped = palette.Colors[palette.FindNearestColor(sample)];
            rgbaPixels[idx + 0] = mapped.R;
            rgbaPixels[idx + 1] = mapped.G;
            rgbaPixels[idx + 2] = mapped.B;
        }
    }
}

bool ValidatePaletteSwap(const PaletteAsset& source, const PaletteAsset& swapTarget, std::string* outReason)
{
    if (source.Colors.size() != swapTarget.Colors.size())
    {
        if (outReason)
            *outReason = "Palette swap color count mismatch.";
        return false;
    }
    if (source.Colors.empty())
    {
        if (outReason)
            *outReason = "Palette is empty.";
        return false;
    }
    return true;
}

} // namespace GameEngine::Sprite2D::PixelArt
