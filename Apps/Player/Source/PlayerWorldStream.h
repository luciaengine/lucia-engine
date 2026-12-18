#pragma once

#include "Scene/AssetManagerSceneResolver.h"
#include "Scene/WorldStreamer.h"

namespace GameEngine
{
/// Own the startup scene's streaming session until the primary world is replaced.
class PlayerWorldStream
{
public:
    static std::unique_ptr<PlayerWorldStream> Open(std::string_view catalog);
    bool Update(double deltaTime);

private:
    std::unique_ptr<Scene::AssetManagerSceneResolver> m_Resolver;
    std::unique_ptr<Scene::WorldStreamer> m_Stream;
    std::optional<Mathematics::WorldPosition> m_Previous;
    std::string m_LastError;
    uint64 m_Generation = 0;
};
}
