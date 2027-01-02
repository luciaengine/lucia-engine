#version 450
// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 o;

#include "gp_common.glsl"
#include "gp_sky.glsl"

layout(set = 0, binding = 0) uniform sampler2D uMilky;
layout(set = 0, binding = 1, std140) uniform SkyBakeUBO {
    vec4 uParams; // x = uTime, y = milkyMul, z = lampMul, w = 0
};

void main() {
    float az = (vUv.x - 0.5) * 2.0 * PI;
    float e = vUv.y * vUv.y * PI * 0.5;
    vec3 d = vec3(sin(az) * cos(e), sin(e), -cos(az) * cos(e));
    o = vec4(land(skyBase(uMilky, d, uParams.x, uParams.y), d, 0.004, uParams.z), 1.0);
}
