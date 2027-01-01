#pragma once

#include "Playtest/PlaytestEndpoint.h"

#include <cstdint>
#include <memory>
#include <string>

namespace GameEngine
{

/// Publishes one snapshot of the primary world after the engine update, only when queried.
class PlaytestInspector
{
  public:
    /// Starts field collection only if this process can open a private endpoint.
    static std::unique_ptr<PlaytestInspector> Start();
    ~PlaytestInspector();

    void Poll(const std::string& game, std::uint64_t frame);

  private:
    PlaytestEndpoint m_Endpoint;
};

} // namespace GameEngine
