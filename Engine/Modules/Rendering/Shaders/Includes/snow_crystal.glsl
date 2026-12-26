#ifndef GE_SNOW_CRYSTAL
#define GE_SNOW_CRYSTAL
// Fold six primary arms onto one axis. Pairs of smaller branches leave it at 60 degrees.
float GE_SnowCrystal(vec2 p, float angle, float seed, float softness)
{
    float radius = length(p);
    float sector = abs(mod(atan(p.y, p.x + 0.00001) + angle + 0.523599, 1.047198) - 0.523599);
    vec2 arm = radius * vec2(cos(sector), sin(sector));
    float branches = 5.0 + floor(4.0 * seed);
    float phase = (arm.x - arm.y * 0.57735) * branches;
    float rib = abs(fract(phase + 0.5) - 0.5) / branches;
    float span = 0.22 * (1.0 - smoothstep(0.52, 1.0, arm.x)) * (0.77 + 0.23 * cos(floor(phase + 0.5) * 3.1));
    float vein = min(arm.y * 0.64, max(rib, arm.y - span));
    float edge = 0.012 + 0.009 * seed;
    return (1.0 - smoothstep(edge, edge + softness, vein)) * (1.0 - smoothstep(0.86, 1.0, radius));
}
#endif
