// Ported from jeantimex/Intertidal web/src/render/rock.ts (MIT License).
// Copyright (c) 2026 Yong Su (jeantimex). See Packages/intertidal/Licenses/Intertidal-MIT.txt.
#pragma once

#include "IntertidalGpu.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::Intertidal
{

// Analytic obstacle primitive in Intertidal Z-up meters (80 bytes, 16-byte aligned).
struct IntertidalSceneObstacle
{
    std::array<float, 4> CenterShape{};       // xyz = center, w = 0 OBB, 1 ellipsoid, 2 vertical cylinder
    std::array<float, 4> HalfExtentsRadius{}; // xyz = local half-extents, w = bevel radius
    std::array<float, 4> AxisX{};             // xyz = local X axis unit vector
    std::array<float, 4> AxisY{};             // xyz = local Y axis unit vector
    std::array<float, 4> AxisZ{};             // xyz = local Z axis unit vector
};
static_assert(sizeof(IntertidalSceneObstacle) == 80u, "Must match SceneObstacle in scene_sdf_bake WGSL");

struct IntertidalSceneSdfInput
{
    static constexpr std::uint32_t kTerrainGrid = 64u;

    std::vector<IntertidalSceneObstacle> Obstacles;
    bool HasTerrainHeights = false;
    std::array<float, kTerrainGrid * kTerrainGrid> TerrainHeightsZ{};
    float SeabedZ = 0.06f;
    float ObstaclePadding = 0.0f;
    std::uint64_t ContentHash = 0u;
};

#if defined(GE_INTERTIDAL_HAS_WGPU)

class IntertidalRockVolume
{
public:
    explicit IntertidalRockVolume(IntertidalGpu& gpu);
    ~IntertidalRockVolume();
    IntertidalRockVolume(const IntertidalRockVolume&) = delete;
    IntertidalRockVolume& operator=(const IntertidalRockVolume&) = delete;

    bool Compile(std::string* outError = nullptr);
    bool Bake(float voxel, const std::function<void(float)>& progress = nullptr,
              std::string* outError = nullptr);
    bool BakeScene(float voxel, const IntertidalSceneSdfInput& input,
                   std::string* outError = nullptr);
    void Destroy();

    const GpuTexture& Texture() const noexcept { return m_Texture; }
    bool IsBaked() const noexcept { return m_Texture.Handle != nullptr; }
    float Voxel() const noexcept { return m_Voxel; }
    std::uint32_t Version() const noexcept { return m_Version; }

private:
    IntertidalGpu& m_Gpu;
    std::unique_ptr<GpuKernel> m_FieldKernel;
    std::unique_ptr<GpuKernel> m_SettleKernel;
    std::unique_ptr<GpuKernel> m_SeedKernel;
    std::unique_ptr<GpuKernel> m_SpreadKernel;
    std::unique_ptr<GpuKernel> m_LimitKernel;
    std::unique_ptr<GpuKernel> m_SceneSdfKernel;
    GpuTexture m_Texture{};
    std::uint32_t m_TexWidth = 0u;
    std::uint32_t m_TexHeight = 0u;
    std::uint32_t m_TexDepth = 0u;
    float m_Voxel = 0.0f;
    std::uint32_t m_Version = 0u;
    bool m_Compiled = false;
    bool m_SceneBaked = false;
};

#endif // GE_INTERTIDAL_HAS_WGPU

} // namespace GameEngine::Intertidal
