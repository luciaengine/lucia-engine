#include "Sprite2D/PixelArt/PaletteAsset.h"

#include "Types/ParseNumber.h"
#include "Types/StringUtils.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <limits>

namespace GameEngine::Sprite2D::PixelArt
{
namespace
{

constexpr std::array<uint8, 16> kBayer4x4 = {
    0, 8, 2, 10,
    12, 4, 14, 6,
    3, 11, 1, 9,
    15, 7, 13, 5,
};

std::string Trim(std::string_view sv)
{
    return std::string(TrimWhitespaceView(sv));
}

bool ParseHexColor(std::string_view token, PaletteColor& out)
{
    std::string_view s = TrimWhitespaceView(token);
    if (!s.empty() && s.front() == '#')
        s.remove_prefix(1);
    if (s.size() != 6 && s.size() != 8)
        return false;
    const auto r = ParseUnsigned(s.substr(0, 2), 16);
    const auto g = ParseUnsigned(s.substr(2, 2), 16);
    const auto b = ParseUnsigned(s.substr(4, 2), 16);
    const auto a = (s.size() == 8) ? ParseUnsigned(s.substr(6, 2), 16) : std::optional<uint64_t>{255};
    if (!r || !g || !b || !a)
        return false;
    out.R = static_cast<uint8>(*r);
    out.G = static_cast<uint8>(*g);
    out.B = static_cast<uint8>(*b);
    out.A = static_cast<uint8>(*a);
    return true;
}

void AppendHexByte(std::string& out, uint8 value)
{
    constexpr char kHex[] = "0123456789abcdef";
    out.push_back(kHex[(value >> 4) & 0x0F]);
    out.push_back(kHex[value & 0x0F]);
}

} // namespace

bool PaletteAsset::ParseGpl(std::string_view text, PaletteAsset& outPalette)
{
    PaletteAsset pal{};
    bool sawHeader = false;

    for (const std::string_view rawLine : Split(text, '\n'))
    {
        const std::string_view t = TrimWhitespaceView(rawLine);
        if (t.empty() || t.front() == '#')
            continue;
        if (!sawHeader)
        {
            if (t.starts_with("GIMP Palette"))
            {
                sawHeader = true;
                continue;
            }
            return false;
        }
        if (t.starts_with("Name:"))
        {
            pal.Name = Trim(t.substr(5));
            continue;
        }
        if (t.starts_with("Columns:"))
            continue;

        std::array<int32, 3> channels{};
        size_t count = 0;
        for (const std::string_view tok : SplitAtAnyOf(t, " \t"))
        {
            if (tok.empty())
                continue;
            const auto parsed = ParseInt(tok);
            if (!parsed)
                break;
            channels[count++] = static_cast<int32>(*parsed);
            if (count == 3)
                break;
        }
        if (count == 3)
        {
            pal.Colors.push_back(PaletteColor{
                static_cast<uint8>(std::clamp(channels[0], 0, 255)),
                static_cast<uint8>(std::clamp(channels[1], 0, 255)),
                static_cast<uint8>(std::clamp(channels[2], 0, 255)),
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
    PaletteAsset pal{};
    for (const std::string_view line : Split(text, '\n'))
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
    std::string out = "GIMP Palette\n";
    if (!Name.empty())
    {
        out += "Name: ";
        out += Name;
        out += '\n';
    }
    out += "#\n";
    for (const auto& c : Colors)
    {
        const std::array<std::string, 3> rgb = {
            std::to_string(static_cast<int>(c.R)),
            std::to_string(static_cast<int>(c.G)),
            std::to_string(static_cast<int>(c.B)),
        };
        out += Join(rgb, " ");
        out.push_back('\n');
    }
    return out;
}

std::string PaletteAsset::ToHex() const
{
    std::string out;
    out.reserve(Colors.size() * 7u);
    for (const auto& c : Colors)
    {
        AppendHexByte(out, c.R);
        AppendHexByte(out, c.G);
        AppendHexByte(out, c.B);
        out.push_back('\n');
    }
    return out;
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
                bias = (static_cast<float32>(kBayer4x4[static_cast<size_t>((y & 3) * 4 + (x & 3))]) / 16.0f - 0.5f) * spread;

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
