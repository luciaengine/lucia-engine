#version 450

layout(location = 0) out vec2 vUV;

void main()
{
    vec2 xy = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2) * 2.0 - 1.0;
    gl_Position = vec4(xy, 0.0, 1.0);
    vUV = vec2(xy.x * 0.5 + 0.5, 0.5 - xy.y * 0.5);
}
