#pragma once

#include <array>
#include <string_view>

#include <nlohmann/json_fwd.hpp>

namespace GameEngine::ProcThreeTree
{
inline constexpr std::array<std::string_view, 5> kPlantSeasons = {"original", "spring", "summer", "autumn", "winter"};

/// RGB is a linear tint at the original brightness. Alpha preserves the specimen's own pigment.
struct PlantPose
{
    float Spread = 1;
    float Height = 1;
    std::array<float, 4> Palette{1,1,1,1};

    bool operator==(const PlantPose&) const = default;
};

/// Shared recipe settings. Each placement owns its own elapsed time.
struct PlantCycle
{
    float Maturity = 1;
    float GrowSeconds = 0;
    float YearSeconds = 0;
    int Season = 0;
    bool Evergreen = false;

    bool operator==(const PlantCycle&) const = default;
    bool Animated() const { return (Maturity < 1 && GrowSeconds > 0) || YearSeconds > 0; }
    PlantPose At(double seconds) const;
};

PlantCycle ReadPlantCycle(const nlohmann::json& recipe);
}
