#pragma once

#include "Types/Types.h"

namespace GameEngine::Networking
{

// Cross-platform deterministic double-precision math helpers for fixed-tick
// multiplayer simulation, building on Lucia's fdlibm-derived transcendental kernels.
namespace DMath
{

float64 Sqrt(float64 x);
float64 Floor(float64 x);
float64 Ceil(float64 x);
float64 Sin(float64 x);
float64 Cos(float64 x);
float64 Tan(float64 x);
float64 Atan(float64 x);
float64 Atan2(float64 y, float64 x);
float64 Asin(float64 x);
float64 Acos(float64 x);
float64 Exp(float64 x);
float64 Log(float64 x);
float64 Pow(float64 base, float64 exponent);

} // namespace DMath

// Deterministic xoshiro256** PRNG seeded via SplitMix64 for simulation ticks.
class DeterministicRng
{
  public:
    explicit DeterministicRng(uint64 seed = 0x5EED123456789ABCull);

    void Seed(uint64 seed);
    uint64 NextU64();
    uint32 NextU32();
    float64 NextUnitFloat64();
    int32 NextRange(int32 minInclusive, int32 maxExclusive);

  private:
    uint64 m_State[4]{};
};

} // namespace GameEngine::Networking
