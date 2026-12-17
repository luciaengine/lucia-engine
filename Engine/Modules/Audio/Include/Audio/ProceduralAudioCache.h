#pragma once

#include "Audio/AudioHandles.h"
#include "Audio/PhysicsAudioRouter.h"
#include "Audio/SurfaceAudioProfile.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <cstddef>
#include <cstdint>

namespace GameEngine::Audio
{

class AudioSystem;

enum class LiquidSoundKind : uint8
{
    Splash = 0,
    Slosh = 1,
    Underwater = 2,
};

// Caches procedurally synthesized float32 PCM clips in AudioSystem keyed by sound kind
// and quantized surface acoustic profile so runtime collisions never re-synthesize identical sounds.
class ProceduralAudioCache
{
  public:
    AudioClipHandle GetOrSynthesize(AudioSystem& audio, PhysicsAudioKind kind,
                                    const SurfaceAudioProfile& surface);
    AudioClipHandle GetOrSynthesizeLiquid(AudioSystem& audio, LiquidSoundKind kind,
                                          float32 objectSizeMeters = 0.35f);

    void Clear(AudioSystem* audio = nullptr);
    size_t Size() const { return m_Clips.Size(); }

  private:
    FlatMap<uint64, AudioClipHandle> m_Clips;
};

} // namespace GameEngine::Audio
