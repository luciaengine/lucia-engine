#pragma once

// Provenance: Adapted from dxu/water-shader-lab (docs/sheets.mjs, docs/spray.mjs,
// commit bf1067cab3e03102cfd21e085b76300ed6147f71) under the MIT License
// (Copyright (c) 2026 dxu).

#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Ocean/ShallowWaterSimulation.h"

#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::Ocean
{

inline constexpr uint32_t kShallowWaterSheetAround = 192u;
inline constexpr uint32_t kShallowWaterSheetRows = 17u;
inline constexpr uint32_t kShallowWaterSheetPoints = kShallowWaterSheetAround * kShallowWaterSheetRows;
inline constexpr uint32_t kShallowWaterSheetQuadsPerSheet = kShallowWaterSheetAround * (kShallowWaterSheetRows - 1u);
inline constexpr uint32_t kShallowWaterSheetVerticesPerSheet = kShallowWaterSheetQuadsPerSheet * 6u;
inline constexpr uint32_t kShallowWaterMaxSheets = 6u;
inline constexpr uint32_t kShallowWaterMaxDroplets = 1900u;

struct alignas(16) ShallowWaterSheetVertexGPU
{
    Mathematics::Vector4 PosLocalEdge{0.0f, 0.0f, 0.0f, 0.0f}; // xyz = local pos, w = edge margin
    Mathematics::Vector4 NormalU{0.0f, 1.0f, 0.0f, 0.0f};      // xyz = local normal, w = row u [0,1]
    Mathematics::Vector4 StretchPad{1.0f, 0.0f, 0.0f, 0.0f};   // x = area stretch factor
};
static_assert(sizeof(ShallowWaterSheetVertexGPU) == 48u, "ShallowWaterSheetVertexGPU must be 48 bytes");

struct alignas(16) ShallowWaterDropletGPU
{
    Mathematics::Vector4 PosLocalRadius{0.0f, 0.0f, 0.0f, 0.005f}; // xyz = local pos, w = radius
    Mathematics::Vector4 VelStretch{0.0f, 1.0f, 0.0f, 1.0f};       // xyz = velocity, w = stretch
    Mathematics::Vector4 LustrePad{0.8f, 0.0f, 0.0f, 0.0f};        // x = lustre
};
static_assert(sizeof(ShallowWaterDropletGPU) == 48u, "ShallowWaterDropletGPU must be 48 bytes");

// Simulates breaking crown water sheets and ballistic spray droplets that detach from
// expanding rims and re-enter the wave heightfield with secondary ripples and foam.
class ShallowWaterSpray
{
public:
    void Clear();

    void OnImpact(const ShallowWaterImpact& hit);
    void Trail(float localX, float localZ, float radius, float vx, float vz, float vy, float simTime);

    void Step(float dt, ShallowWaterSimulation& sim,
              const Mathematics::Vector3& bodyLocalPos, float bodyRadius, bool hasBody);

    bool HasVisibleGeometry() const { return m_ActiveSheetCount > 0u || !m_DropletsGPU.empty(); }
    uint32_t ActiveSheetCount() const { return m_ActiveSheetCount; }
    uint32_t ActiveDropletCount() const { return static_cast<uint32_t>(m_DropletsGPU.size()); }

    std::span<const ShallowWaterSheetVertexGPU> SheetVertices() const { return m_SheetVertices; }
    std::span<const ShallowWaterDropletGPU> DropletsGPU() const { return m_DropletsGPU; }

private:
    struct SheetCol
    {
        float Nx = 1.0f;
        float Nz = 0.0f;
        float Lift = 0.0f;
        float Side = 0.0f;
        float Spread = 0.0f;
        float Start = 0.0f;
        float End = 0.0f;
        float Offset = 0.0f;
        float Arc = 0.0f;
        float Finger = 0.0f;
        float Height = 0.0f;
        bool HasHeight = false;
        bool Active = true;
    };

    struct Sheet
    {
        ShallowWaterImpact Hit{};
        float Age = 0.0f;
        std::vector<SheetCol> Cols;
        std::vector<float> StrengthAt;
        std::vector<float> Edge;
        std::vector<float> Origin; // 6 floats per point: pos.xyz, vel.xyz
        std::vector<uint8_t> Born;
    };

    struct Droplet
    {
        float X = 0.0f;
        float Y = 0.0f;
        float Z = 0.0f;
        float Vx = 0.0f;
        float Vy = 0.0f;
        float Vz = 0.0f;
        float R = 0.004f;
        float Light = 0.8f;
        float Age = 0.0f;
    };

    struct SprayRequest
    {
        ShallowWaterImpact Hit{};
        float Time = 0.0f;
        float Theta = 0.0f;
        float Lift = 1.8f;
        float Spread = 1.2f;
        int Count = 7;
        bool Center = false;
    };

    float Random01();
    float RandomSigned() { return 2.0f * Random01() - 1.0f; }

    void CastSheet(const ShallowWaterImpact& hit);
    void Launch(float x, float z, float vx, float vy, float vz, float r, float light, float age,
                float y, bool hasY, const ShallowWaterSimulation& sim);
    void Detach(float x, float y, float z, float vx, float vy, float vz,
                float stretch, bool lip, float dt, bool beading, const ShallowWaterSimulation& sim);
    void Shed(const SprayRequest& q, const ShallowWaterSimulation& sim);
    void StepSheets(float dt, const ShallowWaterSimulation& sim);

    uint32_t m_Seed = 20293u;
    float m_TrailCount = 0.0f;
    float m_NextBow = 0.0f;
    uint32_t m_ActiveSheetCount = 0u;

    std::vector<Sheet> m_Sheets;
    std::vector<Droplet> m_Droplets;
    std::vector<SprayRequest> m_Requests;
    std::vector<ShallowWaterSheetVertexGPU> m_SheetVertices;
    std::vector<ShallowWaterDropletGPU> m_DropletsGPU;
};

} // namespace GameEngine::Ocean
