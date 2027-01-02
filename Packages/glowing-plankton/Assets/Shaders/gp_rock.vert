#version 450
// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
layout(location = 0) in vec4 aP;
layout(location = 1) in vec4 aN;
layout(location = 2) in vec2 aT;

layout(location = 0) out vec3 vP;
layout(location = 1) out vec3 vN;
layout(location = 2) out vec2 vT;
layout(location = 3) out float vA;

layout(set = 0, binding = 3, std140) uniform RockUBO {
    mat4 uVP;
    vec4 uCamMir; // xyz = camPos, w = uMir
    vec4 uGlow;   // rgb = glowColor, w = glowIntensity
};

void main() {
    vP = aP.xyz * 12.0;
    vN = aN.xyz;
    vT = aT;
    vA = aP.w;
    vec3 q = vP;
    q.y *= uCamMir.w;
    gl_Position = uVP * vec4(q, 1.0);
}
