#pragma once

#include "BotanicalGrowth.h"

#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

struct BotanicalGrowth
{
    ::GameEngine::BotanicalGrowth::BotanicalStage Stage =
        ::GameEngine::BotanicalGrowth::BotanicalStage::GrowthAnimation;
    ::GameEngine::BotanicalGrowth::GrowthAnimationParams Growth{};
    ::GameEngine::BotanicalGrowth::MorphRigParams Morph{};
    ::GameEngine::BotanicalGrowth::TrellisGrowthParams Trellis{};
    ::GameEngine::BotanicalGrowth::BranchCollarParams Collar{};
    ::GameEngine::BotanicalGrowth::BarkSculptParams Bark{};
    ::GameEngine::BotanicalGrowth::DifferentialGrowthParams Differential{};

    bool operator==(const BotanicalGrowth&) const = default;

    ::GameEngine::BotanicalGrowth::BotanicalSettings ToSettings() const
    {
        ::GameEngine::BotanicalGrowth::BotanicalSettings settings;
        settings.Stage = Stage;
        settings.Growth = Growth;
        settings.Morph = Morph;
        settings.Trellis = Trellis;
        settings.Collar = Collar;
        settings.Bark = Bark;
        settings.Differential = Differential;
        if (static_cast<std::uint8_t>(settings.Stage) >
            static_cast<std::uint8_t>(::GameEngine::BotanicalGrowth::BotanicalStage::DifferentialGrowth))
        {
            settings.Stage = ::GameEngine::BotanicalGrowth::BotanicalStage::GrowthAnimation;
        }
        settings.Sanitize();
        return settings;
    }

    void ApplySettings(const ::GameEngine::BotanicalGrowth::BotanicalSettings& settings)
    {
        Stage = settings.Stage;
        Growth = settings.Growth;
        Morph = settings.Morph;
        Trellis = settings.Trellis;
        Collar = settings.Collar;
        Bark = settings.Bark;
        Differential = settings.Differential;
    }

    void Sanitize()
    {
        ApplySettings(ToSettings());
    }
};

static_assert(std::is_trivially_copyable_v<BotanicalGrowth>,
              "BotanicalGrowth must remain trivially copyable for ECS");
static_assert(sizeof(BotanicalGrowth) <= 512,
              "BotanicalGrowth must stay <= 512 bytes so ECS chunks stay compact");

} // namespace GameEngine::Components
