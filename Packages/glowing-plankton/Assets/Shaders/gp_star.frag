#version 450
// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
layout(location = 0) in vec3 vC;
layout(location = 1) in vec2 vLocal;
layout(location = 0) out vec4 o;

void main() {
    float r = length(vLocal);
    if (r > 1.0) discard;
    o = vec4(max(vC, 0.0) * exp(-r * r * 6.0), 0.0);
}
