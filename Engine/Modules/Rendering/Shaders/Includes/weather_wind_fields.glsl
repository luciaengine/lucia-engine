// std140 tail of ForwardLightUBO. Each volume occupies seven vec4 lanes.
vec4 uWeatherWindCount; // x=volume count, y=water drop size, z=ripple speed, w=reserved
vec4 uClimate; // rain, surface wetness, snow, manager present
vec4 uWeatherWind[224];
vec4 uRainShelterRows[192]; // 64 local boxes, three world-to-local rows each
