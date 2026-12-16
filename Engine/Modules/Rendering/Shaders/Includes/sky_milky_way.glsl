#ifndef GE_SKY_MILKY_WAY_GLSL
#define GE_SKY_MILKY_WAY_GLSL

// Adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).
// Procedural Milky Way galactic band, central bulge, and Great Rift dust lanes
// parameterized on J2000 celestial coordinates, plus equirectangular packing/unpacking.

const float GE_MILKY_WAY_PI = 3.14159265359;
const float GE_MILKY_WAY_TAU = 6.28318530718;
const float GE_MILKY_WAY_RANGE = 4.0;

// J2000 equatorial axes toward the Galactic Centre, l=90 deg in Cygnus, and the North Galactic Pole.
const vec3 GE_GALACTIC_CENTRE = vec3(-0.0548756, -0.8734371, -0.4838350);
const vec3 GE_GALACTIC_90     = vec3( 0.4941094, -0.4448296,  0.7469822);
const vec3 GE_GALACTIC_POLE   = vec3(-0.8676661, -0.1980764,  0.4559838);

uint GE_MilkyWayPcg(uint v)
{
    uint state = v * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float GE_MilkyWayLatticeHash(ivec3 cell, uint salt)
{
    uvec3 c = uvec3(cell);
    uint h = GE_MilkyWayPcg(c.x ^ GE_MilkyWayPcg(c.y ^ GE_MilkyWayPcg(c.z ^ salt)));
    return float(h & 0x00FFFFFFu) / 16777216.0;
}

float GE_MilkyWayValueNoise(vec3 p, uint salt)
{
    ivec3 cell = ivec3(floor(p));
    vec3 f = fract(p);
    vec3 s = f * f * (3.0 - 2.0 * f);
    float x00 = mix(GE_MilkyWayLatticeHash(cell + ivec3(0, 0, 0), salt),
                    GE_MilkyWayLatticeHash(cell + ivec3(1, 0, 0), salt), s.x);
    float x10 = mix(GE_MilkyWayLatticeHash(cell + ivec3(0, 1, 0), salt),
                    GE_MilkyWayLatticeHash(cell + ivec3(1, 1, 0), salt), s.x);
    float x01 = mix(GE_MilkyWayLatticeHash(cell + ivec3(0, 0, 1), salt),
                    GE_MilkyWayLatticeHash(cell + ivec3(1, 0, 1), salt), s.x);
    float x11 = mix(GE_MilkyWayLatticeHash(cell + ivec3(0, 1, 1), salt),
                    GE_MilkyWayLatticeHash(cell + ivec3(1, 1, 1), salt), s.x);
    return mix(mix(x00, x10, s.y), mix(x01, x11, s.y), s.z);
}

float GE_MilkyWayFbm(vec3 p, uint octaves, uint salt)
{
    float sum = 0.0;
    float amplitude = 0.5;
    float total = 0.0;
    vec3 q = p;
    for (uint i = 0u; i < octaves; ++i)
    {
        sum += amplitude * GE_MilkyWayValueNoise(q, salt + i * 101u);
        total += amplitude;
        amplitude *= 0.5;
        q = q * 2.03 + vec3(1.7, 9.2, 4.1);
    }
    return sum / max(total, 1.0e-5);
}

float GE_MilkyWaySq(float x)
{
    return x * x;
}

// Evaluates Milky Way glow (.rgb) and faint-star disc weight (.a) for a unit J2000 celestial direction `c`.
vec4 GE_MilkyWayEvaluate(vec3 c)
{
    vec3 g = vec3(dot(c, GE_GALACTIC_CENTRE), dot(c, GE_GALACTIC_90), dot(c, GE_GALACTIC_POLE));
    float latitude = asin(clamp(g.z, -1.0, 1.0));
    float safeX = (abs(g.x) + abs(g.y) > 1.0e-6) ? g.x : 1.0e-6;
    float longitude = atan(g.y, safeX);
    float towardCentre = 0.5 + 0.5 * cos(longitude);

    float width = 0.07 + 0.07 * pow(towardCentre, 4.0);
    float disc = exp(-GE_MilkyWaySq(latitude / width)) * (0.2 + 0.8 * pow(towardCentre, 2.5));
    float bulge = exp(-(GE_MilkyWaySq(longitude / 0.3) + GE_MilkyWaySq(latitude / 0.2)));

    float clouds = GE_MilkyWayFbm(g * 7.0, 7u, 71u);
    float grain = 0.75 + 0.5 * GE_MilkyWayValueNoise(g * 260.0, 73u);
    float glow = (disc * (0.3 + 1.4 * clouds * clouds) + bulge * 0.8) * grain;

    float rift = smoothstep(-0.5, -0.1, longitude) * smoothstep(1.6, 1.1, longitude);
    float laneOffset = 0.012 + 0.03 * (GE_MilkyWayFbm(g * 5.0, 5u, 83u) - 0.5);
    float laneWidth = 0.01 + 0.024 * GE_MilkyWayFbm(g * 8.0, 4u, 87u);
    float ragged = (GE_MilkyWayFbm(g * 30.0, 5u, 89u) - 0.5) * 0.014;
    float opacity = smoothstep(0.25, 0.75, GE_MilkyWayFbm(g * 11.0, 5u, 91u));
    float lane = exp(-GE_MilkyWaySq((latitude - laneOffset + ragged) / laneWidth)) *
                 rift * mix(0.35, 0.95, opacity);
    float sideOffset = -0.035 + 0.04 * (GE_MilkyWayFbm(g * 6.0, 4u, 93u) - 0.5);
    float side = exp(-GE_MilkyWaySq((latitude - sideOffset + ragged) / 0.008)) *
                 rift * smoothstep(0.5, 0.8, GE_MilkyWayFbm(g * 14.0, 4u, 95u));
    float filaments = smoothstep(0.52, 0.78, GE_MilkyWayFbm(g * 45.0, 5u, 97u)) *
                      exp(-GE_MilkyWaySq(latitude / 0.08));
    float dust = clamp(lane + side * 0.6 + filaments * 0.4, 0.0, 0.9);
    glow *= 1.0 - dust;

    vec3 color = mix(vec3(0.78, 0.86, 1.0), vec3(1.0, 0.86, 0.68), pow(towardCentre, 3.0)) *
                 mix(vec3(1.0), vec3(1.0, 0.78, 0.6), dust);
    return vec4(color * glow, disc * (1.0 - dust));
}

vec2 GE_CelestialDirToUv(vec3 c)
{
    float safeX = (abs(c.x) + abs(c.y) > 1.0e-6) ? c.x : 1.0e-6;
    return vec2(atan(c.y, safeX) / GE_MILKY_WAY_TAU + 0.5,
                acos(clamp(c.z, -1.0, 1.0)) / GE_MILKY_WAY_PI);
}

vec3 GE_CelestialUvToDir(vec2 uv)
{
    float ra = (uv.x - 0.5) * GE_MILKY_WAY_TAU;
    float polar = uv.y * GE_MILKY_WAY_PI;
    float sinPolar = sin(polar);
    return vec3(sinPolar * cos(ra), sinPolar * sin(ra), cos(polar));
}

vec3 GE_MilkyWayDecode(vec4 encoded)
{
    return encoded.rgb * encoded.rgb * GE_MILKY_WAY_RANGE;
}

#endif
