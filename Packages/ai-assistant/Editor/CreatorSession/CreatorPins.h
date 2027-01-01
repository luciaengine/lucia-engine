#pragma once

#include "Mathematics/WorldPosition.h"

#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::CreatorSession
{
class CreatorSession;
class CreatorTimeline;

struct ReviewPin
{
    std::string Id, Latest;
    std::string Scene, Author, Text, Link;
    Mathematics::WorldPosition Position;
    uint64_t Frame = 0;
    std::string File, Digest;
    std::string Preview;
    std::vector<uint32_t> FrameTimesMs;
    int Page = 0;
    bool Task = false;
    bool Resolved = false;
    bool Removed = false;
    std::vector<std::string> Replies;
};

/// The pin list is derived from submitted history. Moving, resolving or removing
/// a pin keeps the original location, attachment and discussion recoverable.
namespace Pins
{
enum class Action { Move, Reply, Resolve, Reopen, Remove, Restore };

bool IsPhoto(const std::string& extension);
bool IsVideo(const std::string& extension);

std::string Place(CreatorSession& session, const ReviewPin& pin, std::string source);
std::vector<ReviewPin> ForScene(const CreatorTimeline& history, const std::string& scene);
std::string Change(CreatorSession& session, const ReviewPin& pin, Action action, std::string author,
                   std::string reply = {}, Mathematics::WorldPosition position = {}, uint64_t frame = 0);
} // namespace Pins
} // namespace GameEngine::CreatorSession
