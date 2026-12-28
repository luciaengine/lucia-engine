// The surface and the waterline use the same wave bands for a ring cell.
#ifndef GE_OCEAN_GEOMETRY_WAVES_GLSL
#define GE_OCEAN_GEOMETRY_WAVES_GLSL

// Minimum horizontal and vertical wavelengths in meters.
vec2 OceanGeometryWaveSizes(float footprint)
{
    return max(vec2(8.0, 2.0), footprint * vec2(4.0, 2.0));
}

float OceanDisplacementBandWeight(float worldSize, float minWorldSize)
{
    if (minWorldSize <= 1e-4)
        return 1.0;
    return smoothstep(minWorldSize, minWorldSize * 2.0, worldSize);
}

float OceanFFTMaxWavelength(uint cascade, uint cascadeCount)
{
    float worldSize = 0.5 * float(1u << cascade);
    // The coarsest band keeps the full tile. All other bands start at four cycles per tile.
    return (cascade + 1u == cascadeCount) ? worldSize : worldSize * 0.25;
}

// The caller supplies OceanSampleFFTBand with its own view's pattern offset.
vec3 OceanFilteredFFT(vec2 pointXZ, uint count, vec2 minWaveSize)
{
    vec3 disp = vec3(0.0);
    for (uint c = 0u; c < count; ++c)
    {
        float maxWavelength = OceanFFTMaxWavelength(c, count);
        float hBand = OceanDisplacementBandWeight(maxWavelength, minWaveSize.x);
        float vBand = OceanDisplacementBandWeight(maxWavelength, minWaveSize.y);
        if (max(hBand, vBand) <= 1e-4)
            continue;
        vec3 d = OceanSampleFFTBand(pointXZ, c);
        disp += vec3(d.x * hBand, d.y * vBand, d.z * hBand);
    }
    return disp;
}

#endif
