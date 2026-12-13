#pragma once

#include "Types/Color.h"
#include "Types/StringUtils.h"
#include "Types/Types.h"

#include <string_view>

namespace GameEngine {
namespace Components {

/// What the sky draws behind the scene. The image-based lighting always comes from the HDRI.
/// Stored in a scene by name (`Skybox.Backdrop = Color`), never by number.
enum class SkyboxBackdrop : uint8
{
    /// The lighting HDRI, turned by RotationDegrees. The default.
    Hdri = 0,
    /// A second image, BackdropAssetGuid, turned by BackdropRotationDegrees.
    Image = 1,
    /// One scene-linear color, BackdropColor, in every direction.
    Color = 2,
};

inline constexpr uint32 kSkyboxBackdropCount = 3;

/// The one name table for the backdrops: the scene format and the loader's message read it.
inline constexpr std::string_view kSkyboxBackdropNames[kSkyboxBackdropCount] = {"Hdri", "Image", "Color"};

constexpr std::string_view SkyboxBackdropName(SkyboxBackdrop backdrop)
{
    return kSkyboxBackdropNames[static_cast<uint32>(backdrop) < kSkyboxBackdropCount ? static_cast<uint32>(backdrop)
                                                                                     : 0u];
}

struct Skybox {
    /// Scales the HDRI in the lighting and, with the Hdri backdrop, in the backdrop.
    float32 HDRIIntensity  = 1.0f;
    float32 RotationDegrees = 0.0f;
    float32 IblIntensity   = 1.0f;
    float32 IblLowerHemisphereDarkness = 1.0f;
    char    Resolution[8]     = "1k";
    char    SourceSlug[64]    = {0};
    char    HDRIAssetGuid[37] = {0};
    char    HDRIPath[260]     = {0};
    /// What the sky draws behind the scene.
    SkyboxBackdrop Backdrop = SkyboxBackdrop::Hdri;
    /// The Image backdrop's turn about +Y, in degrees.
    float32 BackdropRotationDegrees = 0.0f;
    /// Scales only the backdrop, never the lighting.
    float32 BackdropIntensity = 1.0f;
    /// 0 to 1: blurs the background as a rough mirror shows the HDRI. 0 is sharp. Applies to the Hdri
    /// backdrop, and to an Image backdrop whose image is the HDRI; another background draws sharp.
    float32 BackdropBlur = 0.0f;
    /// The Color backdrop, scene-linear.
    ColorLinear BackdropColor{0.0f, 0.0f, 0.0f};
    /// The Image backdrop's texture.
    char    BackdropAssetGuid[37] = {0};

    // The text fields up to their first null byte. Scene text and raw component
    // writes can fill a buffer with no terminator, so never read them as C strings.
    std::string_view GetResolution() const { return FixedStringView(Resolution); }
    std::string_view GetSourceSlug() const { return FixedStringView(SourceSlug); }
    std::string_view GetHDRIAssetGuid() const { return FixedStringView(HDRIAssetGuid); }
    std::string_view GetHDRIPath() const { return FixedStringView(HDRIPath); }
    std::string_view GetBackdropAssetGuid() const { return FixedStringView(BackdropAssetGuid); }
};

} // namespace Components
} // namespace GameEngine
