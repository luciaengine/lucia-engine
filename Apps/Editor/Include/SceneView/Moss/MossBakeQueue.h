#pragma once

#include <cstdint>
#include <functional>

namespace GameEngine::Editor
{
// Work returns the main-thread publication of its baked data.
// Strokes targeting distinct receivers run in parallel on worker threads;
// strokes sharing the same non-zero receiver key stay serialized in order.
void QueueMossBake(std::uint64_t world, std::function<std::function<void()>()> work);
void QueueMossBake(std::uint64_t world, std::uint64_t receiverKey, std::function<std::function<void()>()> work);
bool SettleMossBakes(std::uint64_t world, bool wait);
} // namespace GameEngine::Editor
