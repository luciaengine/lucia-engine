#include "CBTTerrain/TerrainHoleMask.h"

#include "CBTTerrain/CBTLayout.h"
#include "Mathematics/Interpolation.h"
#include "Rendering/Common/Utils.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace GameEngine::CBTTerrain
{
namespace
{
constexpr uint8_t kSolidValue = 0u;
constexpr uint8_t kCutoutValue = 255u;
constexpr size_t kStagingOffsetAlign = 256u;
constexpr size_t kRowPitchAlign = 4u;

bool IsFinitePointXZ(const Mathematics::WorldPosition& point)
{
    return std::isfinite(point.X) && std::isfinite(point.Z);
}

bool IsCutoutByte(uint8_t value, float threshold)
{
    const float normalized = static_cast<float>(value) * (1.0f / 255.0f);
    return normalized >= std::clamp(threshold, 0.001f, 0.999f);
}

double DistanceSquaredPointToSegmentXZ(double px, double pz, double ax, double az, double bx, double bz)
{
    const double abx = bx - ax;
    const double abz = bz - az;
    const double abLenSq = abx * abx + abz * abz;
    if (!(abLenSq > 0.0))
    {
        const double dx = px - ax;
        const double dz = pz - az;
        return dx * dx + dz * dz;
    }
    const double apx = px - ax;
    const double apz = pz - az;
    const double t = std::clamp((apx * abx + apz * abz) / abLenSq, 0.0, 1.0);
    const double closestX = ax + abx * t;
    const double closestZ = az + abz * t;
    const double dx = px - closestX;
    const double dz = pz - closestZ;
    return dx * dx + dz * dz;
}

float SampleBilinearNormalized(std::span<const uint8_t> texels, uint32_t width, uint32_t height,
                               double u, double v)
{
    if (texels.empty() || width == 0u || height == 0u)
        return 0.0f;
    if (!std::isfinite(u) || !std::isfinite(v) || u < 0.0 || u > 1.0 || v < 0.0 || v > 1.0)
        return 0.0f;

    const double fx = std::clamp(u * static_cast<double>(width) - 0.5, 0.0, static_cast<double>(width - 1u));
    const double fz = std::clamp(v * static_cast<double>(height) - 0.5, 0.0, static_cast<double>(height - 1u));
    const uint32_t x0 = static_cast<uint32_t>(std::floor(fx));
    const uint32_t z0 = static_cast<uint32_t>(std::floor(fz));
    const uint32_t x1 = std::min(x0 + 1u, width - 1u);
    const uint32_t z1 = std::min(z0 + 1u, height - 1u);
    const float tx = static_cast<float>(fx - static_cast<double>(x0));
    const float tz = static_cast<float>(fz - static_cast<double>(z0));

    constexpr float kInv255 = 1.0f / 255.0f;
    const float s00 = static_cast<float>(texels[static_cast<size_t>(z0) * width + x0]) * kInv255;
    const float s10 = static_cast<float>(texels[static_cast<size_t>(z0) * width + x1]) * kInv255;
    const float s01 = static_cast<float>(texels[static_cast<size_t>(z1) * width + x0]) * kInv255;
    const float s11 = static_cast<float>(texels[static_cast<size_t>(z1) * width + x1]) * kInv255;

    const float top = Math::Lerp(s00, s10, tx);
    const float bottom = Math::Lerp(s01, s11, tx);
    return Math::Lerp(top, bottom, tz);
}
} // namespace

TerrainHoleMask::~TerrainHoleMask()
{
    ShutdownGpu();
}

void TerrainHoleMask::ResetMovedFrom(TerrainHoleMask& other) noexcept
{
    other.m_Desc = TerrainHoleMaskDesc{};
    other.m_CutoutTexelCount = 0u;
    other.m_DirtyRegion.Clear();
    other.m_Device = nullptr;
    other.m_GpuTexture = {};
    other.m_GpuSampler = {};
    other.m_StagingBuffer = {};
    other.m_StagingSlotBytes = 0u;
    other.m_UploadCount = 0u;
}

TerrainHoleMask::TerrainHoleMask(TerrainHoleMask&& other) noexcept
    : m_Desc(other.m_Desc),
      m_Texels(std::move(other.m_Texels)),
      m_CutoutTexelCount(other.m_CutoutTexelCount),
      m_DirtyRegion(other.m_DirtyRegion),
      m_Device(other.m_Device),
      m_GpuTexture(other.m_GpuTexture),
      m_GpuSampler(other.m_GpuSampler),
      m_StagingBuffer(other.m_StagingBuffer),
      m_StagingSlotBytes(other.m_StagingSlotBytes),
      m_UploadCount(other.m_UploadCount)
{
    ResetMovedFrom(other);
}

TerrainHoleMask& TerrainHoleMask::operator=(TerrainHoleMask&& other) noexcept
{
    if (this == &other)
        return *this;
    ShutdownGpu();
    m_Desc = other.m_Desc;
    m_Texels = std::move(other.m_Texels);
    m_CutoutTexelCount = other.m_CutoutTexelCount;
    m_DirtyRegion = other.m_DirtyRegion;
    m_Device = other.m_Device;
    m_GpuTexture = other.m_GpuTexture;
    m_GpuSampler = other.m_GpuSampler;
    m_StagingBuffer = other.m_StagingBuffer;
    m_StagingSlotBytes = other.m_StagingSlotBytes;
    m_UploadCount = other.m_UploadCount;
    ResetMovedFrom(other);
    return *this;
}

bool TerrainHoleMask::Initialize(const TerrainHoleMaskDesc& desc)
{
    if (!IsFinitePointXZ(desc.WorldOrigin) || !std::isfinite(desc.SizeX) || !std::isfinite(desc.SizeZ) ||
        desc.SizeX <= 0.0 || desc.SizeZ <= 0.0 || desc.Width == 0u || desc.Height == 0u ||
        desc.Width > kTerrainHoleMaskMaxResolution || desc.Height > kTerrainHoleMaskMaxResolution ||
        !std::isfinite(desc.Threshold))
    {
        return false;
    }

    ShutdownGpu();
    m_Desc = desc;
    m_Desc.Threshold = std::clamp(desc.Threshold, 0.001f, 0.999f);
    m_Texels.assign(static_cast<size_t>(m_Desc.Width) * static_cast<size_t>(m_Desc.Height), kSolidValue);
    m_CutoutTexelCount = 0u;
    m_DirtyRegion.Clear();
    MarkAllDirty();
    return true;
}

void TerrainHoleMask::Shutdown()
{
    ShutdownGpu();
    m_Texels.clear();
    m_Texels.shrink_to_fit();
    m_Desc = TerrainHoleMaskDesc{};
    m_CutoutTexelCount = 0u;
    m_DirtyRegion.Clear();
}

void TerrainHoleMask::SetThreshold(float threshold)
{
    if (!std::isfinite(threshold))
        return;
    const float clamped = std::clamp(threshold, 0.001f, 0.999f);
    if (clamped == m_Desc.Threshold)
        return;
    m_Desc.Threshold = clamped;
    m_CutoutTexelCount = 0u;
    for (uint8_t value : m_Texels)
    {
        if (IsCutoutByte(value, m_Desc.Threshold))
            ++m_CutoutTexelCount;
    }
}

bool TerrainHoleMask::ValidateWorldToTexelBounds(double minWorldX, double minWorldZ, double maxWorldX,
                                                 double maxWorldZ, uint32_t& outMinX, uint32_t& outMinZ,
                                                 uint32_t& outMaxX, uint32_t& outMaxZ) const
{
    if (!IsInitialized())
        return false;
    if (!std::isfinite(minWorldX) || !std::isfinite(minWorldZ) ||
        !std::isfinite(maxWorldX) || !std::isfinite(maxWorldZ))
    {
        return false;
    }

    const double terrainMinX = m_Desc.WorldOrigin.X;
    const double terrainMinZ = m_Desc.WorldOrigin.Z;
    const double terrainMaxX = terrainMinX + m_Desc.SizeX;
    const double terrainMaxZ = terrainMinZ + m_Desc.SizeZ;
    if (maxWorldX < terrainMinX || minWorldX > terrainMaxX ||
        maxWorldZ < terrainMinZ || minWorldZ > terrainMaxZ)
    {
        return false;
    }

    const double u0 = std::clamp((minWorldX - terrainMinX) / m_Desc.SizeX, 0.0, 1.0);
    const double v0 = std::clamp((minWorldZ - terrainMinZ) / m_Desc.SizeZ, 0.0, 1.0);
    const double u1 = std::clamp((maxWorldX - terrainMinX) / m_Desc.SizeX, 0.0, 1.0);
    const double v1 = std::clamp((maxWorldZ - terrainMinZ) / m_Desc.SizeZ, 0.0, 1.0);

    const double lastX = static_cast<double>(m_Desc.Width - 1u);
    const double lastZ = static_cast<double>(m_Desc.Height - 1u);
    outMinX = static_cast<uint32_t>(std::clamp(std::floor(u0 * static_cast<double>(m_Desc.Width)), 0.0, lastX));
    outMinZ = static_cast<uint32_t>(std::clamp(std::floor(v0 * static_cast<double>(m_Desc.Height)), 0.0, lastZ));
    outMaxX = static_cast<uint32_t>(std::clamp(std::floor(u1 * static_cast<double>(m_Desc.Width)), 0.0, lastX));
    outMaxZ = static_cast<uint32_t>(std::clamp(std::floor(v1 * static_cast<double>(m_Desc.Height)), 0.0, lastZ));
    return outMinX <= outMaxX && outMinZ <= outMaxZ;
}

void TerrainHoleMask::ApplyTexel(uint32_t x, uint32_t z, uint8_t value, bool& outChanged)
{
    const size_t index = static_cast<size_t>(z) * static_cast<size_t>(m_Desc.Width) + static_cast<size_t>(x);
    const uint8_t previous = m_Texels[index];
    if (previous == value)
        return;

    const bool wasCutout = IsCutoutByte(previous, m_Desc.Threshold);
    const bool isCutout = IsCutoutByte(value, m_Desc.Threshold);
    if (!wasCutout && isCutout)
        ++m_CutoutTexelCount;
    else if (wasCutout && !isCutout && m_CutoutTexelCount > 0u)
        --m_CutoutTexelCount;

    m_Texels[index] = value;
    m_DirtyRegion.Include(x, z);
    outChanged = true;
}

bool TerrainHoleMask::StampRect(const Mathematics::WorldPosition& minCorner,
                                const Mathematics::WorldPosition& maxCorner,
                                bool cutout)
{
    if (!IsInitialized() || !IsFinitePointXZ(minCorner) || !IsFinitePointXZ(maxCorner))
        return false;

    const double minX = std::min(minCorner.X, maxCorner.X);
    const double maxX = std::max(minCorner.X, maxCorner.X);
    const double minZ = std::min(minCorner.Z, maxCorner.Z);
    const double maxZ = std::max(minCorner.Z, maxCorner.Z);
    if (!(maxX > minX && maxZ > minZ))
        return false;

    uint32_t tx0 = 0u, tz0 = 0u, tx1 = 0u, tz1 = 0u;
    if (!ValidateWorldToTexelBounds(minX, minZ, maxX, maxZ, tx0, tz0, tx1, tz1))
        return false;

    const double texelSizeX = m_Desc.SizeX / static_cast<double>(m_Desc.Width);
    const double texelSizeZ = m_Desc.SizeZ / static_cast<double>(m_Desc.Height);
    const uint8_t targetValue = cutout ? kCutoutValue : kSolidValue;
    bool changed = false;

    for (uint32_t z = tz0; z <= tz1; ++z)
    {
        const double worldZ = m_Desc.WorldOrigin.Z + (static_cast<double>(z) + 0.5) * texelSizeZ;
        if (worldZ < minZ || worldZ > maxZ)
            continue;
        for (uint32_t x = tx0; x <= tx1; ++x)
        {
            const double worldX = m_Desc.WorldOrigin.X + (static_cast<double>(x) + 0.5) * texelSizeX;
            if (worldX < minX || worldX > maxX)
                continue;
            ApplyTexel(x, z, targetValue, changed);
        }
    }
    return changed;
}

bool TerrainHoleMask::StampCircle(const Mathematics::WorldPosition& center, double radiusMeters, bool cutout)
{
    if (!IsInitialized() || !IsFinitePointXZ(center) || !std::isfinite(radiusMeters) || !(radiusMeters > 0.0))
        return false;

    uint32_t tx0 = 0u, tz0 = 0u, tx1 = 0u, tz1 = 0u;
    if (!ValidateWorldToTexelBounds(center.X - radiusMeters, center.Z - radiusMeters,
                                    center.X + radiusMeters, center.Z + radiusMeters,
                                    tx0, tz0, tx1, tz1))
    {
        return false;
    }

    const double texelSizeX = m_Desc.SizeX / static_cast<double>(m_Desc.Width);
    const double texelSizeZ = m_Desc.SizeZ / static_cast<double>(m_Desc.Height);
    const double radiusSq = radiusMeters * radiusMeters;
    const uint8_t targetValue = cutout ? kCutoutValue : kSolidValue;
    bool changed = false;

    for (uint32_t z = tz0; z <= tz1; ++z)
    {
        const double worldZ = m_Desc.WorldOrigin.Z + (static_cast<double>(z) + 0.5) * texelSizeZ;
        const double dz = worldZ - center.Z;
        for (uint32_t x = tx0; x <= tx1; ++x)
        {
            const double worldX = m_Desc.WorldOrigin.X + (static_cast<double>(x) + 0.5) * texelSizeX;
            const double dx = worldX - center.X;
            if (dx * dx + dz * dz <= radiusSq)
                ApplyTexel(x, z, targetValue, changed);
        }
    }
    return changed;
}

bool TerrainHoleMask::StampCapsulePortal(const Mathematics::WorldPosition& startWorld,
                                         const Mathematics::WorldPosition& endWorld,
                                         double radiusMeters, bool cutout)
{
    if (!IsInitialized() || !IsFinitePointXZ(startWorld) || !IsFinitePointXZ(endWorld) ||
        !std::isfinite(radiusMeters) || !(radiusMeters > 0.0))
    {
        return false;
    }

    const double minX = std::min(startWorld.X, endWorld.X) - radiusMeters;
    const double maxX = std::max(startWorld.X, endWorld.X) + radiusMeters;
    const double minZ = std::min(startWorld.Z, endWorld.Z) - radiusMeters;
    const double maxZ = std::max(startWorld.Z, endWorld.Z) + radiusMeters;

    uint32_t tx0 = 0u, tz0 = 0u, tx1 = 0u, tz1 = 0u;
    if (!ValidateWorldToTexelBounds(minX, minZ, maxX, maxZ, tx0, tz0, tx1, tz1))
        return false;

    const double texelSizeX = m_Desc.SizeX / static_cast<double>(m_Desc.Width);
    const double texelSizeZ = m_Desc.SizeZ / static_cast<double>(m_Desc.Height);
    const double radiusSq = radiusMeters * radiusMeters;
    const uint8_t targetValue = cutout ? kCutoutValue : kSolidValue;
    bool changed = false;

    for (uint32_t z = tz0; z <= tz1; ++z)
    {
        const double worldZ = m_Desc.WorldOrigin.Z + (static_cast<double>(z) + 0.5) * texelSizeZ;
        for (uint32_t x = tx0; x <= tx1; ++x)
        {
            const double worldX = m_Desc.WorldOrigin.X + (static_cast<double>(x) + 0.5) * texelSizeX;
            if (DistanceSquaredPointToSegmentXZ(worldX, worldZ, startWorld.X, startWorld.Z,
                                                endWorld.X, endWorld.Z) <= radiusSq)
            {
                ApplyTexel(x, z, targetValue, changed);
            }
        }
    }
    return changed;
}

bool TerrainHoleMask::Clear(bool cutout)
{
    if (!IsInitialized())
        return false;
    const uint8_t targetValue = cutout ? kCutoutValue : kSolidValue;
    bool changed = false;
    for (uint32_t z = 0u; z < m_Desc.Height; ++z)
    {
        for (uint32_t x = 0u; x < m_Desc.Width; ++x)
            ApplyTexel(x, z, targetValue, changed);
    }
    return changed;
}

void TerrainHoleMask::MarkAllDirty()
{
    if (!IsInitialized())
        return;
    m_DirtyRegion.IncludeRect(0u, 0u, m_Desc.Width - 1u, m_Desc.Height - 1u);
}

bool TerrainHoleMask::SetTexel(uint32_t x, uint32_t z, uint8_t value)
{
    if (!IsInitialized() || x >= m_Desc.Width || z >= m_Desc.Height)
        return false;
    bool changed = false;
    ApplyTexel(x, z, value, changed);
    return changed;
}

uint8_t TerrainHoleMask::GetTexel(uint32_t x, uint32_t z) const
{
    if (!IsInitialized() || x >= m_Desc.Width || z >= m_Desc.Height)
        return kSolidValue;
    return m_Texels[static_cast<size_t>(z) * static_cast<size_t>(m_Desc.Width) + static_cast<size_t>(x)];
}

float TerrainHoleMask::SampleNormalizedAtUV(float u, float v) const
{
    return SampleBilinearNormalized(m_Texels, m_Desc.Width, m_Desc.Height,
                                    static_cast<double>(u), static_cast<double>(v));
}

float TerrainHoleMask::SampleNormalizedAtWorldXZ(double worldX, double worldZ) const
{
    if (!IsInitialized() || !std::isfinite(worldX) || !std::isfinite(worldZ))
        return 0.0f;
    const double u = (worldX - m_Desc.WorldOrigin.X) / m_Desc.SizeX;
    const double v = (worldZ - m_Desc.WorldOrigin.Z) / m_Desc.SizeZ;
    return SampleBilinearNormalized(m_Texels, m_Desc.Width, m_Desc.Height, u, v);
}

bool TerrainHoleMask::IsHoleAtWorldXZ(double worldX, double worldZ) const
{
    if (!IsInitialized() || m_CutoutTexelCount == 0u)
        return false;
    return SampleNormalizedAtWorldXZ(worldX, worldZ) >= m_Desc.Threshold;
}

Mathematics::Rect TerrainHoleMask::GetDirtyUvBounds() const
{
    if (m_DirtyRegion.IsEmpty() || !IsInitialized())
        return Mathematics::Rect{};
    const float invW = 1.0f / static_cast<float>(m_Desc.Width);
    const float invH = 1.0f / static_cast<float>(m_Desc.Height);
    return Mathematics::Rect::FromEdges(
        static_cast<float>(m_DirtyRegion.MinX) * invW,
        static_cast<float>(m_DirtyRegion.MinZ) * invH,
        static_cast<float>(m_DirtyRegion.MaxX + 1u) * invW,
        static_cast<float>(m_DirtyRegion.MaxZ + 1u) * invH);
}

CBTHoleMaskParams TerrainHoleMask::BuildShaderParams(bool enabled) const
{
    CBTHoleMaskParams params{};
    params.Threshold = m_Desc.Threshold;
    params.Enabled = (enabled && IsInitialized() && HasAnyCutout()) ? 1u : 0u;
    params.Width = m_Desc.Width;
    params.Height = m_Desc.Height;
    params.WorldOriginX = static_cast<float>(m_Desc.WorldOrigin.X);
    params.WorldOriginZ = static_cast<float>(m_Desc.WorldOrigin.Z);
    params.InvSizeX = m_Desc.SizeX > 0.0 ? static_cast<float>(1.0 / m_Desc.SizeX) : 0.0f;
    params.InvSizeZ = m_Desc.SizeZ > 0.0 ? static_cast<float>(1.0 / m_Desc.SizeZ) : 0.0f;
    return params;
}

bool TerrainHoleMask::EnsureGpuResources(Rendering::IDevice& device)
{
    if (!IsInitialized())
        return false;
    if (m_Device == &device && HasGpuResources() && m_StagingBuffer.IsValid())
        return true;

    ShutdownGpu();
    m_Device = &device;

    Rendering::TextureDesc td{};
    td.width = m_Desc.Width;
    td.height = m_Desc.Height;
    td.format = static_cast<uint32_t>(Rendering::TextureFormat::R8_UNORM);
    td.usage = static_cast<uint32_t>(Rendering::TextureUsage::ShaderResource) |
               static_cast<uint32_t>(Rendering::TextureUsage::TransferDst);
    td.persistent = true;
    td.initialState = Rendering::ResourceState::ShaderResource;
    td.debugName = "CBT.HoleMask";
    m_GpuTexture = device.CreateTexture(td);

    m_GpuSampler = device.CreateSampler(Rendering::SamplerDesc::MaterialLinearClamp("CBT.HoleMaskSampler"));

    const size_t maxRowPitch = Rendering::Utils::AlignUp(static_cast<size_t>(m_Desc.Width), kRowPitchAlign);
    m_StagingSlotBytes = Rendering::Utils::AlignUp(maxRowPitch * static_cast<size_t>(m_Desc.Height), kStagingOffsetAlign);
    Rendering::BufferDesc staging{};
    staging.size = m_StagingSlotBytes * static_cast<size_t>(kCBTFrameParamsRing);
    staging.usage = static_cast<uint32_t>(Rendering::BufferUsage::TransferSrc);
    staging.memoryUsage = Rendering::BufferMemoryUsage::Upload;
    staging.persistent = true;
    staging.debugName = "CBT.HoleMaskStaging";
    m_StagingBuffer = device.CreateBuffer(staging);

    if (!m_GpuTexture.IsValid() || !m_GpuSampler.IsValid() || !m_StagingBuffer.IsValid())
    {
        ShutdownGpu();
        return false;
    }

    MarkAllDirty();
    return true;
}

void TerrainHoleMask::ShutdownGpu()
{
    if (m_Device)
    {
        if (m_StagingBuffer.IsValid())
            m_Device->DestroyBuffer(m_StagingBuffer);
        if (m_GpuSampler.IsValid())
            m_Device->DestroySampler(m_GpuSampler);
        if (m_GpuTexture.IsValid())
            m_Device->DestroyTexture(m_GpuTexture);
    }
    m_Device = nullptr;
    m_GpuTexture = {};
    m_GpuSampler = {};
    m_StagingBuffer = {};
    m_StagingSlotBytes = 0u;
}

void TerrainHoleMask::ReprovisionAfterDeviceRebuild()
{
    m_Device = nullptr;
    m_GpuTexture = {};
    m_GpuSampler = {};
    m_StagingBuffer = {};
    m_StagingSlotBytes = 0u;
    if (IsInitialized())
        MarkAllDirty();
}

bool TerrainHoleMask::PackDirtyRegion(uint32_t slot, size_t& outOffsetBytes, size_t& outRowPitchBytes,
                                      uint32_t& outMinX, uint32_t& outMinZ,
                                      uint32_t& outWidth, uint32_t& outHeight) const
{
    if (!m_Device || !m_StagingBuffer.IsValid() || m_DirtyRegion.IsEmpty() || !IsInitialized())
        return false;

    outMinX = m_DirtyRegion.MinX;
    outMinZ = m_DirtyRegion.MinZ;
    outWidth = m_DirtyRegion.Width();
    outHeight = m_DirtyRegion.Height();
    outRowPitchBytes = Rendering::Utils::AlignUp(static_cast<size_t>(outWidth), kRowPitchAlign);
    outOffsetBytes = static_cast<size_t>(slot) * m_StagingSlotBytes;

    void* mapped = m_Device->MapBuffer(m_StagingBuffer);
    if (!mapped)
        return false;

    auto* dst = static_cast<uint8_t*>(mapped) + outOffsetBytes;
    for (uint32_t row = 0u; row < outHeight; ++row)
    {
        const size_t srcIndex = static_cast<size_t>(outMinZ + row) * static_cast<size_t>(m_Desc.Width) +
                                static_cast<size_t>(outMinX);
        std::memcpy(dst + static_cast<size_t>(row) * outRowPitchBytes,
                    m_Texels.data() + srcIndex,
                    static_cast<size_t>(outWidth));
    }
    m_Device->UnmapBuffer(m_StagingBuffer);
    return true;
}

bool TerrainHoleMask::RecordDirtyUpload(Rendering::CommandList& commandList, uint32_t frameCounter)
{
    if (!HasGpuResources() || m_DirtyRegion.IsEmpty())
        return false;

    const uint32_t slot = CBTFrameRingSlot(frameCounter);
    size_t offsetBytes = 0u;
    size_t rowPitchBytes = 0u;
    uint32_t minX = 0u, minZ = 0u, width = 0u, height = 0u;
    if (!PackDirtyRegion(slot, offsetBytes, rowPitchBytes, minX, minZ, width, height))
        return false;

    commandList.CopyBufferToTextureSubresource(
        m_StagingBuffer, m_GpuTexture, 0u, 0u, width, height,
        offsetBytes, rowPitchBytes, 1u, 0u, minX, minZ,
        Rendering::ResourceState::ShaderResource);
    commandList.Barrier(Rendering::ResourceBarrier::CreateTextureBarrier(
        m_GpuTexture, Rendering::ResourceState::CopyDest, Rendering::ResourceState::ShaderResource));

    m_DirtyRegion.Clear();
    ++m_UploadCount;
    return true;
}

bool TerrainHoleMask::UploadDirtyImmediate(Rendering::IDevice& device)
{
    if (!EnsureGpuResources(device))
        return false;
    if (m_DirtyRegion.IsEmpty())
        return true;

    auto commandList = device.CreateCommandList(Rendering::IDevice::QueueType::Graphics);
    if (!commandList)
        return false;

    commandList->Begin();
    const bool recorded = RecordDirtyUpload(*commandList, 0u);
    commandList->End();
    if (!recorded)
        return false;

    std::vector<Rendering::CommandList*> lists{commandList.get()};
    device.ExecuteCommandLists(lists);
    device.WaitForIdle();
    return true;
}

} // namespace GameEngine::CBTTerrain
