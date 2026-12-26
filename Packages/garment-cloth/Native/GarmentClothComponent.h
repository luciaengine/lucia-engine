#pragma once

#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

enum class GarmentClothPreset : std::uint8_t
{
    PanelSkirt = 0,
    TunicCape = 1,
    FlowingBanner = 2,
    TailoredSleeve = 3,
};

struct GarmentCloth
{
    bool Enabled = true;
    GarmentClothPreset Preset = GarmentClothPreset::PanelSkirt;
    std::uint32_t HandleCount = 24u;
    std::uint32_t VbdIterations = 8u;
    float StretchStiffness = 750.0f;
    float ContactRadius = 0.025f;
    float PatternMinAngleDegrees = 20.0f;
    float PatternMaxArea = 0.08f;
    bool IncludeDartSeams = true;
    bool EnableHandProbe = true;
    float HandProbeStrength = 0.85f;
};

static_assert(std::is_trivially_copyable_v<GarmentCloth>,
              "GarmentCloth must remain trivially copyable for ECS");
static_assert(sizeof(GarmentCloth) <= 512,
              "GarmentCloth must stay compact (<= 512 bytes) for ECS chunks");

} // namespace GameEngine::Components
