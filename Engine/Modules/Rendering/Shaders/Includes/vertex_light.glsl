layout(set = 0, binding = 6) uniform LightUBO {
    mat4 uLightVP;
    vec4 uLightDirWorld;
    vec4 uLightColorWorld;
    vec4 uAmbient;
    // xy = the process-wide animation and bounded scroll clocks; zw = this
    // view's endpoint lanes, which ge_StampDeformationClock reads.
    vec4 uTimeParams;
    vec4 uSecondaryCount;
    vec4 uSecondaryDirs[3];
    vec4 uSecondaryColors[3];
#include "weather_wind_fields.glsl"
    uvec4 uCollectionEntries[256];
    vec4 uVegetationInteractionCount; // x = active count [0..24], yzw = reserved
    vec4 uVegetationInteractions[72]; // 24 capsules * 3 vec4s (SegmentStartRadius, SegmentEndStrength, DirectionWeight)
} Light;
#define GE_SCENE_WEATHER
