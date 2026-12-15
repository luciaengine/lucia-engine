#include "FoilProvider.h"

#include "FoilFFI.h"

#include <cstddef>

namespace GameEngine::Foil
{

bool FoilUnwrapRawMesh(const UVUnwrapRawMeshInput& input, const UVUnwrapOptions& options, UVUnwrapRawOutput& output)
{
    output = UVUnwrapRawOutput{};
#if !defined(GE_FOIL_HAS_RUST)
    (void)input;
    (void)options;
    output.Error = "Foil Rust native static library is not built in this configuration.";
    return false;
#else
    if (input.Positions.empty() || input.Positions.size() % 3u != 0u || input.Indices.empty() ||
        input.Indices.size() % 3u != 0u)
    {
        output.Error = "Foil received invalid triangle buffers.";
        return false;
    }

    const uint32_t vertexCount = static_cast<uint32_t>(input.Positions.size() / 3u);
    const uint32_t faceCount = static_cast<uint32_t>(input.Indices.size() / 3u);
    const uint32_t forcedSeamCount = static_cast<uint32_t>(input.ForcedSeams.size() / 2u);
    const uint32_t faceGroupCount =
        input.FaceGroups.size() == faceCount ? static_cast<uint32_t>(input.FaceGroups.size()) : 0u;

    FoilUnwrapConfig config{};
    config.margin_px = options.MarginPixels;
    config.resolution = options.Resolution;
    config.sd_limit = options.StretchLimit;
    config.rays_per_edge = options.RaysPerEdge;
    config.max_split_depth = options.MaxSplitDepth;
    config.fast_mode = options.FastMode ? 1u : 0u;
    config.weld_positions = options.WeldPositions ? 1u : 0u;

    FoilUnwrapResult ffiResult{};
    const int32_t ok = foil_unwrap_and_pack(
        input.Positions.data(), vertexCount, input.Indices.data(), faceCount,
        forcedSeamCount > 0u ? input.ForcedSeams.data() : nullptr, forcedSeamCount,
        faceGroupCount > 0u ? input.FaceGroups.data() : nullptr, faceGroupCount, &config, &ffiResult);

    if (ok == 0)
    {
        output.Error = ffiResult.error_message ? ffiResult.error_message : "Foil failed to unwrap mesh.";
        foil_free_result(&ffiResult);
        return false;
    }

    const size_t uvFloatCount = static_cast<size_t>(ffiResult.uv_count) * 2u;
    const size_t cornerCount = static_cast<size_t>(ffiResult.face_count) * 3u;
    if (ffiResult.uvs && uvFloatCount > 0u)
        output.UVs.assign(ffiResult.uvs, ffiResult.uvs + uvFloatCount);
    if (ffiResult.face_positions && cornerCount > 0u)
        output.FacePositions.assign(ffiResult.face_positions, ffiResult.face_positions + cornerCount);
    if (ffiResult.face_uvs && cornerCount > 0u)
        output.FaceUVs.assign(ffiResult.face_uvs, ffiResult.face_uvs + cornerCount);

    output.ChartCount = ffiResult.chart_count;
    output.PackScale = ffiResult.pack_scale;
    output.RuntimeMs = ffiResult.runtime_ms;
    foil_free_result(&ffiResult);
    return true;
#endif
}

} // namespace GameEngine::Foil
