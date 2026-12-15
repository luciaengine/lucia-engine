#pragma once

#include <cstdint>

extern "C"
{

struct FoilUnwrapConfig
{
    uint32_t margin_px;
    uint32_t resolution;
    float sd_limit;
    uint32_t rays_per_edge;
    uint32_t max_split_depth;
    uint8_t fast_mode;
    uint8_t weld_positions;
};

struct FoilUnwrapResult
{
    float* uvs;
    uint32_t uv_count;
    uint32_t* face_positions;
    uint32_t* face_uvs;
    uint32_t face_count;
    uint32_t chart_count;
    float pack_scale;
    double runtime_ms;
    char* error_message;
};

int32_t foil_unwrap_and_pack(const float* positions_ptr, uint32_t vertex_count, const uint32_t* indices_ptr,
                             uint32_t face_count, const uint32_t* forced_seams_ptr, uint32_t forced_seam_count,
                             const uint32_t* face_groups_ptr, uint32_t face_group_count,
                             const FoilUnwrapConfig* config_ptr, FoilUnwrapResult* out_result);

void foil_free_result(FoilUnwrapResult* result);

} // extern "C"
