#version 450

// Outline composite: blends the outline around the coverage of an outline mask over the target.
//
// The mask's red channel is the coverage of the outlined meshes; its green channel, when the outline tests
// occlusion, is the coverage that is in front of the scene. A pixel outside the coverage and within the radius of a
// covered texel takes the outline color. Its strength is the visible strength where that nearest covered texel is
// visible, else the hidden strength. Elsewhere the alpha is 0, so the blend keeps the target.

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 0) uniform sampler2D uMask;

layout(push_constant) uniform Push
{
    vec4  uOutlineColor;     // rgb = color, a = alpha at full strength
    vec2  uTexelSize;        // 1 / mask resolution
    float uOutlineRadius;    // outline thickness in mask texels
    float uVisibleStrength;  // strength next to a visible covered texel
    float uHiddenStrength;   // strength next to a hidden covered texel
    // Pads the block to a multiple of its largest alignment (vec4: 16), the
    // size the MSL struct rounds up to, so Metal reads exactly what is pushed.
    float uPad0;
    float uPad1;
    float uBlendPlantEdges;
} pc;

void main()
{
    float center = texture(uMask, vUV).r;

    // Dilation-based outline: search outward up to `radius` texels for a
    // covered texel. The minimum radius is 2 texels so a thickness of 1.0 still
    // gives a visible outline.
    float radius = max(pc.uOutlineRadius + 1.0, 2.0);
    float radiusSq = radius * radius;
    int   steps  = int(min(ceil(radius), 16.0));

    // Squared distances avoid a sqrt per candidate texel; one sqrt at the end.
    float closestSq = radiusSq + 4.0;
    float feather = 0.0;
    float closestVisible = 0.0;
    for (int y = -steps; y <= steps; ++y)
    {
        for (int x = -steps; x <= steps; ++x)
        {
            vec2 offs = vec2(float(x), float(y));
            float dSq = dot(offs, offs);
            if (dSq > radiusSq) continue;   // round corner of square kernel
            vec2 s = texture(uMask, vUV + pc.uTexelSize * offs).rg;
            if (pc.uBlendPlantEdges > 0.5)
            {
                // A partially faded region has a thin edge and a clear interior.
                float falloff = 1.0 - smoothstep(radius - 1.0, radius, sqrt(dSq));
                feather = max(feather, (s.r - center) * falloff);
            }
            if (s.r > 0.5 && dSq < closestSq)
            {
                closestSq = dSq;
                // The visible share of the texel's coverage (multisampled masks resolve to fractions).
                closestVisible = s.g / s.r;
            }
        }
    }

    // Inside the coverage: no outline (the mesh occupies the pixel).
    // Outside but within radius: full alpha, with a 1 px feathered outer edge.
    float edge = 0.0;
    if (center < 0.5 && closestSq <= radiusSq)
    {
        float closest = sqrt(closestSq);
        edge = 1.0 - smoothstep(radius - 1.0, radius, closest);
    }

    if (pc.uBlendPlantEdges > 0.5)
        edge = feather;

    // Equal strengths give that strength exactly, whatever the visible share.
    float strength = pc.uHiddenStrength + (pc.uVisibleStrength - pc.uHiddenStrength) * step(0.5, closestVisible);
    oColor = vec4(pc.uOutlineColor.rgb, edge * pc.uOutlineColor.a * strength);
}
