// Acoustic scene, volumetric occlusion, and optional Steam Audio loader adapted from Falcon
// (MIT, Copyright (c) 2026 Tebarem, https://github.com/Tebarem/falcon).

#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <array>
#include <atomic>
#include <filesystem>
#include <mutex>
#include <span>
#include <vector>

namespace GameEngine::Audio
{

struct AcousticRayHit;
struct DiffractionResult;

struct AcousticMaterial
{
    float32 TransmissionLow = 0.1f;
    float32 TransmissionMid = 0.05f;
    float32 TransmissionHigh = 0.02f;
    float32 Absorption = 0.25f;
};

struct DirectAcousticPath
{
    float32 Distance = 0.0f;
    float32 Occlusion = 1.0f;                   // 1.0 = unoccluded, 0.0 = fully blocked
    Mathematics::Vector3 Transmission{1.0f, 1.0f, 1.0f};
    Mathematics::Vector3 AirAbsorption{1.0f, 1.0f, 1.0f};
};

struct RoomReverbEstimate
{
    float32 RoomSize = 0.25f;
    float32 Damping = 0.45f;
    float32 WetMix = 0.0f;
    float32 MeanFreePathMeters = 0.0f;
    float32 EnclosureRatio = 0.0f;
};

// Static acoustic geometry registry with change fingerprinting, optional runtime
// Steam Audio (phonon) dynamic loading, and built-in volumetric ray occlusion.
class AcousticScene
{
  public:
    AcousticScene() = default;
    ~AcousticScene();

    AcousticScene(const AcousticScene&) = delete;
    AcousticScene& operator=(const AcousticScene&) = delete;

    void ClearGeometry();
    uint32 AddMesh(std::span<const Mathematics::Vector3> vertices,
                   std::span<const uint32> indices, const AcousticMaterial& material);

    uint64 GeometryFingerprint() const { return m_Fingerprint; }
    size_t TriangleCount() const { return m_Triangles.size(); }
    size_t BvhNodeCount() const;

    DirectAcousticPath EvaluateDirectPath(const Mathematics::Vector3& source,
                                            const Mathematics::Vector3& listener,
                                            float32 sourceRadius = 0.35f,
                                            uint32 rayCount = 16u) const;

    RoomReverbEstimate EvaluateRoomReverb(const Mathematics::Vector3& listenerPosition,
                                            uint32 rayCount = 24u,
                                            float32 maxRayDistance = 40.0f) const;

    /// Traces a single BVH-accelerated closest-hit ray against static acoustic geometry.
    AcousticRayHit Raycast(const Mathematics::Vector3& origin,
                           const Mathematics::Vector3& direction,
                           float32 maxDistance) const;

    /// Searches radially around an occluding hit point for the shortest clear silhouette detour.
    bool FindDiffractionEdge(const Mathematics::Vector3& listener,
                             const Mathematics::Vector3& source,
                             Mathematics::Vector3& outEdgePoint) const;

    /// Evaluates three-band edge diffraction around `edgePoint` using BVH line-of-sight checks.
    DiffractionResult EvaluateEdgeDiffraction(const Mathematics::Vector3& listener,
                                              const Mathematics::Vector3& source,
                                              const Mathematics::Vector3& edgePoint) const;

    /// Evaluates direct occlusion and, when blocked, locates the shortest silhouette edge detour
    /// to compute three-band diffraction attenuation and cutoff. Returns BroadbandGain = 0 when
    /// fully enclosed with no clear detour (callers should fall back to material transmission).
    DiffractionResult EvaluateAutoEdgeDiffraction(const Mathematics::Vector3& listener,
                                                  const Mathematics::Vector3& source) const;

    // Optional Steam Audio (libphonon) dynamic loader; returns false cleanly
    // when phonon is absent so callers fall back to the built-in path.
    bool TryLoadSteamAudio(const std::filesystem::path& libraryOverride = {});
    void UnloadSteamAudio();
    bool IsSteamAudioLoaded() const { return m_PhononLibrary != nullptr; }

    static const char* DefaultSteamAudioLibraryName();

  private:
    struct Triangle
    {
        Mathematics::Vector3 V0{};
        Mathematics::Vector3 V1{};
        Mathematics::Vector3 V2{};
        uint32 MaterialIndex = 0;
    };

    struct BvhNode
    {
        Mathematics::Vector3 BoundsMin{};
        uint32 LeftOrFirst = 0u;
        Mathematics::Vector3 BoundsMax{};
        uint32 TriCount = 0u; // > 0 => leaf, == 0 => internal (children at LeftOrFirst, LeftOrFirst + 1)
    };

    struct TriangleBuildInfo
    {
        Mathematics::Vector3 BoundsMin{};
        Mathematics::Vector3 BoundsMax{};
        Mathematics::Vector3 Centroid{};
    };

    void RecomputeFingerprint();
    void InvalidateBvh();
    void EnsureBvhBuilt() const;
    void RebuildBvhLocked() const;
    void BuildBvhNodeLocked(uint32 nodeIdx, uint32 begin, uint32 end, uint32 depth,
                            std::span<const TriangleBuildInfo> buildInfo) const;
    bool TraceClosestHit(const Mathematics::Vector3& origin,
                         const Mathematics::Vector3& dir,
                         float32 maxT,
                         float32& outT,
                         uint32& outTriIndex) const;

    std::vector<AcousticMaterial> m_Materials;
    std::vector<Triangle> m_Triangles;
    mutable std::vector<BvhNode> m_BvhNodes;
    mutable std::vector<uint32> m_BvhTriIndices;
    mutable std::mutex m_BvhMutex;
    mutable std::atomic<bool> m_BvhDirty{true};
    uint64 m_Fingerprint = 0;
    void* m_PhononLibrary = nullptr;
};

// Lightweight stereo Schroeder/FDN reverb processor for 48 kHz interleaved or
// planar float blocks (zero external dependencies).
class ReverbProcessor
{
  public:
    explicit ReverbProcessor(uint32 sampleRate = 48000u);

    void SetParameters(float32 roomSize, float32 damping, float32 wetMix);
    void Reset();
    void ProcessStereoBlock(std::span<const float32> monoInput,
                            std::span<float32> leftOut,
                            std::span<float32> rightOut);

  private:
    struct CombFilter
    {
        std::vector<float32> Buffer;
        size_t Index = 0;
        float32 FilterStore = 0.0f;
    };
    struct AllpassFilter
    {
        std::vector<float32> Buffer;
        size_t Index = 0;
    };

    uint32 m_SampleRate = 48000u;
    float32 m_Feedback = 0.82f;
    float32 m_Damping = 0.35f;
    float32 m_WetMix = 0.25f;
    std::array<CombFilter, 4> m_CombsL;
    std::array<CombFilter, 4> m_CombsR;
    std::array<AllpassFilter, 2> m_AllpassL;
    std::array<AllpassFilter, 2> m_AllpassR;
};

} // namespace GameEngine::Audio
