#include "VoxelLighting.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace GameEngine::VoxelWorld
{
namespace
{

constexpr int kNeighborOffsets[6][3] = {
    {1, 0, 0},
    {-1, 0, 0},
    {0, 1, 0},
    {0, -1, 0},
    {0, 0, 1},
    {0, 0, -1}
};

constexpr int kSkyChannel = 3;

} // namespace

VoxelLightVolume::VoxelLightVolume(int sizeX, int sizeY, int sizeZ)
    : m_SizeX(std::max(1, sizeX)),
      m_SizeY(std::max(1, sizeY)),
      m_SizeZ(std::max(1, sizeZ))
{
    const std::size_t volume = static_cast<std::size_t>(m_SizeX) * m_SizeY * m_SizeZ;
    m_Opaque.assign(volume, 0);
    m_Emitters.assign(volume, LightColor{});
    m_Light.assign(volume, LightSample{});
    m_TopOpaqueY.assign(static_cast<std::size_t>(m_SizeX) * m_SizeZ, -1);
}

bool VoxelLightVolume::IsInBounds(int x, int y, int z) const noexcept
{
    return x >= 0 && x < m_SizeX &&
           y >= 0 && y < m_SizeY &&
           z >= 0 && z < m_SizeZ;
}

int VoxelLightVolume::TopOpaqueY(int x, int z) const noexcept
{
    return m_TopOpaqueY[static_cast<std::size_t>(x + z * m_SizeX)];
}

void VoxelLightVolume::RebuildHeightMap()
{
    for (int z = 0; z < m_SizeZ; ++z)
    {
        for (int x = 0; x < m_SizeX; ++x)
        {
            int top = -1;
            for (int y = m_SizeY - 1; y >= 0; --y)
            {
                if (m_Opaque[ToIndex(x, y, z)] != 0)
                {
                    top = y;
                    break;
                }
            }
            m_TopOpaqueY[static_cast<std::size_t>(x + z * m_SizeX)] = top;
        }
    }
}

void VoxelLightVolume::Clear(bool opaque)
{
    std::fill(m_Opaque.begin(), m_Opaque.end(), static_cast<std::uint8_t>(opaque ? 1 : 0));
    std::fill(m_Emitters.begin(), m_Emitters.end(), LightColor{});
    std::fill(m_Light.begin(), m_Light.end(), LightSample{});
    RebuildHeightMap();
}

void VoxelLightVolume::LoadFromChunk(const VoxelChunk& chunk, bool seedEmissiveVoxels)
{
    m_SizeX = kChunkSize;
    m_SizeY = kChunkSize;
    m_SizeZ = kChunkSize;
    const std::size_t volume = static_cast<std::size_t>(kChunkVolume);
    m_Opaque.assign(volume, 0);
    m_Emitters.assign(volume, LightColor{});
    m_Light.assign(volume, LightSample{});
    m_TopOpaqueY.assign(static_cast<std::size_t>(kChunkSize * kChunkSize), -1);

    for (int z = 0; z < kChunkSize; ++z)
    {
        for (int y = 0; y < kChunkSize; ++y)
        {
            for (int x = 0; x < kChunkSize; ++x)
            {
                const VoxelMaterialId mat = chunk.Get(x, y, z);
                const std::size_t idx = ToIndex(x, y, z);
                if (mat == kMaterialEmissive && seedEmissiveVoxels)
                {
                    // Emissive lamps act as transparent bright warm light sources.
                    m_Opaque[idx] = 0;
                    m_Emitters[idx] = kDefaultEmissiveLight;
                }
                else if (mat != kMaterialAir)
                {
                    m_Opaque[idx] = 1;
                }
            }
        }
    }

    RecomputeAll();
}

bool VoxelLightVolume::IsOpaque(int x, int y, int z) const noexcept
{
    if (!IsInBounds(x, y, z))
        return true;
    return m_Opaque[ToIndex(x, y, z)] != 0;
}

LightColor VoxelLightVolume::GetEmitter(int x, int y, int z) const noexcept
{
    if (!IsInBounds(x, y, z))
        return {};
    return m_Emitters[ToIndex(x, y, z)];
}

LightSample VoxelLightVolume::GetLight(int x, int y, int z) const noexcept
{
    if (!IsInBounds(x, y, z))
        return {};
    return m_Light[ToIndex(x, y, z)];
}

void VoxelLightVolume::PropagateChannel(int channel, std::vector<Coord>& queue)
{
    std::size_t head = 0;
    while (head < queue.size())
    {
        const Coord cur = queue[head++];
        const std::uint8_t curVal = m_Light[ToIndex(cur.X, cur.Y, cur.Z)].Channel(channel);
        if (curVal <= 1)
            continue;

        for (int n = 0; n < 6; ++n)
        {
            const int nx = cur.X + kNeighborOffsets[n][0];
            const int ny = cur.Y + kNeighborOffsets[n][1];
            const int nz = cur.Z + kNeighborOffsets[n][2];
            if (!IsInBounds(nx, ny, nz))
                continue;

            const std::size_t nIdx = ToIndex(nx, ny, nz);
            if (m_Opaque[nIdx] != 0)
                continue;

            const std::uint8_t propagated = static_cast<std::uint8_t>(curVal - 1);
            if (propagated > m_Light[nIdx].Channel(channel))
            {
                m_Light[nIdx].SetChannel(channel, propagated);
                queue.push_back({nx, ny, nz});
            }
        }
    }
}

void VoxelLightVolume::RemoveAndReseedChannel(int channel, int startX, int startY, int startZ, std::uint8_t oldLevel)
{
    if (oldLevel == 0)
        return;

    std::vector<RemovalNode> removeQueue;
    std::vector<Coord> reseedQueue;

    m_Light[ToIndex(startX, startY, startZ)].SetChannel(channel, 0);
    removeQueue.push_back({startX, startY, startZ, oldLevel});

    std::size_t head = 0;
    while (head < removeQueue.size())
    {
        const RemovalNode cur = removeQueue[head++];
        for (int n = 0; n < 6; ++n)
        {
            const int nx = cur.X + kNeighborOffsets[n][0];
            const int ny = cur.Y + kNeighborOffsets[n][1];
            const int nz = cur.Z + kNeighborOffsets[n][2];
            if (!IsInBounds(nx, ny, nz))
                continue;

            const std::size_t nIdx = ToIndex(nx, ny, nz);
            const std::uint8_t nVal = m_Light[nIdx].Channel(channel);
            if (nVal == 0)
                continue;

            if (nVal < cur.OldLevel)
            {
                m_Light[nIdx].SetChannel(channel, 0);
                removeQueue.push_back({nx, ny, nz, nVal});
            }
            else
            {
                reseedQueue.push_back({nx, ny, nz});
            }
        }
    }

    // Re-seed any surviving emitters inside the cleared region (crucial for overlapping lights).
    if (channel < kSkyChannel)
    {
        for (const RemovalNode& cleared : removeQueue)
        {
            const std::size_t idx = ToIndex(cleared.X, cleared.Y, cleared.Z);
            if (m_Opaque[idx] != 0)
                continue;
            const LightColor em = m_Emitters[idx];
            const std::uint8_t emitLevel = (channel == 0) ? em.Red : ((channel == 1) ? em.Green : em.Blue);
            if (emitLevel > m_Light[idx].Channel(channel))
            {
                m_Light[idx].SetChannel(channel, emitLevel);
                reseedQueue.push_back({cleared.X, cleared.Y, cleared.Z});
            }
        }
    }

    PropagateChannel(channel, reseedQueue);
}

void VoxelLightVolume::RecomputeSkyLight()
{
    RebuildHeightMap();
    for (LightSample& sample : m_Light)
        sample.Sky = 0;

    std::vector<Coord> queue;
    for (int z = 0; z < m_SizeZ; ++z)
    {
        for (int x = 0; x < m_SizeX; ++x)
        {
            const int top = TopOpaqueY(x, z);
            for (int y = m_SizeY - 1; y > top; --y)
            {
                m_Light[ToIndex(x, y, z)].Sky = kMaxLightLevel;
                queue.push_back({x, y, z});
            }
        }
    }

    PropagateChannel(kSkyChannel, queue);
}

void VoxelLightVolume::SetOpaque(int x, int y, int z, bool opaque)
{
    if (!IsInBounds(x, y, z))
        return;

    const std::size_t idx = ToIndex(x, y, z);
    const bool wasOpaque = (m_Opaque[idx] != 0);
    if (wasOpaque == opaque)
        return;

    const LightSample prev = m_Light[idx];
    m_Opaque[idx] = static_cast<std::uint8_t>(opaque ? 1 : 0);

    if (opaque)
    {
        // Clear RGB block channels starting from this newly blocked cell.
        for (int ch = 0; ch < 3; ++ch)
        {
            if (prev.Channel(ch) > 0)
                RemoveAndReseedChannel(ch, x, y, z, prev.Channel(ch));
        }

        // Update sky light cleanly using exact column occlusion + destructive BFS removal.
        const int prevTop = TopOpaqueY(x, z);
        if (y > prevTop)
        {
            m_TopOpaqueY[static_cast<std::size_t>(x + z * m_SizeX)] = y;
            std::vector<RemovalNode> removeQueue;
            std::vector<Coord> reseedQueue;

            for (int cy = y; cy > prevTop; --cy)
            {
                const std::size_t cIdx = ToIndex(x, cy, z);
                const std::uint8_t oldSky = m_Light[cIdx].Sky;
                if (oldSky > 0)
                {
                    m_Light[cIdx].Sky = 0;
                    removeQueue.push_back({x, cy, z, oldSky});
                }
            }

            std::size_t head = 0;
            while (head < removeQueue.size())
            {
                const RemovalNode cur = removeQueue[head++];
                for (int n = 0; n < 6; ++n)
                {
                    const int nx = cur.X + kNeighborOffsets[n][0];
                    const int ny = cur.Y + kNeighborOffsets[n][1];
                    const int nz = cur.Z + kNeighborOffsets[n][2];
                    if (!IsInBounds(nx, ny, nz))
                        continue;

                    const std::size_t nIdx = ToIndex(nx, ny, nz);
                    const std::uint8_t nVal = m_Light[nIdx].Sky;
                    if (nVal == 0)
                        continue;

                    if (nVal < cur.OldLevel)
                    {
                        m_Light[nIdx].Sky = 0;
                        removeQueue.push_back({nx, ny, nz, nVal});
                    }
                    else
                    {
                        reseedQueue.push_back({nx, ny, nz});
                    }
                }
            }

            PropagateChannel(kSkyChannel, reseedQueue);
        }
        else if (prev.Sky > 0)
        {
            RemoveAndReseedChannel(kSkyChannel, x, y, z, prev.Sky);
        }
    }
    else
    {
        // Cell opened: re-propagate RGB from neighbors + any emitter inside this cell.
        const LightColor em = m_Emitters[idx];
        for (int ch = 0; ch < 3; ++ch)
        {
            std::vector<Coord> queue;
            const std::uint8_t emitVal = (ch == 0) ? em.Red : ((ch == 1) ? em.Green : em.Blue);
            if (emitVal > 0)
            {
                m_Light[idx].SetChannel(ch, emitVal);
                queue.push_back({x, y, z});
            }
            for (int n = 0; n < 6; ++n)
            {
                const int nx = x + kNeighborOffsets[n][0];
                const int ny = y + kNeighborOffsets[n][1];
                const int nz = z + kNeighborOffsets[n][2];
                if (IsInBounds(nx, ny, nz) && m_Light[ToIndex(nx, ny, nz)].Channel(ch) > 1)
                    queue.push_back({nx, ny, nz});
            }
            PropagateChannel(ch, queue);
        }

        // Open cell sky light: if this was the top blocker, extend full sky light downward.
        const int prevTop = TopOpaqueY(x, z);
        if (y == prevTop)
        {
            int newTop = -1;
            for (int cy = y - 1; cy >= 0; --cy)
            {
                if (m_Opaque[ToIndex(x, cy, z)] != 0)
                {
                    newTop = cy;
                    break;
                }
            }
            m_TopOpaqueY[static_cast<std::size_t>(x + z * m_SizeX)] = newTop;

            std::vector<Coord> skyQueue;
            for (int cy = y; cy > newTop; --cy)
            {
                m_Light[ToIndex(x, cy, z)].Sky = kMaxLightLevel;
                skyQueue.push_back({x, cy, z});
            }
            PropagateChannel(kSkyChannel, skyQueue);
        }
        else
        {
            std::vector<Coord> skyQueue;
            for (int n = 0; n < 6; ++n)
            {
                const int nx = x + kNeighborOffsets[n][0];
                const int ny = y + kNeighborOffsets[n][1];
                const int nz = z + kNeighborOffsets[n][2];
                if (IsInBounds(nx, ny, nz) && m_Light[ToIndex(nx, ny, nz)].Sky > 1)
                    skyQueue.push_back({nx, ny, nz});
            }
            PropagateChannel(kSkyChannel, skyQueue);
        }
    }
}

void VoxelLightVolume::SetEmitter(int x, int y, int z, LightColor emission)
{
    if (!IsInBounds(x, y, z))
        return;

    emission.Red = std::min(emission.Red, kMaxLightLevel);
    emission.Green = std::min(emission.Green, kMaxLightLevel);
    emission.Blue = std::min(emission.Blue, kMaxLightLevel);

    const std::size_t idx = ToIndex(x, y, z);
    const LightColor prevEmitter = m_Emitters[idx];
    if (prevEmitter == emission)
        return;

    m_Emitters[idx] = emission;
    if (m_Opaque[idx] != 0)
        return;

    const std::uint8_t prevVals[3] = {prevEmitter.Red, prevEmitter.Green, prevEmitter.Blue};
    const std::uint8_t nextVals[3] = {emission.Red, emission.Green, emission.Blue};

    for (int ch = 0; ch < 3; ++ch)
    {
        if (nextVals[ch] < prevVals[ch])
        {
            const std::uint8_t oldLight = m_Light[idx].Channel(ch);
            RemoveAndReseedChannel(ch, x, y, z, oldLight);
            if (nextVals[ch] > m_Light[idx].Channel(ch))
            {
                m_Light[idx].SetChannel(ch, nextVals[ch]);
                std::vector<Coord> queue{{x, y, z}};
                PropagateChannel(ch, queue);
            }
        }
        else if (nextVals[ch] > m_Light[idx].Channel(ch))
        {
            m_Light[idx].SetChannel(ch, nextVals[ch]);
            std::vector<Coord> queue{{x, y, z}};
            PropagateChannel(ch, queue);
        }
    }
}

void VoxelLightVolume::RemoveEmitter(int x, int y, int z)
{
    SetEmitter(x, y, z, LightColor{});
}

void VoxelLightVolume::InjectEmissiveVoxel(int x, int y, int z, LightColor emission)
{
    if (!IsInBounds(x, y, z))
        return;

    if (IsOpaque(x, y, z))
        SetOpaque(x, y, z, false);
    SetEmitter(x, y, z, emission);
}

void VoxelLightVolume::RemoveEmissiveVoxel(int x, int y, int z, bool replaceWithOpaque)
{
    if (!IsInBounds(x, y, z))
        return;

    RemoveEmitter(x, y, z);
    if (replaceWithOpaque)
        SetOpaque(x, y, z, true);
}

void VoxelLightVolume::InjectEmissiveCluster(std::span<const Mathematics::Vector3Int> positions,
                                             LightColor emission)
{
    emission.Red = std::min(emission.Red, kMaxLightLevel);
    emission.Green = std::min(emission.Green, kMaxLightLevel);
    emission.Blue = std::min(emission.Blue, kMaxLightLevel);

    std::array<std::vector<Coord>, 3> queues;
    const std::array<std::uint8_t, 3> targetLevels = {emission.Red, emission.Green, emission.Blue};

    for (const Mathematics::Vector3Int& position : positions)
    {
        if (!IsInBounds(position.X, position.Y, position.Z))
            continue;

        if (IsOpaque(position.X, position.Y, position.Z))
            SetOpaque(position.X, position.Y, position.Z, false);

        const std::size_t cellIndex = ToIndex(position.X, position.Y, position.Z);
        const LightColor previous = m_Emitters[cellIndex];
        const bool needsDimming = emission.Red < previous.Red ||
                                  emission.Green < previous.Green ||
                                  emission.Blue < previous.Blue;
        if (needsDimming)
        {
            SetEmitter(position.X, position.Y, position.Z, emission);
            continue;
        }

        m_Emitters[cellIndex] = emission;
        for (int channel = 0; channel < 3; ++channel)
        {
            if (targetLevels[channel] > m_Light[cellIndex].Channel(channel))
            {
                m_Light[cellIndex].SetChannel(channel, targetLevels[channel]);
                queues[channel].push_back({position.X, position.Y, position.Z});
            }
        }
    }

    for (std::size_t channel = 0; channel < 3; ++channel)
    {
        if (!queues[channel].empty())
            PropagateChannel(static_cast<int>(channel), queues[channel]);
    }
}

void VoxelLightVolume::RecomputeAll()
{
    std::fill(m_Light.begin(), m_Light.end(), LightSample{});

    for (int ch = 0; ch < 3; ++ch)
    {
        std::vector<Coord> queue;
        for (int z = 0; z < m_SizeZ; ++z)
        {
            for (int y = 0; y < m_SizeY; ++y)
            {
                for (int x = 0; x < m_SizeX; ++x)
                {
                    const std::size_t idx = ToIndex(x, y, z);
                    if (m_Opaque[idx] != 0)
                        continue;
                    const LightColor em = m_Emitters[idx];
                    const std::uint8_t val = std::min(
                        kMaxLightLevel,
                        (ch == 0) ? em.Red : ((ch == 1) ? em.Green : em.Blue));
                    if (val > 0)
                    {
                        m_Light[idx].SetChannel(ch, val);
                        queue.push_back({x, y, z});
                    }
                }
            }
        }
        PropagateChannel(ch, queue);
    }

    RecomputeSkyLight();
}

LightSampleFloat VoxelLightVolume::SampleTrilinear(const Mathematics::Vector3& position) const noexcept
{
    const auto sanitize = [](float v, float fallback) noexcept {
        return std::isfinite(v) ? v : fallback;
    };

    const float px = std::clamp(sanitize(position.x, 0.0f) - 0.5f, 0.0f, static_cast<float>(m_SizeX - 1));
    const float py = std::clamp(sanitize(position.y, 0.0f) - 0.5f, 0.0f, static_cast<float>(m_SizeY - 1));
    const float pz = std::clamp(sanitize(position.z, 0.0f) - 0.5f, 0.0f, static_cast<float>(m_SizeZ - 1));

    const int x0 = static_cast<int>(std::floor(px));
    const int y0 = static_cast<int>(std::floor(py));
    const int z0 = static_cast<int>(std::floor(pz));
    const int x1 = std::min(x0 + 1, m_SizeX - 1);
    const int y1 = std::min(y0 + 1, m_SizeY - 1);
    const int z1 = std::min(z0 + 1, m_SizeZ - 1);

    const float tx = px - static_cast<float>(x0);
    const float ty = py - static_cast<float>(y0);
    const float tz = pz - static_cast<float>(z0);

    const float invNorm = 1.0f / static_cast<float>(kMaxLightLevel);
    const auto blendChannel = [&](int ch) noexcept -> float {
        const float c000 = static_cast<float>(GetLight(x0, y0, z0).Channel(ch));
        const float c100 = static_cast<float>(GetLight(x1, y0, z0).Channel(ch));
        const float c010 = static_cast<float>(GetLight(x0, y1, z0).Channel(ch));
        const float c110 = static_cast<float>(GetLight(x1, y1, z0).Channel(ch));
        const float c001 = static_cast<float>(GetLight(x0, y0, z1).Channel(ch));
        const float c101 = static_cast<float>(GetLight(x1, y0, z1).Channel(ch));
        const float c011 = static_cast<float>(GetLight(x0, y1, z1).Channel(ch));
        const float c111 = static_cast<float>(GetLight(x1, y1, z1).Channel(ch));

        const float c00 = c000 + (c100 - c000) * tx;
        const float c10 = c010 + (c110 - c010) * tx;
        const float c01 = c001 + (c101 - c001) * tx;
        const float c11 = c011 + (c111 - c011) * tx;
        const float c0 = c00 + (c10 - c00) * ty;
        const float c1 = c01 + (c11 - c01) * ty;
        return (c0 + (c1 - c0) * tz) * invNorm;
    };

    return {
        blendChannel(0),
        blendChannel(1),
        blendChannel(2),
        blendChannel(3)
    };
}

std::size_t VoxelLightVolume::CountIlluminatedVoxels() const noexcept
{
    std::size_t count = 0;
    for (const LightSample& sample : m_Light)
    {
        if (sample.IsIlluminated())
            ++count;
    }
    return count;
}

std::size_t VoxelLightVolume::CountBlockLitVoxels() const noexcept
{
    std::size_t count = 0;
    for (const LightSample& sample : m_Light)
    {
        if (sample.Red > 0 || sample.Green > 0 || sample.Blue > 0)
            ++count;
    }
    return count;
}

std::size_t VoxelLightVolume::CountSkyLitVoxels() const noexcept
{
    std::size_t count = 0;
    for (const LightSample& sample : m_Light)
    {
        if (sample.Sky > 0)
            ++count;
    }
    return count;
}

} // namespace GameEngine::VoxelWorld
