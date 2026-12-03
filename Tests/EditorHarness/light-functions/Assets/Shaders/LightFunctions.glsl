// Directional coordinates measure metres. Spot and point coordinates cover [0, 1].
vec3 EvaluateLightFunction(uint id, uint lightType, vec2 uv, vec3 localPosition, float seconds)
{
    if (id == 1u)
    {
        vec2 wave = sin(uv * vec2(8.0, 11.0) + seconds * vec2(0.7, -0.5));
        float crest = smoothstep(0.65, 0.95, 0.5 * (wave.x + wave.y));
        return mix(vec3(0.18, 0.35, 0.45), vec3(0.7, 0.95, 1.0), crest);
    }
    if (id == 2u)
    {
        float aperture = smoothstep(0.02, 0.09, abs(fract(uv.x * 6.0) - 0.5));
        return vec3(aperture, 0.40 * aperture, 0.12 * aperture);
    }
    if (id == 3u)
    {
        // A direction-space pattern stays continuous across the octahedron's fold.
        vec3 direction = normalize(localPosition);
        float band = smoothstep(-0.2, 0.2, cos(direction.y * 19.0 - seconds));
        return mix(vec3(0.12, 0.04, 0.24), vec3(0.8, 0.55, 1.0), band);
    }
    return vec3(1);
}
