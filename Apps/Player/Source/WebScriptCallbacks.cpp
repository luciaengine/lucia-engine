#include "WebScriptCallbacks.h"

namespace GameEngine::WebPlayer
{
ScriptCallbacks Scripts{};
}

extern "C" void GeRegisterPlayerScripts(int (*initialize)(uint64_t), int (*tick)(float), int (*shutdown)())
{
    GameEngine::WebPlayer::Scripts = {initialize, tick, shutdown};
}
