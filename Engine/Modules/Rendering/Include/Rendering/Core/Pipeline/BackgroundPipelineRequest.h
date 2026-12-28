#pragma once

namespace GameEngine::Rendering
{
// Scope only the synchronous request. The dispatcher captures its priority and
// load category before handing off to a worker. A later draw asking for the same
// pipeline still counts a miss while that build is pending.
class BackgroundPipelineRequest
{
  public:
    BackgroundPipelineRequest();
    ~BackgroundPipelineRequest();
    BackgroundPipelineRequest(const BackgroundPipelineRequest&) = delete;
    BackgroundPipelineRequest& operator=(const BackgroundPipelineRequest&) = delete;

    static bool Active();
};
} // namespace GameEngine::Rendering
