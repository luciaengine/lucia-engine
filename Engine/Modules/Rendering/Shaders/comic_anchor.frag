#version 450

layout(location = 0) in vec3 vObjectPos;
layout(location = 1) flat in uint vLayerMask;

layout(location = 0) out vec4 oObjectAnchor;
layout(location = 1) out uint oLayerMask;

void main()
{
    oObjectAnchor = vec4(vObjectPos, 1.0);
    oLayerMask = vLayerMask;
}
