#include "TerrainECS/Erosion/TerrainErosionBake.h"

#include "Components/Terrain/Terrain.h"
#include "Mathematics/Interpolation.h"
#include "TerrainECS/TerrainService.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace GameEngine::TerrainECS
{
namespace
{

uint8 QuantizeByte(float32 v)
{
    return static_cast<uint8>(std::clamp(std::lround(Math::Clamp01(v) * 255.0f), 0l, 255l));
}

void PaintSplatFromErosion(TerrainData& data, const Erosion::ErosionOutputMaps& maps)
{
    const uint32 sw = data.SplatmapWidth;
    const uint32 sh = data.SplatmapHeight;
    const uint32 hw = data.Heightfield.GetWidth();
    const uint32 hh = data.Heightfield.GetHeight();
    if (sw < 2u || sh < 2u || hw < 2u || hh < 2u)
        return;
    const size_t expectedSplat = static_cast<size_t>(sw) * static_cast<size_t>(sh) * 4u;
    if (data.Splatmap.size() < expectedSplat)
        return;
    if (maps.SedimentDeposit.size() != static_cast<size_t>(hw) * hh ||
        maps.FlowAccumulation.size() != static_cast<size_t>(hw) * hh)
        return;

    float32 maxSed = 0.0f;
    float32 maxFlow = 0.0f;
    for (size_t i = 0; i < maps.SedimentDeposit.size(); ++i)
    {
        maxSed = std::max(maxSed, maps.SedimentDeposit[i]);
        maxFlow = std::max(maxFlow, maps.FlowAccumulation[i]);
    }
    const float32 invSed = (maxSed > 1.0e-5f) ? (1.0f / maxSed) : 0.0f;
    const float32 invFlow = (maxFlow > 1.0e-5f) ? (1.0f / maxFlow) : 0.0f;
    if (invSed <= 0.0f && invFlow <= 0.0f)
        return;

    for (uint32 sz = 0u; sz < sh; ++sz)
    {
        const uint32 hz = std::min(hh - 1u, static_cast<uint32>(
            std::lround((static_cast<float64>(sz) / static_cast<float64>(sh - 1u)) * (hh - 1u))));
        for (uint32 sx = 0u; sx < sw; ++sx)
        {
            const uint32 hx = std::min(hw - 1u, static_cast<uint32>(
                std::lround((static_cast<float64>(sx) / static_cast<float64>(sw - 1u)) * (hw - 1u))));
            const size_t hIdx = static_cast<size_t>(hz) * hw + hx;
            const size_t sIdx = (static_cast<size_t>(sz) * sw + sx) * 4u;

            float32 w0 = data.Splatmap[sIdx + 0u] * (1.0f / 255.0f);
            float32 w1 = data.Splatmap[sIdx + 1u] * (1.0f / 255.0f);
            float32 w2 = data.Splatmap[sIdx + 2u] * (1.0f / 255.0f);
            float32 w3 = data.Splatmap[sIdx + 3u] * (1.0f / 255.0f);

            const float32 sedN = Math::Clamp01(maps.SedimentDeposit[hIdx] * invSed);
            const float32 flowN = Math::Clamp01(maps.FlowAccumulation[hIdx] * invFlow);
            // Blend sediment deposits gently into Dirt (slot 2) and incised flow channels into Rock (slot 1).
            const float32 dirtAdd = std::sqrt(sedN) * 0.55f;
            const float32 rockAdd = std::sqrt(flowN) * 0.45f;
            w2 = Math::Lerp(w2, 1.0f, dirtAdd);
            w1 = Math::Lerp(w1, 1.0f, rockAdd);

            const float32 sum = w0 + w1 + w2 + w3;
            if (sum > 1.0e-5f)
            {
                const float32 inv = 1.0f / sum;
                w0 *= inv;
                w1 *= inv;
                w2 *= inv;
                w3 *= inv;
            }

            data.Splatmap[sIdx + 0u] = QuantizeByte(w0);
            data.Splatmap[sIdx + 1u] = QuantizeByte(w1);
            data.Splatmap[sIdx + 2u] = QuantizeByte(w2);
            data.Splatmap[sIdx + 3u] = QuantizeByte(w3);
        }
    }
    data.SplatmapFullDirty = true;
    data.MarkSplatChanged();
}

} // namespace

TerrainErosionApplyResult ApplyErosionToWholeMapTerrain(
    TerrainService& service,
    const Components::Terrain& terrain,
    const Erosion::HydraulicErosionParams& hydraulic,
    const Erosion::ThermalErosionParams& thermal,
    bool paintSplatFromErosion)
{
    TerrainErosionApplyResult result{};
    if (terrain.Domain != Components::TerrainDomain::Planar)
    {
        result.Message = "Erosion bake supports planar whole-map terrains only.";
        return result;
    }

    const TerrainHandle handle{terrain.TerrainDataHandle, terrain.TerrainDataGeneration};
    TerrainData* data = service.GetTerrainData(handle);
    if (!data || data->Heightfield.IsEmpty())
    {
        result.Message = "Terrain has no whole-map heightfield (paged terrains bake per page).";
        return result;
    }

    const uint32 width = data->Heightfield.GetWidth();
    const uint32 height = data->Heightfield.GetHeight();
    if (width < 2u || height < 2u)
    {
        result.Message = "Heightfield resolution must be at least 2x2.";
        return result;
    }

    const float32 heightScale = std::max(terrain.HeightScale, 1.0e-3f);
    const float32 spacingX = std::max(terrain.SizeX, 1.0f) / static_cast<float32>(width - 1u);
    const float32 spacingZ = std::max(terrain.SizeZ, 1.0f) / static_cast<float32>(height - 1u);
    const float32 cellSpacing = std::max(0.1f, 0.5f * (spacingX + spacingZ));

    const size_t count = static_cast<size_t>(width) * static_cast<size_t>(height);
    const float32* src = data->Heightfield.GetRawSamples();
    std::vector<float32> meters(count);
    for (size_t i = 0; i < count; ++i)
        meters[i] = src[i] * heightScale;

    Erosion::HeightfieldView view{};
    view.Heights = std::span<float32>(meters);
    view.Width = width;
    view.Height = height;
    view.CellSpacing = cellSpacing;

    Erosion::ErosionOutputMaps maps{};
    result.Metrics = Erosion::ApplyCombinedErosion(view, hydraulic, thermal,
                                                     paintSplatFromErosion ? &maps : nullptr);

    const float32 invScale = 1.0f / heightScale;
    float32* dst = data->Heightfield.GetMutableSamples();
    float32 minH = 0.0f;
    float32 maxH = 1.0f;
    for (size_t i = 0; i < count; ++i)
    {
        const float32 norm = std::clamp(meters[i] * invScale, 0.0f, 1.0f);
        dst[i] = norm;
        minH = std::min(minH, norm);
        maxH = std::max(maxH, norm);
    }

    data->HeightRangeMinH = minH;
    data->HeightRangeMaxH = maxH;
    data->HeightRangeValid = true;
    data->MarkFullDirty();

    if (paintSplatFromErosion)
        PaintSplatFromErosion(*data, maps);

    result.Applied = true;
    result.Message = "Applied erosion cleanly.";
    return result;
}

} // namespace GameEngine::TerrainECS
