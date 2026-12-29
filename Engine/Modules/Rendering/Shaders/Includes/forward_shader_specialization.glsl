#ifndef GE_FORWARD_SHADER_SPECIALIZATION_GLSL
#define GE_FORWARD_SHADER_SPECIALIZATION_GLSL

// Defaults retain runtime feature selection. World passes can remove absent features.
#ifdef GE_WGSL_COOK
const bool GE_FORWARD_LOCAL_LIGHTS = true;
const bool GE_FORWARD_LOCAL_PROBES = true;
const bool GE_FORWARD_HEX_TILING = true;
const int GE_FORWARD_SHADOW_FILTER = -1;
const bool GE_FORWARD_SHADOW_DEBUG = true;
const bool GE_FORWARD_SECONDARY_LIGHTS = true;
const bool GE_FORWARD_AREA_LIGHTS = true;
const bool GE_FORWARD_LOCAL_SHADOWS = true;
const bool GE_FORWARD_SHADOW_TRANSMITTANCE = true;
const bool GE_FORWARD_WEATHER_SNOW = true;
const bool GE_FORWARD_WEATHER_RAIN_SKIN = true;
#else
layout(constant_id = 300) const bool GE_FORWARD_LOCAL_LIGHTS = true;
layout(constant_id = 301) const bool GE_FORWARD_LOCAL_PROBES = true;
layout(constant_id = 302) const bool GE_FORWARD_HEX_TILING = true;
layout(constant_id = 303) const int GE_FORWARD_SHADOW_FILTER = -1;
layout(constant_id = 304) const bool GE_FORWARD_SHADOW_DEBUG = true;
layout(constant_id = 305) const bool GE_FORWARD_SECONDARY_LIGHTS = true;
layout(constant_id = 310) const bool GE_FORWARD_AREA_LIGHTS = true;
layout(constant_id = 311) const bool GE_FORWARD_LOCAL_SHADOWS = true;
layout(constant_id = 321) const bool GE_FORWARD_SHADOW_TRANSMITTANCE = true;
layout(constant_id = 322) const bool GE_FORWARD_WEATHER_SNOW = true;
layout(constant_id = 323) const bool GE_FORWARD_WEATHER_RAIN_SKIN = true;
#endif

#endif
