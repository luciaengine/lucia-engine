#pragma once

#include "GroundsJsTypes.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <functional>
#include <vector>

namespace GameEngine::GroundsJs
{

struct GroundsDeformationConfig
{
    ReactiveMaterial Material = ReactiveMaterial::Snow;
    float Size = 12.0f;
    float Depth = 0.0f;   // 0 uses soil default depth
    float Relief = 1.0f;
    uint32_t Seed = 815u;
    int32_t Resolution = 128; // Must be divisible by 32, clamped to [64, 512]
    float CenterX = 0.0f;
    float CenterZ = 0.0f;
    float Snowfall = 0.0f;
    float Wind = 0.0f;
    std::function<float(float, float)> HeightFn;
};

/// Native C++20 port of GroundsJS reactive heightfield deformation (snow, mud, sand, wetSand).
/// Uses a toroidal near lattice, sparse active-cell relaxation, conservative rim redistribution,
/// swept 3-part boot/tyre/body/sledge stamps, mud seepage films, weathering refill, and a bounded
/// history map for preserving tracks across moving windows.
class GroundsDeformationField
{
public:
    explicit GroundsDeformationField(const GroundsDeformationConfig& config = {});

    ReactiveMaterial GetMaterial() const { return m_Material; }
    const SoilParameters& GetSoil() const { return m_Soil; }
    float GetDepth() const { return m_Depth; }
    float GetSize() const { return m_Size; }
    float GetCellSize() const { return m_Cell; }
    int32_t GetResolution() const { return m_SizeN; }
    float GetCenterX() const { return static_cast<float>(m_CenterI) * m_Cell; }
    float GetCenterZ() const { return static_cast<float>(m_CenterJ) * m_Cell; }
    float GetTime() const { return static_cast<float>(m_ElapsedSteps) * kFixedStep; }
    const DeformationStats& GetStats() const { return m_Stats; }

    /// Move the active high-detail window, saving and restoring resting tracks in history.
    bool Move(float x, float z);

    /// Update snowfall (m/s) and wind transport strength [0, 1].
    void SetWeather(float snowfall, float wind);

    /// Synchronously apply a foot, tyre, body, or sledge contact mark.
    bool Stamp(const StampMark& mark);

    /// Advance the fixed 60 Hz relaxation and weathering solver. Returns steps executed.
    int32_t Step(float seconds = kFixedStep);

    /// Clear all active deformation, history, and accumulated simulation time.
    void Clear();

    /// Sample exact triangle-interpolated support height at world (x, z).
    float At(float x, float z) const;

    /// Sample full surface contact info (height, normal, sink, compaction, water film, grip).
    GroundSample SurfaceAt(float x, float z) const;

    /// Deterministic integer hash matching GroundsJS reactive/terrain.js grain().
    static float Grain(int32_t x, int32_t z, uint32_t seed);
    static float Noise(float x, float z, uint32_t seed);

private:
    static constexpr float kFixedStep = 1.0f / 60.0f;
    static constexpr int32_t kHistoryCapacity = 16384;

    struct CellSample
    {
        float BaseHeight = 0.0f;
        float Delta = 0.0f;
        float Compaction = 0.0f;
        float Water = 0.0f;
    };

    struct HistoryKey
    {
        int32_t I = 0;
        int32_t J = 0;

        bool operator<(const HistoryKey& other) const noexcept
        {
            return (J != other.J) ? (J < other.J) : (I < other.I);
        }
    };

    struct HistoryEntry
    {
        float Delta = 0.0f;
        float Compaction = 0.0f;
        float Water = 0.0f;
        float RefillAtSave = 0.0f;
    };

    int32_t Index(int32_t i, int32_t j) const noexcept;
    int32_t WrapCoord(int32_t address, int32_t center) const noexcept;
    float EvalBaseHeight(int32_t i, int32_t j) const;
    void LoadRect(int32_t x0, int32_t z0, int32_t x1, int32_t z1, bool retain);
    void Evict(int32_t k);
    void Wake(int32_t k, uint8_t ticks);
    void Spill(int32_t k, uint8_t ticks);
    void Tick();
    void UpdateStats();

    ReactiveMaterial m_Material = ReactiveMaterial::Snow;
    SoilParameters m_Soil{};
    float m_Depth = 0.46f;
    float m_Size = 12.0f;
    float m_Relief = 1.0f;
    uint32_t m_Seed = 815u;
    int32_t m_SizeN = 128;
    int32_t m_Half = 64;
    float m_Cell = 12.0f / 128.0f;
    int32_t m_Span = 1;
    int32_t m_CenterI = 0;
    int32_t m_CenterJ = 0;
    bool m_Initialized = false;
    bool m_Settling = false;
    float m_Snowfall = 0.0f;
    float m_Wind = 0.0f;
    float m_RefillTotal = 0.0f;
    float m_Debt = 0.0f;
    uint64_t m_ElapsedSteps = 0u;
    std::function<float(float, float)> m_HeightFn;

    std::vector<CellSample> m_Data;
    std::vector<int32_t> m_Active;
    std::vector<int32_t> m_Slot;
    std::vector<uint8_t> m_Moving;
    std::vector<float> m_Flux;
    std::vector<int32_t> m_RimIndices;
    std::vector<float> m_RimWeights;
    int32_t m_Used = 0;

    FlatMap<HistoryKey, HistoryEntry> m_History;
    DeformationStats m_Stats{};
};

} // namespace GameEngine::GroundsJs
