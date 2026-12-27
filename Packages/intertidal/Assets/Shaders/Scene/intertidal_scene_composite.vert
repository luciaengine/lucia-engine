#version 450

// Fullscreen triangle for compositing Intertidal 3D scene HDR color and Reverse-Z depth.
// vUV carries ViewportUV: (0,0) top-left, (1,1) bottom-right (matches fullscreen_noinput.vert).
layout(location = 0) out vec2 vUV;

void main()
{
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    vUV = vec2(p.x, 1.0 - p.y);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
