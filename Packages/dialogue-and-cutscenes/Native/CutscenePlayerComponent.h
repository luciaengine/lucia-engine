#pragma once

#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

struct CutscenePlayer
{
    bool Playing = false;
    bool Looping = false;
    float CurrentTimeSec = 0.0f;
    float DurationSec = 4.0f;
    float PlaybackRate = 1.0f;
    char CutsceneId[64] = "";
    std::uint64_t TargetEntityBits = 0;
};

static_assert(std::is_trivially_copyable_v<CutscenePlayer>,
              "CutscenePlayer must remain trivially copyable for ECS");
static_assert(sizeof(CutscenePlayer) <= 512,
              "CutscenePlayer must stay <= 512 bytes so ECS chunks stay compact");

} // namespace GameEngine::Components
