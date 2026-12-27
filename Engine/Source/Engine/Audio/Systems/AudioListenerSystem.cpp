#include "ECSModules/Audio/Systems/AudioListenerSystem.h"

#include "Audio/AudioSystem.h"
#include "Components/Audio/AudioListener.h"
#include "Components/Transform.h"
#include "Core/Time.h"
#include "Engine/Rendering/WindVolumeResolver.h"
#include "ECS/Query.h"
#include "ECS/World.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine { namespace Engine::Audio {
using namespace ::GameEngine::Audio;

using GameEngine::Components::AudioListener;
using GameEngine::Components::WorldTransform;

void FillListenerStateFromWorldTransform(const WorldTransform& wt, Audio::ListenerState& out)
{
    out.Position = wt.GetPosition();
    out.Up = Mathematics::Vector3(wt.Basis[1]);
    // Local +Z is forward (left-handed), so stereo front matches the camera look.
    out.Forward = Mathematics::Vector3(wt.Basis[2]);
}

void AudioListenerSystem::Update(ECS::World& world, float32 /*deltaTime*/)
{
    if (!m_Audio || !m_Audio->IsInitialized())
        return;

    bool primary = false;
    auto q = world.Query<ECS::Read<AudioListener>, ECS::Optional<WorldTransform>,
                         ECS::Optional<Components::Transform>>();
    q.Each([this, &primary](ECS::EntityHandle /*e*/, const AudioListener& listener, const WorldTransform* wt,
                  const Components::Transform* local)
           {
               // A WorldTransform that holds no pose yet would place the listener at the
               // origin for a frame; it keeps its previous state instead.
               if (wt && !wt->HoldsPose(local != nullptr))
                   return;
               Audio::ListenerState s{};
               if (wt)
               {
                   FillListenerStateFromWorldTransform(*wt, s);
               }

               primary |= listener.listenerIndex == 0;
               m_Audio->SetListener(static_cast<Audio::AudioWorldId>(listener.worldId),
                                    static_cast<uint32>(listener.listenerIndex),
                                    s);
           });
    if (primary)
    {
        const auto position = m_Audio->GetListenerPosition();
        const auto wind = Renderer::WindVolumeResolver::ResolveAt(world, position);
        const float horizontal = std::hypot(wind.VelocityX, wind.VelocityZ);
        const float speed = std::hypot(horizontal, wind.VelocityY);
        // Match the traveling gust in rain_streaks.vert at the listener.
        const double along = (position.X * wind.VelocityX + position.Z * wind.VelocityZ) / std::max(horizontal, 0.001f);
        const double phase = Time::GetCumulativeSeconds() * wind.GustFrequency - along / std::max(wind.GustScale, 1.0f);
        const float gust = static_cast<float>(std::cos(2.0 * std::numbers::pi * phase));
        m_Audio->SetListenerWind(speed * (1.0f + 0.65f * std::min(wind.Turbulence, 1.0f) * gust));
    }
}

} } // namespace GameEngine::Engine::Audio



