#pragma once

#include "HydrologySolver.h"
#include "VectorRiverNetwork.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

struct HydrologyRiver
{
    ::GameEngine::HydrologyRivers::BasinPreset Preset =
        ::GameEngine::HydrologyRivers::BasinPreset::MountainValley;
    ::GameEngine::HydrologyRivers::ValleyProfile Profile =
        ::GameEngine::HydrologyRivers::ValleyProfile::VShaped;
    float AnnualRunoff = 0.85f;
    float AnnualEvaporation = 1.10f;
    float StreamThresholdArea = 1800.0f;
    std::uint32_t MeanderIterations = 8u;
    float CarveDepth = 6.0f;

    bool operator==(const HydrologyRiver&) const = default;

    void Sanitize()
    {
        if (!std::isfinite(AnnualRunoff))
            AnnualRunoff = 0.85f;
        if (!std::isfinite(AnnualEvaporation))
            AnnualEvaporation = 1.10f;
        if (!std::isfinite(StreamThresholdArea))
            StreamThresholdArea = 1800.0f;
        if (!std::isfinite(CarveDepth))
            CarveDepth = 6.0f;

        AnnualRunoff = std::clamp(AnnualRunoff, 0.05f, 4.0f);
        AnnualEvaporation = std::clamp(AnnualEvaporation, 0.05f, 5.0f);
        StreamThresholdArea = std::clamp(StreamThresholdArea, 200.0f, 8000.0f);
        MeanderIterations = std::min(MeanderIterations, 30u);
        CarveDepth = std::clamp(CarveDepth, 0.5f, 20.0f);
        if (static_cast<std::uint8_t>(Preset) >
            static_cast<std::uint8_t>(::GameEngine::HydrologyRivers::BasinPreset::AridPlateau))
        {
            Preset = ::GameEngine::HydrologyRivers::BasinPreset::MountainValley;
        }
        if (static_cast<std::uint8_t>(Profile) >
            static_cast<std::uint8_t>(::GameEngine::HydrologyRivers::ValleyProfile::Terraced))
        {
            Profile = ::GameEngine::HydrologyRivers::ValleyProfile::VShaped;
        }
    }

    ::GameEngine::HydrologyRivers::HydrologyParams BuildHydrologyParams() const
    {
        ::GameEngine::HydrologyRivers::HydrologyParams params;
        params.AnnualRunoff = AnnualRunoff;
        params.AnnualEvaporation = AnnualEvaporation;
        params.Sanitize();
        return params;
    }

    ::GameEngine::HydrologyRivers::RiverParams BuildRiverParams() const
    {
        ::GameEngine::HydrologyRivers::RiverParams params;
        params.StreamThresholdArea = StreamThresholdArea;
        params.MeanderIterations = MeanderIterations;
        params.CarveDepth = CarveDepth;
        params.Profile = Profile;
        params.Sanitize();
        return params;
    }
};

static_assert(std::is_trivially_copyable_v<HydrologyRiver>,
              "HydrologyRiver must remain trivially copyable for ECS");
static_assert(sizeof(HydrologyRiver) <= 512,
              "HydrologyRiver must stay <= 512 bytes so ECS chunks stay compact");

} // namespace GameEngine::Components
