// Adapted from maxliebscher/AllWeatherJS (MIT License, Copyright (c) 2026 Max Liebscher and AllWeatherJS contributors).
// Source: https://github.com/maxliebscher/AllWeatherJS/tree/4876307de96e7be156c8932195aa4bba9bb71f4f/src/runoff.js
#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace GameEngine::Engine::Weather
{

/// Parametric surface patch supplying deformed world coordinates (metres, +Y up).
/// `u` spans [0, 1] across the surface and `v` spans [0, 1] from base to tip/edge.
struct RunoffSurfacePatch
{
    std::function<Mathematics::Vector3(float u, float v)> Surface;
    float Visibility = 1.0f; // 0 = completely sheltered, 1 = open rain
    float Area = 0.0f;       // <= 0 estimates area from the 4x6 mesh
};

struct RunoffWeatherInput
{
    float Rain = 0.0f;         // [0, 1]
    float SurfaceWater = 0.0f; // [0, 1]
    float WindX = 0.0f;        // m/s
    float WindZ = 0.0f;        // m/s
};

struct RunoffDrop
{
    uint32 Id = 0u;
    int32 SurfaceIndex = -1;
    float U = 0.0f;
    float V = 0.0f;
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 Normal{0.0f, 1.0f, 0.0f};
    Mathematics::Vector3 Velocity{};
    float Radius = 0.0f;
    bool Flying = false;
    float Speed = 0.0f;
    float Pin = 0.0f;
    float Du = 0.0f;
    float Dv = 0.0f;
    float Slope = 0.0f;
    float Age = 0.0f;
    int32 SourceSurface = -1;
    Mathematics::Vector3 SupportVelocity{};
    int32 Outlet = 0;
};

struct RunoffRenderInstance
{
    Mathematics::Vector3 Center{};
    float Radius = 0.0f;
    Mathematics::Vector3 Axis{0.0f, 1.0f, 0.0f};
    float Stretch = 1.0f;
    float Taper = 0.0f;
    bool Flying = false;
    bool RimHanging = false;
};

struct RunoffStats
{
    uint32 Count = 0u;
    uint32 Attached = 0u;
    uint32 Flying = 0u;
    double Time = 0.0;
    uint32 Spawned = 0u;
    uint32 Merged = 0u;
    uint32 Dripped = 0u;
    uint32 Caught = 0u;
    uint32 Landed = 0u;
    uint32 Evaporated = 0u;
    uint32 Escaped = 0u;
    uint32 Overflow = 0u;
};

struct RunoffConfig
{
    uint32 Seed = 1u;
    uint32 Capacity = 256u;
    bool DirectRain = true;
    std::function<std::optional<float>(float x, float z)> GroundAt;
    std::function<std::optional<float>(float x, float z)> RoofAt;
    std::function<void(const RunoffDrop&, int32 surfaceIndex)> OnImpact;
};

/// Compute the thin-lens out-of-focus circle-of-confusion diameter in pixels for
/// falling rain streaks, drips, and splashes (mirrors AllWeatherJS precipitation.js).
float ComputeRainOpticalDefocusPx(float viewDepthM,
                                  float focusDistM,
                                  float apertureM,
                                  float maxRadiusPx,
                                  float focalPixels);

/// Persistent macro droplet simulator for leaves, ledges, canopies, and other
/// parametric surfaces. Drops accumulate, merge by volume, slide down local
/// surface tangents, hang at side/tip rims, drip under gravity + wind drag,
/// catch on lower surfaces, and land on GroundAt.
class SurfaceRunoffSimulator final
{
public:
    SurfaceRunoffSimulator(std::vector<RunoffSurfacePatch> surfaces, RunoffConfig config = {});

    void Reset();
    RunoffDrop* AddDrop(int32 surfaceIndex, float u, float v, float radius = 0.001f);
    bool Intercept(const Mathematics::Vector3& from,
                   const Mathematics::Vector3& to,
                   float radius = 0.001f,
                   float end = 1.0f);
    const RunoffStats& Update(const RunoffWeatherInput& weather, float deltaTime);

    RunoffRenderInstance ComputeRenderInstance(const RunoffDrop& drop) const;

    const std::vector<RunoffDrop>& GetDrops() const { return m_Drops; }
    uint32 GetCount() const { return m_Stats.Count; }
    const RunoffStats& GetStats() const { return m_Stats; }
    void SetSurfaceVisibility(int32 surfaceIndex, float visibility);

private:
    struct Vertex
    {
        float U = 0.0f;
        float V = 0.0f;
        Mathematics::Vector3 Pos{};
        Mathematics::Vector3 Delta{};
    };

    struct Face
    {
        uint32 A = 0u;
        uint32 B = 0u;
        uint32 C = 0u;
        float CumulativeArea = 0.0f;
    };

    struct Blade
    {
        RunoffSurfacePatch Patch;
        std::vector<Vertex> Vertices;
        std::vector<Face> Faces;
        Mathematics::Vector3 MinBound{};
        Mathematics::Vector3 MaxBound{};
        float Area = 0.0f;
        float Projected = 0.0f;
        int32 Frame = -2;
        int32 Head = -1;
        float Credit = 0.0f;
        float Rain = 0.0f;
    };

    struct Contact
    {
        int32 Surface = -1;
        float U = 0.0f;
        float V = 0.0f;
        Mathematics::Vector3 SupportDelta{};
    };

    float NextRandom();
    float EvaluateTangents(const RunoffSurfacePatch& patch, float u, float v,
                           Mathematics::Vector3& uAxis, Mathematics::Vector3& vAxis,
                           Mathematics::Vector3& normal) const;
    float RimCost(const RunoffSurfacePatch& patch, const Mathematics::Vector3& origin,
                  float u, float v, float spread) const;
    void Place(RunoffDrop& drop) const;
    bool IsSheltered(float x, float y, float z) const;
    void RefreshMesh(Blade& blade);
    void Feed(Blade& blade, int32 index, float dt);
    bool Slide(RunoffDrop& drop, float dt, float elapsed);
    void Absorb(RunoffDrop& dst, const RunoffDrop& src);
    void RefineContact(Contact& contact, const Mathematics::Vector3& origin,
                       const Mathematics::Vector3& delta, float radius) const;
    bool Sweep(const Mathematics::Vector3& from, const Mathematics::Vector3& to, float radius,
               int32 sourceSurface, float start, float end, float maxFraction, Contact& outContact);
    bool Fly(RunoffDrop& drop, float dt, float start, float end);
    std::optional<float> SampleGround(float x, float z) const;

    RunoffConfig m_Config;
    std::vector<Blade> m_Blades;
    std::vector<RunoffDrop> m_Drops;
    std::vector<int32> m_NextInSurface;
    RunoffStats m_Stats{};

    uint64 m_RngStep = 0u;
    int32 m_Frame = 0;
    int32 m_PatchFrame = -1;
    Mathematics::Vector3 m_PatchMin{};
    Mathematics::Vector3 m_PatchMax{};

    float m_Rain = 0.0f;
    float m_Water = 0.0f;
    float m_WindX = 0.0f;
    float m_WindZ = 0.0f;
    float m_Drying = 0.0f;
};

} // namespace GameEngine::Engine::Weather
