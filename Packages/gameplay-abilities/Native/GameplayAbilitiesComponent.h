#pragma once

#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

enum class GameplayAbilitiesPreset : std::uint8_t
{
    Vanguard = 0,
    Arcanist = 1,
    Ranger = 2,
};

enum class GameplayAbilitiesFloatToIntMode : std::uint8_t
{
    Truncate = 0,
    Round = 1,
};

struct GameplayAbilities
{
    GameplayAbilitiesPreset Preset = GameplayAbilitiesPreset::Arcanist;
    GameplayAbilitiesFloatToIntMode GraphFloatConversionMode = GameplayAbilitiesFloatToIntMode::Truncate;
    bool AutoExecuteSampleGraph = false;

    // Optional attribute overrides (0 = keep preset default)
    float MaxHealthOverride = 0.0f;
    float MaxManaOverride = 0.0f;
    float MaxStaminaOverride = 0.0f;
    float BaseArmorOverride = 0.0f;

    // Fixed-capacity authored strings so the component stays trivially copyable
    char InitialTags[128]{};
    char AbilityLoadoutId[64]{};
};

static_assert(std::is_trivially_copyable_v<GameplayAbilities>,
              "GameplayAbilities must remain trivially copyable for ECS");
static_assert(sizeof(GameplayAbilities) <= 512,
              "GameplayAbilities must stay <= 512 bytes so ECS chunks stay compact");

} // namespace GameEngine::Components
