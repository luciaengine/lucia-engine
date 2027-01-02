#pragma once

#include "Audio/ProceduralAudioSynth.h"

#include <cstdint>

namespace GameEngine::GlowingPlankton
{

// Synthesizes the 6-second seamless night-sea brown-noise ambience loop (matching upstream Web Audio).
Audio::AudioClipBuffer SynthesizePlanktonAmbience(std::uint32_t seed = 101u);

// Synthesizes a 3-bubble pitch-swept splash plop impulse (300..560 Hz -> 2.1x over 90 ms).
Audio::AudioClipBuffer SynthesizePlanktonPlop(float strength = 1.0f, std::uint32_t seed = 202u);

// Synthesizes a short filtered water-stir loop.
Audio::AudioClipBuffer SynthesizePlanktonStirLoop(std::uint32_t seed = 303u);

} // namespace GameEngine::GlowingPlankton
