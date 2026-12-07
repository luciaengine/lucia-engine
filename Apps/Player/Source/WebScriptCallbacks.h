#pragma once

#include <cstdint>

namespace GameEngine::WebPlayer
{
struct ScriptCallbacks
{
    int (*Initialize)(uint64_t);
    int (*Tick)(float);
    int (*Shutdown)();
};

extern ScriptCallbacks Scripts;
}
