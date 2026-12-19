#pragma once

#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Components
{

// IES LM-63 photometric distribution. Values are normalized so the brightest direction is 1;
// PeakCandela keeps the absolute scale from the file (after candela multiplier and tilt).
enum class IesPhotometricType : uint8_t
{
    TypeC = 1,
    TypeB = 2,
    TypeA = 3,
};

enum class IesVersion : uint8_t
{
    Lm63_1986 = 0,
    Lm63_1991 = 1,
    Lm63_1995 = 2,
    Lm63_2002 = 3,
    Lm63_2019 = 4,
};

// GPU profile table layout. Mirrored by light_profile_sampling.glsl and LightUploadNode.
inline constexpr uint16_t kIesProfileIdFirst = 0x8000u;
inline constexpr uint16_t kIesProfileIdLast = 0xFFFFu;
inline constexpr uint32_t kIesProfileVerticalSamples = 64u;
inline constexpr uint32_t kIesProfileHorizontalSamples = 64u;
inline constexpr uint32_t kIesProfileSampleCount =
    kIesProfileVerticalSamples * kIesProfileHorizontalSamples;
inline constexpr uint32_t kIesProfileHeaderFloats = 4u;
inline constexpr uint32_t kIesProfileMaxPerView = 16u;

class IesProfile
{
  public:
    // Parses IESNA LM-63-1986/1991/1995/2002/2019 text. TILT=NONE and TILT=INCLUDE are accepted;
    // external tilt files are rejected. `outError` states the rejected field and its valid range.
    static bool Parse(std::string_view text, IesProfile& out, std::string& outError);

    IesPhotometricType PhotometricType() const { return m_PhotometricType; }
    IesVersion Version() const { return m_Version; }
    // Brightest candela in the file after the candela multiplier and tilt at 0 degrees.
    float PeakCandela() const { return m_PeakCandela; }
    // Integral of the normalized distribution over the sphere, in steradians. An isotropic
    // distribution gives 4*pi; a narrower beam gives less. Used for lumen-to-candela conversion.
    float EffectiveSolidAngleSr() const { return m_EffectiveSolidAngleSr; }

    // Normalized candela at native photometric angles in degrees. Horizontal symmetry follows the
    // declared horizontal angle range. Vertical angles outside the declared range are dark.
    float Sample(float verticalDegrees, float horizontalDegrees) const;
    // Normalized candela for a light-local direction (+Z is the light's forward axis). Type C maps
    // vertical angle 0 to +Z; types A and B map their -90..90 vertical angle to elevation.
    float SampleDirection(float x, float y, float z) const;
    // Samples the canonical spherical grid (+Z forward, gamma 0..180, beta 0..360 periodic).
    std::span<const float> CanonicalGrid() const { return m_CanonicalGrid; }

  private:
    void BakeCanonicalGrid();
    float FoldHorizontal(float degrees) const;

    IesPhotometricType m_PhotometricType{IesPhotometricType::TypeC};
    IesVersion m_Version{IesVersion::Lm63_1986};
    float m_EffectiveSolidAngleSr = 0.0f;
    std::vector<float> m_CanonicalGrid;
    float m_PeakCandela{0.0f};
    std::vector<float> m_VerticalAngles;
    std::vector<float> m_HorizontalAngles;
    std::vector<float> m_NormalizedCandela; // row-major [horizontal][vertical]
};

// Profiles addressed by Light.LightFunctionId in the reserved range kIesProfileIdFirst..Last.
// Below the reserved range the ID stays a project shader function selector.
class LightProfileLibrary
{
  public:
    bool Register(uint16_t id, IesProfile profile, std::string* outError = nullptr);
    const IesProfile* Find(uint16_t id) const;
    size_t Size() const { return m_Profiles.Size(); }
    void Clear() { m_Profiles.Clear(); }

    // Loads *.ies from `directory`. A file whose stem is a decimal ID in the reserved range uses
    // that ID; other files take the next free ID in name order. Invalid files are skipped and
    // described in outWarnings. Returns the number of loaded profiles.
    size_t LoadDirectory(const std::filesystem::path& directory, std::vector<std::string>* outWarnings = nullptr);

  private:
    FlatMap<uint16_t, IesProfile> m_Profiles;
};

} // namespace GameEngine::Components
