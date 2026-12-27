// std140 tail of ForwardLightUBO. Each volume occupies seven vec4 lanes.
vec4 uWeatherWindCount; // x=volume count, y=water drop size, z=ripple speed, w=reserved
vec4 uClimate; // rain, surface wetness, snow, manager present
vec4 uWeatherWind[224];
vec4 uRainFootprint;
vec4 uRainElevation; // x=min height, y=step, z=surface drop size, w=1+surface drop sharpness
vec4 uRainColumns[14];
vec4 uRainRows[14];
uvec4 uRainHeights[392]; // 56 x 56 column heights, two samples per uint
vec4 uSnowCover; // depth, flake layers, frost, ice
vec4 uSnowOptics; // diameter, glitter, print count, weight
vec4 uSnowPrints[24];
vec4 uSnowReleases[4]; // branch XYZ, age + 1 in seconds, zero when inactive
vec4 uSnowKicks[2]; // one-based print index, age, launch speed, side
