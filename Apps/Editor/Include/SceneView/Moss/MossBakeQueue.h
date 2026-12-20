#pragma once

#include <cstdint>
#include <functional>

namespace GameEngine::Editor
{
// Work returns the main-thread publication of its baked data.
void QueueMossBake(std::uint64_t world, std::function<std::function<void()>()> work);
bool SettleMossBakes(std::uint64_t world, bool wait);
} // namespace GameEngine::Editor
