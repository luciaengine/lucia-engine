#pragma once

#include "Mathematics/Rect.h"
#include "Mathematics/WorldPosition.h"
#include "Rendering/Core/Handle.h"

#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::Rendering
{
class CommandList;
class IDevice;
}

namespace GameEngine::CBTTerrain
{

/// Default cutoff threshold for terrain hole-mask discard (matches cbt_hole_mask.glsl).
inline constexpr float kTerrainHoleMaskDefaultThreshold = 0.5f;

/// Maximum supported dimension per axis for a single CPU/GPU terrain hole mask.
inline constexpr uint32_t kTerrainHoleMaskMaxResolution = 8192u;

/// std140 mirror of CBTHoleMaskParamsData in Shaders/CBT/cbt_hole_mask.glsl (set 2 binding 39).
struct CBTHoleMaskParams
{
    float Threshold = kTerrainHoleMaskDefaultThreshold;
    uint32_t Enabled = 0u;
    uint32_t Width = 0u;
    uint32_t Height = 0u;
    float WorldOriginX = 0.0f;
    float WorldOriginZ = 0.0f;
    float InvSizeX = 0.0f;
    float InvSizeZ = 0.0f;
};
static_assert(sizeof(CBTHoleMaskParams) == 32u, "CBTHoleMaskParams must be 32B std140");

/// Inclusive texel bounds tracking changed hole-mask texels pending GPU upload.
struct TerrainHoleDirtyRegion
{
    uint32_t MinX = 0u;
    uint32_t MinZ = 0u;
    uint32_t MaxX = 0u;
    uint32_t MaxZ = 0u;
    bool Empty = true;

    bool IsEmpty() const { return Empty; }
    uint32_t Width() const { return Empty ? 0u : (MaxX - MinX + 1u); }
    uint32_t Height() const { return Empty ? 0u : (MaxZ - MinZ + 1u); }

    void Clear() { *this = TerrainHoleDirtyRegion{}; }

    void Include(uint32_t x, uint32_t z)
    {
        if (Empty)
        {
            MinX = MaxX = x;
            MinZ = MaxZ = z;
            Empty = false;
            return;
        }
        if (x < MinX)
            MinX = x;
        if (x > MaxX)
            MaxX = x;
        if (z < MinZ)
            MinZ = z;
        if (z > MaxZ)
            MaxZ = z;
    }

    void IncludeRect(uint32_t minX, uint32_t minZ, uint32_t maxX, uint32_t maxZ)
    {
        if (minX > maxX || minZ > maxZ)
            return;
        Include(minX, minZ);
        Include(maxX, maxZ);
    }
};

/// World-space configuration for a planar terrain hole mask.
/// Origin and extents use 64-bit floating-point coordinates so cutouts remain exact far from the world origin.
struct TerrainHoleMaskDesc
{
    Mathematics::WorldPosition WorldOrigin{};
    double SizeX = 0.0;
    double SizeZ = 0.0;
    uint32_t Width = 0u;
    uint32_t Height = 0u;
    float Threshold = kTerrainHoleMaskDefaultThreshold;
};

/// CPU/GPU cutout mask for planar CBT terrain.
/// Stores 8-bit normalized values (0 = solid ground, 255 = cutout hole) with 64-bit world stamping,
/// minimal dirty-region tracking, bilinear physics/raycast queries, and optional GPU upload.
class TerrainHoleMask
{
  public:
    TerrainHoleMask() = default;
    ~TerrainHoleMask();

    TerrainHoleMask(const TerrainHoleMask&) = delete;
    TerrainHoleMask& operator=(const TerrainHoleMask&) = delete;
    TerrainHoleMask(TerrainHoleMask&& other) noexcept;
    TerrainHoleMask& operator=(TerrainHoleMask&& other) noexcept;

    /// Initializes the CPU mask buffer to solid (0). Returns false for invalid dimensions or extents.
    bool Initialize(const TerrainHoleMaskDesc& desc);

    /// Releases GPU resources and clears CPU storage.
    void Shutdown();

    bool IsInitialized() const { return !m_Texels.empty(); }
    uint32_t GetWidth() const { return m_Desc.Width; }
    uint32_t GetHeight() const { return m_Desc.Height; }
    const TerrainHoleMaskDesc& GetDesc() const { return m_Desc; }
    float GetThreshold() const { return m_Desc.Threshold; }
    void SetThreshold(float threshold);

    /// Stamps an axis-aligned world-space rectangle cutout (or restores solid ground when cutout is false).
    /// Returns true when at least one texel changed value.
    bool StampRect(const Mathematics::WorldPosition& minCorner, const Mathematics::WorldPosition& maxCorner,
                   bool cutout = true);

    /// Stamps a world-space circular cutout centered at `center` on the XZ plane.
    /// Returns true when at least one texel changed value.
    bool StampCircle(const Mathematics::WorldPosition& center, double radiusMeters, bool cutout = true);

    /// Stamps a world-space capsule / tunnel portal cutout projected onto the XZ plane.
    /// Returns true when at least one texel changed value.
    bool StampCapsulePortal(const Mathematics::WorldPosition& startWorld,
                            const Mathematics::WorldPosition& endWorld,
                            double radiusMeters, bool cutout = true);

    /// Clears the entire mask to solid (false) or cutout (true). Returns true if any texel changed.
    bool Clear(bool cutout = false);

    /// Marks the entire mask dirty (for example after restoring from serialized state or initial GPU creation).
    void MarkAllDirty();

    /// Sets a single texel directly (0 = solid, 255 = cutout). Returns true if the texel changed.
    bool SetTexel(uint32_t x, uint32_t z, uint8_t value);

    /// Reads a raw texel value. Out-of-range coordinates return 0 (solid).
    uint8_t GetTexel(uint32_t x, uint32_t z) const;

    std::span<const uint8_t> GetTexels() const { return m_Texels; }

    /// Bilinear normalized mask value in [0, 1] at terrain UV [0, 1]^2. Out-of-bounds returns 0.
    float SampleNormalizedAtUV(float u, float v) const;

    /// Bilinear normalized mask value in [0, 1] at 64-bit world XZ. Out-of-bounds returns 0.
    float SampleNormalizedAtWorldXZ(double worldX, double worldZ) const;

    /// Physics / raycast hole query at 64-bit world XZ. Out-of-bounds always returns false.
    bool IsHoleAtWorldXZ(double worldX, double worldZ) const;
    bool IsHoleAtWorldXZ(const Mathematics::WorldPosition& worldPos) const
    {
        return IsHoleAtWorldXZ(worldPos.X, worldPos.Z);
    }

    /// True when the mask contains at least one cutout texel above threshold.
    bool HasAnyCutout() const { return m_CutoutTexelCount > 0u; }
    uint64_t GetCutoutTexelCount() const { return m_CutoutTexelCount; }

    /// Dirty region tracking for incremental GPU uploads.
    bool HasDirtyRegion() const { return !m_DirtyRegion.IsEmpty(); }
    const TerrainHoleDirtyRegion& GetDirtyRegion() const { return m_DirtyRegion; }
    Mathematics::Rect GetDirtyUvBounds() const;
    void ClearDirtyRegion() { m_DirtyRegion.Clear(); }

    /// Builds the shader uniform parameter block mirroring CBTHoleMaskParamsData.
    CBTHoleMaskParams BuildShaderParams(bool enabled = true) const;

    /// Optional GPU texture + sampler + ring-buffered upload staging buffer (R8_UNORM, linear clamp).
    bool EnsureGpuResources(Rendering::IDevice& device);
    void ShutdownGpu();
    void ReprovisionAfterDeviceRebuild();
    bool HasGpuResources() const { return m_GpuTexture.IsValid() && m_GpuSampler.IsValid(); }
    Rendering::TextureHandle GetGpuTexture() const { return m_GpuTexture; }
    Rendering::SamplerHandle GetGpuSampler() const { return m_GpuSampler; }

    /// Uploads only the dirty sub-rectangle into the ring slot for `frameCounter` via `commandList`.
    /// Leaves texels outside the dirty rectangle untouched (transitions from ShaderResource).
    /// Returns true if an upload was recorded; false if clean or GPU resources are unavailable.
    bool RecordDirtyUpload(Rendering::CommandList& commandList, uint32_t frameCounter);

    /// Submits and waits on the graphics queue to upload the dirty sub-rectangle immediately.
    /// Useful for initialization, editor brush commits, and headless verification.
    bool UploadDirtyImmediate(Rendering::IDevice& device);

    uint32_t GetUploadCount() const { return m_UploadCount; }

  private:
    bool ValidateWorldToTexelBounds(double minWorldX, double minWorldZ, double maxWorldX, double maxWorldZ,
                                    uint32_t& outMinX, uint32_t& outMinZ, uint32_t& outMaxX, uint32_t& outMaxZ) const;
    void ApplyTexel(uint32_t x, uint32_t z, uint8_t value, bool& outChanged);
    bool PackDirtyRegion(uint32_t slot, size_t& outOffsetBytes, size_t& outRowPitchBytes,
                         uint32_t& outMinX, uint32_t& outMinZ, uint32_t& outWidth, uint32_t& outHeight) const;
    void ResetMovedFrom(TerrainHoleMask& other) noexcept;

    TerrainHoleMaskDesc m_Desc{};
    std::vector<uint8_t> m_Texels;
    uint64_t m_CutoutTexelCount = 0u;
    TerrainHoleDirtyRegion m_DirtyRegion{};

    Rendering::IDevice* m_Device = nullptr;
    Rendering::TextureHandle m_GpuTexture{};
    Rendering::SamplerHandle m_GpuSampler{};
    Rendering::BufferHandle m_StagingBuffer{};
    size_t m_StagingSlotBytes = 0u;
    uint32_t m_UploadCount = 0u;
};

} // namespace GameEngine::CBTTerrain
