#pragma once

#include <cstdint>
#include <string_view>

namespace GameEngine {
namespace Components {

/// The display transform a PostProcessVolume renders its image with. Stored in a scene by name
/// (`PostProcessVolume.look = Filmic`), never by number, so reordering this enum cannot change
/// what a saved scene means. The values are tonemap.frag's `look` push constant.
enum class Look : int32_t
{
    Neutral = 0,      ///< Khronos PBR Neutral: colors drop by up to 4% of white, highlights soften; the default.
    Filmic = 1,       ///< ACES 2: film contrast, highlights roll off with little hue shift.
    Photographic = 2, ///< AgX: gentle contrast, highlights fade like film stock.
    GT7 = 3,          ///< ICtCp tone mapping with highlight desaturation.
    ACES1 = 4,        ///< ACES 1 SDR video output transform.
};

inline constexpr int32_t kLookCount = 5;

/// The names used by the scene format and loader.
inline constexpr std::string_view kLookNames[kLookCount] = {"Neutral", "Filmic", "Photographic", "GT7", "ACES1"};

constexpr std::string_view LookName(Look look)
{
    return kLookNames[static_cast<int32_t>(look)];
}

/// What a look does to highlights and colour and when to pick it: the inspector's caption under
/// the Look list and the user guide's table read the same words.
constexpr std::string_view LookDescription(Look look)
{
    switch (look)
    {
    case Look::Neutral:
        return "Preserves authored base colors with no added contrast; shadows deepen slightly to counter surface "
               "glare, and only bright highlights roll off softly to white. Best for product shots and stylized art.";
    case Look::Filmic:
        return "Cinematic film contrast with deeper shadows; bright, saturated colors roll off smoothly to white "
               "with minimal hue shift. Best for cinematic and realistic scenes.";
    case Look::Photographic:
        return "Gentle photographic contrast where bright colors desaturate naturally toward white like film stock. "
               "Best for natural daylight.";
    case Look::ACES1:
        return "Classic filmic curve with punchy contrast, soft highlight roll-off, and noticeable hue shifts in "
               "very bright saturated colors.";
    case Look::GT7:
        return "Perceptual ICtCp curve that preserves highlight hue and saturation longer before rolling off smoothly "
               "to white.";
    }
    return {};
}

/// The tonemapper name shown in the editor.
constexpr std::string_view TonemapperName(Look look)
{
    switch (look)
    {
    case Look::Neutral:
        return "Khronos PBR Neutral";
    case Look::Filmic:
        return "ACES 2";
    case Look::Photographic:
        return "AgX";
    case Look::ACES1:
        return "ACES 1";
    case Look::GT7:
        return "GT7 (ICtCp)";
    }
    return {};
}

} // namespace Components
} // namespace GameEngine
