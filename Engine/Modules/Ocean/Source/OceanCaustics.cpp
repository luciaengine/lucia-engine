#include "Ocean/OceanCaustics.h"

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace GameEngine::Ocean
{

using namespace ::GameEngine::Rendering;

namespace
{

struct CellHash
{
    float OffsetX;
    float OffsetY;
};

constexpr size_t kCoarsePeriod = 6;
constexpr size_t kFinePeriod = 11;

template <size_t Period>
using CellGrid = std::array<std::array<CellHash, Period>, Period>;

// Each octave repeats the same feature points across the tile. Hash each cell once.
template <size_t Period>
CellGrid<Period> BuildCellGrid()
{
    CellGrid<Period> cells;
    for (size_t y = 0; y < Period; ++y)
    {
        for (size_t x = 0; x < Period; ++x)
        {
            const float fx = static_cast<float>(x);
            const float fy = static_cast<float>(y);
            const float a = std::sin(fx * 127.1f + fy * 311.7f) * 43758.5453f;
            const float b = std::sin(fx * 269.5f + fy * 183.3f) * 43758.5453f;
            cells[y][x] = {Math::Fract(a), Math::Fract(b)};
        }
    }
    return cells;
}

// The difference between the two shortest distances is zero on a cell edge.
template <size_t Period>
float VoronoiEdge(float px, float py, const CellGrid<Period>& cells)
{
    constexpr int period = static_cast<int>(Period);
    const int ix = static_cast<int>(std::floor(px));
    const int iy = static_cast<int>(std::floor(py));
    const float fx = px - static_cast<float>(ix);
    const float fy = py - static_cast<float>(iy);

    float f1 = 1.0e9f;
    float f2 = 1.0e9f;
    for (int oy = -1; oy <= 1; ++oy)
    {
        const auto& row = cells[(iy + oy + period) % period];
        for (int ox = -1; ox <= 1; ++ox)
        {
            const CellHash h = row[(ix + ox + period) % period];
            const float rx = static_cast<float>(ox) + h.OffsetX - fx;
            const float ry = static_cast<float>(oy) + h.OffsetY - fy;
            const float d = rx * rx + ry * ry;
            if (d < f1)
            {
                f2 = f1;
                f1 = d;
            }
            else if (d < f2)
            {
                f2 = d;
            }
        }
    }
    // Edge band: small where F1≈F2 (on the ridge between two cells). Convert into
    // a thin bright filament with a smooth falloff.
    const float edge = std::sqrt(f2) - std::sqrt(f1);
    float ridge = 1.0f - edge / 0.35f; // 1 on the ridge, ramps to 0 away from it
    if (ridge < 0.0f)
        ridge = 0.0f;
    return ridge * ridge; // sharpen the filament
}

// Two octaves of the Voronoi edge at different scales/phases, the way real
// caustics overlap multiple focusing scales. Both octaves wrap (tileable).
float CausticIntensity(float u, float v, const CellGrid<kCoarsePeriod>& coarse, const CellGrid<kFinePeriod>& fine)
{
    const float a = VoronoiEdge(u * kCoarsePeriod, v * kCoarsePeriod, coarse);
    const float b = VoronoiEdge(u * kFinePeriod + 3.0f, v * kFinePeriod + 7.0f, fine);
    float c = a * 0.7f + b * 0.55f;
    if (c > 1.0f)
        c = 1.0f;
    return c;
}

// The distortion normal depends on three periodic terms. Sample each column,
// row and diagonal once, including a one-texel border for central differences.
template <uint32_t Resolution>
struct DistortionField
{
    std::array<float, Resolution + 2> SineX;
    std::array<float, Resolution + 2> CosineY;
    std::array<float, 2 * Resolution + 3> SineXY;

    explicit DistortionField(float texel)
    {
        constexpr float tau = 6.2831853f;
        for (uint32_t i = 0; i < SineX.size(); ++i)
        {
            const float axis = (static_cast<float>(i) - 0.5f) * texel;
            SineX[i] = std::sin(axis * tau * 2.0f);
            CosineY[i] = std::cos(axis * tau * 3.0f);
        }
        for (uint32_t i = 0; i < SineXY.size(); ++i)
        {
            const float diagonal = (static_cast<float>(i) - 1.0f) * texel;
            SineXY[i] = std::sin(diagonal * tau * 2.0f);
        }
    }

    float Sample(uint32_t x, uint32_t y) const
    {
        return 0.5f + 0.25f * SineX[x] * CosineY[y] + 0.25f * SineXY[x + y];
    }
};

// Box-downsample one RGBA8 mip level into the next. Tileable content means a
// straight 2x2 average is correct (no edge clamp needed for wrap sampling).
void DownsampleMip(const std::vector<uint8_t>& src, uint32_t srcW, uint32_t /*srcH*/,
                   std::vector<uint8_t>& dst, uint32_t dstW, uint32_t dstH)
{
    dst.resize(static_cast<size_t>(dstW) * dstH * 4u);
    for (uint32_t y = 0; y < dstH; ++y)
    {
        for (uint32_t x = 0; x < dstW; ++x)
        {
            const uint32_t sx = x * 2u;
            const uint32_t sy = y * 2u;
            for (uint32_t ch = 0; ch < 4u; ++ch)
            {
                const uint32_t s00 = src[(static_cast<size_t>(sy) * srcW + sx) * 4u + ch];
                const uint32_t s10 = src[(static_cast<size_t>(sy) * srcW + (sx + 1u)) * 4u + ch];
                const uint32_t s01 = src[(static_cast<size_t>(sy + 1u) * srcW + sx) * 4u + ch];
                const uint32_t s11 = src[(static_cast<size_t>(sy + 1u) * srcW + (sx + 1u)) * 4u + ch];
                dst[(static_cast<size_t>(y) * dstW + x) * 4u + ch] =
                    static_cast<uint8_t>((s00 + s10 + s01 + s11 + 2u) / 4u);
            }
        }
    }
}

uint32_t MipCount(uint32_t resolution)
{
    uint32_t mips = 1;
    while (resolution > 1u)
    {
        resolution >>= 1u;
        ++mips;
    }
    return mips;
}

} // namespace

bool OceanCaustics::Initialize(::GameEngine::Rendering::IDevice* device)
{
    if (m_Ready)
        return true;
    if (!device)
        return false;

    const uint32_t res = kResolution;
    const uint32_t mipLevels = MipCount(res);

    // --- Generate the base mip on the CPU ---
    // R,G = distortion normal (xy, [0,1]-encoded). B = caustic intensity. A = 255.
    std::vector<uint8_t> base(static_cast<size_t>(res) * res * 4u);
    const float texel = 1.0f / static_cast<float>(res);
    const auto coarse = BuildCellGrid<kCoarsePeriod>();
    const auto fine = BuildCellGrid<kFinePeriod>();
    const DistortionField<kResolution> distortion(texel);
    for (uint32_t y = 0; y < res; ++y)
    {
        for (uint32_t x = 0; x < res; ++x)
        {
            const float u = (static_cast<float>(x) + 0.5f) * texel;
            const float v = (static_cast<float>(y) + 0.5f) * texel;

            const float caustic = CausticIntensity(u, v, coarse, fine);

            // The one-texel border puts the center at (x + 1, y + 1).
            const float du = distortion.Sample(x + 2, y + 1) - distortion.Sample(x, y + 1);
            const float dv = distortion.Sample(x + 1, y + 2) - distortion.Sample(x + 1, y);
            const float nx = -du * 4.0f;
            const float ny = -dv * 4.0f;
            const float ex = 0.5f + 0.5f * std::fmax(-1.0f, std::fmin(1.0f, nx));
            const float ey = 0.5f + 0.5f * std::fmax(-1.0f, std::fmin(1.0f, ny));

            const size_t idx = (static_cast<size_t>(y) * res + x) * 4u;
            base[idx + 0] = static_cast<uint8_t>(ex * 255.0f + 0.5f);
            base[idx + 1] = static_cast<uint8_t>(ey * 255.0f + 0.5f);
            base[idx + 2] = static_cast<uint8_t>(caustic * 255.0f + 0.5f);
            base[idx + 3] = 255u;
        }
    }

    // --- Build the full mip chain on the CPU (no GPU GenerateMips API) ---
    std::vector<std::vector<uint8_t>> mips;
    mips.reserve(mipLevels);
    mips.push_back(std::move(base));
    uint32_t mw = res;
    uint32_t mh = res;
    for (uint32_t m = 1; m < mipLevels; ++m)
    {
        const uint32_t nw = std::max(1u, mw >> 1u);
        const uint32_t nh = std::max(1u, mh >> 1u);
        std::vector<uint8_t> next;
        DownsampleMip(mips[m - 1], mw, mh, next, nw, nh);
        mips.push_back(std::move(next));
        mw = nw;
        mh = nh;
    }

    // --- Create the GPU texture (RGBA8, full mip chain, sampleable) ---
    TextureDesc td{};
    td.width = res;
    td.height = res;
    td.depth = 1;
    td.mipLevels = mipLevels;
    td.arrayLayers = 1;
    td.sampleCount = 1;
    td.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    td.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
    td.initialState = ResourceState::Undefined;
    td.debugName = "Ocean_Caustics";
    m_Texture = device->CreateTexture(td);
    if (!m_Texture.IsValid())
    {
        Logger::Log::Warning("OceanCaustics: texture creation failed; caustics disabled");
        return false;
    }

    // --- Upload each mip subresource via transient staging buffers ---
    struct MipStaging
    {
        BufferHandle Buffer;
        uint32_t Width;
        uint32_t Height;
        size_t RowPitch;
    };
    std::vector<MipStaging> staging(mipLevels);
    uint32_t lw = res;
    uint32_t lh = res;
    for (uint32_t m = 0; m < mipLevels; ++m)
    {
        const size_t rowPitch = static_cast<size_t>(lw) * 4u;
        const size_t size = rowPitch * lh;
        staging[m].Buffer = device->CreateUploadBuffer(size, "Ocean_Caustics_Staging");
        if (staging[m].Buffer.IsValid())
            device->UpdateBuffer(staging[m].Buffer, 0, size, mips[m].data());
        staging[m].Width = lw;
        staging[m].Height = lh;
        staging[m].RowPitch = rowPitch;
        lw = std::max(1u, lw >> 1u);
        lh = std::max(1u, lh >> 1u);
    }

    auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
    cl->Begin();
    // Transition the whole mip chain (levelCount = mipLevels), not just mip 0.
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(m_Texture, ResourceState::Undefined,
                                                      ResourceState::CopyDest, 0u, mipLevels));
    for (uint32_t m = 0; m < mipLevels; ++m)
    {
        if (!staging[m].Buffer.IsValid())
            continue;
        cl->CopyBufferToTextureSubresource(staging[m].Buffer, m_Texture, m, 0, staging[m].Width,
                                           staging[m].Height, 0, staging[m].RowPitch, 1, 0);
    }
    cl->Barrier(ResourceBarrier::CreateTextureBarrier(m_Texture, ResourceState::CopyDest,
                                                      ResourceState::ShaderResource, 0u, mipLevels));
    cl->End();
    CommandList* raw = cl.get();
    device->ExecuteCommandLists({raw});

    for (uint32_t m = 0; m < mipLevels; ++m)
        if (staging[m].Buffer.IsValid())
            device->DestroyBuffer(staging[m].Buffer);

    // Linear + linear-mip + repeat: the caustic web tiles seamlessly and the
    // mip chain gives the focal-depth blur the surface selects per fragment.
    m_Sampler = device->CreateSampler(SamplerDesc::MaterialLinearRepeat("Ocean_Caustics_Sampler"));
    if (!m_Sampler.IsValid())
    {
        Logger::Log::Warning("OceanCaustics: sampler creation failed; caustics disabled");
        device->DestroyTexture(m_Texture);
        m_Texture = {};
        return false;
    }

    m_Ready = true;
    Logger::Log::Info("OceanCaustics: procedural caustics texture generated");
    return true;
}

void OceanCaustics::Destroy(::GameEngine::Rendering::IDevice* device)
{
    if (!device)
        return;
    if (m_Texture.IsValid())
        device->DestroyTexture(m_Texture);
    if (m_Sampler.IsValid())
        device->DestroySampler(m_Sampler);
    m_Texture = {};
    m_Sampler = {};
    m_Ready = false;
}

} // namespace GameEngine::Ocean
