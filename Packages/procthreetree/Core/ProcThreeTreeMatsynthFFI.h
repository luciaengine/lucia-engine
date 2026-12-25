#pragma once

#include <cstdint>

extern "C"
{

struct MatsynthPresetMeta
{
    const char* name;
    const char* display_name;
    const char* category;
    const char* description;
    uint8_t is_core;
};

struct MatsynthMaterialOut
{
    uint32_t width;
    uint32_t height;
    uint8_t* albedo_rgba8;
    uint8_t* normal_rgba8;
    uint8_t* orm_rgba8;
    uint16_t* height_u16;
    float min_height_m;
    float max_height_m;
};

struct MatsynthDirtyRect
{
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h;
};

struct MatsynthSurfaceHandle;

const char* matsynth_last_error();

uint32_t matsynth_preset_count();
uint8_t matsynth_preset_info(uint32_t index, MatsynthPresetMeta* out_meta);

uint8_t matsynth_generate(const char* name, uint32_t size, uint64_t seed, MatsynthMaterialOut* out);
void matsynth_material_free(MatsynthMaterialOut* out);

MatsynthSurfaceHandle* matsynth_surface_create(const char* name, uint32_t size, uint64_t seed);
void matsynth_surface_destroy(MatsynthSurfaceHandle* handle);

uint8_t matsynth_surface_tyre_slide(MatsynthSurfaceHandle* handle,
                                    const float* points_xy,
                                    uint32_t point_count,
                                    float width,
                                    float load,
                                    float slip);
uint8_t matsynth_surface_footstep(MatsynthSurfaceHandle* handle,
                                  float pos_x,
                                  float pos_y,
                                  float heading,
                                  float size,
                                  float weight);
uint8_t matsynth_surface_splash(MatsynthSurfaceHandle* handle,
                                float pos_x,
                                float pos_y,
                                float radius,
                                float water_mm,
                                float mud);
uint8_t matsynth_surface_rain(MatsynthSurfaceHandle* handle, float mm);
uint8_t matsynth_surface_dig(MatsynthSurfaceHandle* handle,
                             float pos_x,
                             float pos_y,
                             float radius,
                             float depth);
uint8_t matsynth_surface_advance(MatsynthSurfaceHandle* handle, float dt);
uint8_t matsynth_surface_bake(MatsynthSurfaceHandle* handle,
                              MatsynthMaterialOut* out_material,
                              MatsynthDirtyRect** out_dirty_rects,
                              uint32_t* out_dirty_count);
void matsynth_dirty_rects_free(MatsynthDirtyRect* rects, uint32_t count);

} // extern "C"
