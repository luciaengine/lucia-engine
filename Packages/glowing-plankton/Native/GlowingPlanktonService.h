#pragma once

#include "GlowingPlanktonSim.h"
#include "PluginAPI/EnginePlugin.h"

#include <cstdint>
#include <string_view>

namespace GameEngine::GlowingPlankton
{

// Cross-module interface hosted by the Runtime plugin so Editor panels/tools
// talk to the exact live simulation instance (no duplicated static state).
class IGlowingPlanktonService : public Plugins::IEnginePlugin
{
public:
    virtual void SetInteractivePointer(std::uint64_t worldId, std::uint64_t entityKey,
                                       std::uint64_t pointerId, float x, float z, float camDist, bool down) = 0;
    virtual void ReleaseInteractivePointer(std::uint64_t worldId, std::uint64_t entityKey,
                                           std::uint64_t pointerId) = 0;
    virtual void TriggerSplash(std::uint64_t worldId, std::uint64_t entityKey,
                               float x, float z, float strength) = 0;
    virtual void TriggerRandomSplash(std::uint64_t worldId, std::uint64_t entityKey) = 0;
    virtual void TriggerDemoSwirl(std::uint64_t worldId, std::uint64_t entityKey) = 0;
    virtual bool GetTelemetry(std::uint64_t worldId, std::uint64_t entityKey,
                              PlanktonTelemetry& outTelemetry) const = 0;
};

inline IGlowingPlanktonService* FindGlowingPlanktonService()
{
    for (Plugins::IEnginePlugin* plugin : Plugins::EnginePluginRegistry::Get().GetPlugins())
    {
        if (plugin && std::string_view(plugin->GetDescriptor().Id) == "glowing-plankton")
        {
            return dynamic_cast<IGlowingPlanktonService*>(plugin);
        }
    }
    return nullptr;
}

} // namespace GameEngine::GlowingPlankton
