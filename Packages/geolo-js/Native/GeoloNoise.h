#pragma once

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace GameEngine::GeoloJs
{

// Deterministic FNV-1a + Mulberry32 stream matching upstream geology.js stream().
class SeededStream
{
public:
    SeededStream(uint32_t seed, std::string_view id, std::string_view channel);

    float Next();
    float Range(float lo, float hi);
    std::array<float, 3> RandomUnit();

private:
    uint32_t m_State = 0u;
};

struct WorleySample
{
    float F1 = 1e9f;
    float F2 = 1e9f;
    float Id = 0.0f;
};

// Integer-hash 3D lattice noise matching upstream landscaping-field.js createRockNoise().
class RockNoise
{
public:
    explicit RockNoise(int32_t seed, float offset = 0.5f, uint32_t zPrime = 2147483647u);

    float Hash3i(int32_t x, int32_t y, int32_t z) const noexcept;
    float Value3(float x, float y, float z) const noexcept;
    float Value2(float x, float z) const noexcept;
    float Fbm3(float x, float y, float z, int octaves = 4, float lacunarity = 2.03f, float gain = 0.5f) const noexcept;
    float Fbm2(float x, float z, int octaves = 4) const noexcept;
    WorleySample Worley2(float x, float z) const noexcept;
    WorleySample Worley3(float x, float y, float z) const noexcept;

private:
    uint32_t m_Seed = 1u;
    float m_Offset = 0.5f;
    uint32_t m_ZPrime = 2147483647u;
};

float ClampF(float v, float lo, float hi) noexcept;
float MixF(float a, float b, float t) noexcept;
float Smoothstep(float edge0, float edge1, float x) noexcept;
float SmoothMin(float a, float b, float k) noexcept;
float SmoothMax(float a, float b, float k) noexcept;

float PolygonSdf2D(const std::vector<std::array<float, 2>>& polygon, float x, float z) noexcept;

} // namespace GameEngine::GeoloJs
