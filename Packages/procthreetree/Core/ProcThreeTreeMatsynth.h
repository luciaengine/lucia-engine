#pragma once

#include "ProcThreeTreeTypes.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#ifndef GE_PROCTHREETREE_HAS_MATSYNTH
#define GE_PROCTHREETREE_HAS_MATSYNTH 0
#endif

struct MatsynthSurfaceHandle;

namespace GameEngine::ProcThreeTree
{

struct MatsynthPresetInfo
{
    std::string Name;
    std::string DisplayName;
    std::string Category; // "core", "bark", "rock", "ground", "masonry"
    std::string Description;
    bool IsCore = false;
};

struct MatsynthDirtyRect
{
    uint32_t X = 0;
    uint32_t Y = 0;
    uint32_t Width = 0;
    uint32_t Height = 0;
};

struct MatsynthMaterialResult
{
    std::string PresetName;
    uint32_t Size = 512;
    uint64_t Seed = 1;
    GeneratedTextureSet Maps;
    std::vector<uint16_t> HeightU16;
    float MinHeightMeters = 0.0f;
    float MaxHeightMeters = 0.0f;
};

/// Returns true when the Rust matsynth-ffi backend is linked into this build.
bool IsMatsynthAvailable();

/// Returns all shipped Matsynth presets (4 calibrated core surfaces + 120 presets).
const std::vector<MatsynthPresetInfo>& ListMatsynthPresets();

/// Finds a preset by exact name (case-sensitive slug).
std::optional<MatsynthPresetInfo> FindMatsynthPreset(std::string_view name);

/// Generates a tileable PBR texture set (Albedo sRGB, Normal OpenGL +Y, ORM R=AO G=Rough B=0 A=Height,
/// full mip chain, plus 16-bit normalized height) using Matsynth.
bool GenerateMatsynthMaterial(std::string_view presetName,
                              uint32_t size,
                              uint64_t seed,
                              MatsynthMaterialResult& outResult,
                              std::string& outError);

/// Clamps and rounds `size` to a power-of-two in [64, 2048].
uint32_t ClampMatsynthSize(uint32_t size);

/// Builds a full RGBA8 box-filtered mip chain starting from `mip0`.
GeneratedTexture BuildGeneratedTextureWithMips(std::string name,
                                               uint32_t width,
                                               uint32_t height,
                                               bool srgb,
                                               bool repeat,
                                               const uint8_t* rgba8);

/// RAII wrapper around Matsynth's reactive ground surface simulation (`events::Surface`).
class MatsynthSurface
{
public:
    MatsynthSurface() = default;
    ~MatsynthSurface();

    MatsynthSurface(const MatsynthSurface&) = delete;
    MatsynthSurface& operator=(const MatsynthSurface&) = delete;
    MatsynthSurface(MatsynthSurface&& other) noexcept;
    MatsynthSurface& operator=(MatsynthSurface&& other) noexcept;

    static std::optional<MatsynthSurface> Create(std::string_view presetName,
                                                 uint32_t size,
                                                 uint64_t seed,
                                                 std::string& outError);

    bool IsValid() const { return m_Handle != nullptr; }
    uint32_t GetSize() const { return m_Size; }
    const std::string& GetPresetName() const { return m_PresetName; }

    bool TyreSlide(const std::vector<std::array<float, 2>>& pathMeters,
                   float widthMeters,
                   float loadNewtons,
                   float slip,
                   std::string& outError);
    bool Footstep(float posX, float posY, float headingRad, float sizeMeters, float weightKg, std::string& outError);
    bool Splash(float posX, float posY, float radiusMeters, float waterMm, float mud, std::string& outError);
    bool Rain(float mm, std::string& outError);
    bool Dig(float posX, float posY, float radiusMeters, float depthMeters, std::string& outError);
    bool Advance(float dtSeconds, std::string& outError);
    bool Bake(MatsynthMaterialResult& outMaterial,
              std::vector<MatsynthDirtyRect>& outDirtyRects,
              std::string& outError);

private:
    MatsynthSurfaceHandle* m_Handle = nullptr;
    std::string m_PresetName;
    uint32_t m_Size = 0;
    uint64_t m_Seed = 1;
};

} // namespace GameEngine::ProcThreeTree
