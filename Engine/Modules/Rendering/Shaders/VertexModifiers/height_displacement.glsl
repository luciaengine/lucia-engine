// Vertex modifier: Normal-aligned Height Displacement.
// Displaces vertices along vertex normal using UV0 procedural/height scale and bias.

// @property vec2 heightDisplacementParams "Scale & Bias (m)" default=0.15,0.0 group=Displacement
// @property float heightFrequency "Spatial Frequency" default=2.0 group=Displacement

vec3 ModifyVertex(vec3 position, InstanceData inst)
{
    (void)inst;
    float wave = sin(position.x * Props.heightFrequency) * cos(position.z * Props.heightFrequency);
    float disp = wave * Props.heightDisplacementParams.x + Props.heightDisplacementParams.y;
    vec3 dir = normalize(vec3(aNormal.x, aNormal.y, aNormal.z));
    return position + dir * disp;
}
