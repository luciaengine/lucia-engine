#version 450
// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 oHdr;
layout(location = 1) out float oRayDist;

#include "gp_common.glsl"
#include "gp_sky.glsl"

layout(set = 0, binding = 0) uniform sampler2D uSurf;
layout(set = 0, binding = 1) uniform sampler2D uRipN;
layout(set = 0, binding = 2) uniform sampler2D uPlk;
layout(set = 0, binding = 3) uniform sampler2D uSky;
layout(set = 0, binding = 4) uniform sampler2D uRock;
layout(set = 0, binding = 5) uniform sampler2D uMirr;
layout(set = 0, binding = 6) uniform sampler2D uPebD;
layout(set = 0, binding = 7) uniform sampler2D uPebN;
layout(set = 0, binding = 8) uniform sampler2D uMilky;

layout(set = 0, binding = 9, std140) uniform WaterUBO {
    mat4 uVP;
    vec4 uCamTime;    // xyz = uCam, w = uTime
    vec4 uRTan;       // xyz = uR, w = uTanF
    vec4 uUAspect;    // xyz = uU, w = uAspect
    vec4 uFL;         // xyz = uF, w = uL
    vec4 uResOpts;    // xy = uRes, z = interactiveWaveScale, w = waterAbsorption
    vec4 uGlow;       // rgb = BLU, w = glowIntensity
    vec4 uSkyRoll;    // x = milkyMul, y = lampMul, z = rollerScale, w = fishCount
    vec4 uRoll;       // z0, s0, z1, s1
    vec4 uFish[3];    // x, z, angle, len
    vec4 uBend;       // x,y,z = fish bends, w = 0
};

const float IOR = 1.335;

float plkI(vec2 xz, float lod) {
    vec4 s = textureLod(uPlk, simUV(xz), lod);
    return s.r + 0.55 * s.g;
}

vec3 glowE(vec2 xz, float H, out vec2 g) {
    float l = log2(max(H, 0.03) / (DOM / float(textureSize(uPlk, 0).x))) + 0.9;
    float e = 0.05 * exp2(l) * 0.5;
    float a = plkI(xz, l);
    float b = plkI(xz, l + 1.6);
    g = vec2(plkI(xz + vec2(e, 0.0), l) - plkI(xz - vec2(e, 0.0), l),
             plkI(xz + vec2(0.0, e), l) - plkI(xz - vec2(0.0, e), l)) / max(a, 1e-3);
    return uGlow.rgb * uGlow.w * (a * 0.62 + b * 0.38) * 1.9;
}

vec4 texBS(sampler2D t, vec2 uv) {
    vec2 ts = vec2(textureSize(t, 0));
    vec2 p = uv * ts - 0.5;
    vec2 f = fract(p);
    p = floor(p);
    vec2 f2 = f * f;
    vec2 f3 = f2 * f;
    vec2 w0 = (-f3 + 3.0 * f2 - 3.0 * f + 1.0) / 6.0;
    vec2 w1 = (3.0 * f3 - 6.0 * f2 + 4.0) / 6.0;
    vec2 w2 = (-3.0 * f3 + 3.0 * f2 + 3.0 * f + 1.0) / 6.0;
    vec2 w3 = f3 / 6.0;
    vec2 g0 = w0 + w1;
    vec2 g1 = w2 + w3;
    vec2 h0 = (w1 / g0 - 0.5 + p) / ts;
    vec2 h1 = (w3 / g1 + 1.5 + p) / ts;
    return (texture(t, vec2(h0.x, h0.y)) * g0.x + texture(t, vec2(h1.x, h0.y)) * g1.x) * g0.y +
           (texture(t, vec2(h0.x, h1.y)) * g0.x + texture(t, vec2(h1.x, h1.y)) * g1.x) * g1.y;
}

float fresnel(float ci) {
    ci = clamp(ci, 0.0, 1.0);
    float s = (1.0 - ci * ci) / (IOR * IOR);
    float ct = sqrt(max(1.0 - s, 0.0));
    float a = (ci - IOR * ct) / (ci + IOR * ct);
    float b = (IOR * ci - ct) / (IOR * ci + ct);
    return 0.5 * (a * a + b * b);
}

float floorDepth(vec2 x) {
    return 0.46 + 0.095 * clamp(-x.y - 1.2, 0.0, 16.0) +
           0.22 * (vnoise(x * 0.42 + 3.0) - 0.5) +
           0.07 * (vnoise(x * 1.3 + 7.0) - 0.5);
}

float roller(vec2 x, float rollScale, out float dz) {
    float h = 0.0;
    dz = 0.0;
    for (int i = 0; i < 2; i++) {
        float zc = (i == 0 ? uRoll.x : uRoll.z) + 0.9 * sin(x.x * 0.23 + float(i) * 2.0) + 0.35 * sin(x.x * 0.71 + 1.0);
        float s = (i == 0 ? uRoll.y : uRoll.w) * rollScale;
        float u = (x.y - zc) / 0.55;
        float g = s * 0.16 * exp(-u * u);
        h += g;
        dz += g * -2.0 * u / 0.55;
    }
    return h;
}

vec3 skyRef(vec3 r, float lod) {
    float e = asin(clamp(r.y, 0.0, 1.0));
    return textureLod(uSky, vec2(azOf(r) / (2.0 * PI) + 0.5, sqrt(e / (PI * 0.5))), lod).rgb;
}

void peb(vec2 x, out vec3 a, out vec3 n) {
    vec2 uv = x / 1.15;
    vec2 dx = dFdx(uv);
    vec2 dy = dFdy(uv);
    float k = vnoise(x * 0.75) * 8.0;
    float ia = floor(k);
    float f = smoothstep(0.25, 0.75, fract(k));
    vec2 oa = sin(vec2(3.0, 7.0) * ia);
    vec2 ob = sin(vec2(3.0, 7.0) * (ia + 1.0));
    a = mix(textureGrad(uPebD, uv + oa, dx, dy).rgb, textureGrad(uPebD, uv + ob, dx, dy).rgb, f);
    n = mix(textureGrad(uPebN, uv + oa, dx, dy).xyz, textureGrad(uPebN, uv + ob, dx, dy).xyz, f) * 2.0 - 1.0;
}

float fishSD(vec2 p, vec4 f, float b) {
    vec2 d = vec2(cos(f.z), sin(f.z));
    vec2 q = p - f.xy;
    q = vec2(dot(q, d), dot(q, vec2(-d.y, d.x))) / max(f.w, 1e-3);
    float t = clamp(-q.x + 0.45, 0.0, 1.4);
    q.y -= b * t * t * 0.35;
    float fx = (q.x - 0.12) / 0.42;
    float w = 0.17 * sqrt(max(1.0 - fx * fx, 0.0));
    float body = abs(q.y) - w;
    float s = (-q.x - 0.26) / 0.24;
    float tail = (s > 0.0 && s < 1.0) ? abs(q.y) - (0.02 + 0.13 * s * s + 0.02) : 1.0;
    if (q.x < -0.3 || q.x > 0.54) body = 1.0;
    return min(body, tail) * f.w;
}

void main() {
    vec3 uCam = uCamTime.xyz;
    float uTime = uCamTime.w;
    vec3 uR = uRTan.xyz;
    float uTanF = uRTan.w;
    vec3 uU = uUAspect.xyz;
    float uAspect = uUAspect.w;
    vec3 uF = uFL.xyz;
    float uL = uFL.w;
    float ripScale = uResOpts.z;
    float absScale = uResOpts.w;
    float milkyMul = uSkyRoll.x;
    float lampMul = uSkyRoll.y;
    float rollScale = uSkyRoll.z;
    int fishCount = int(uSkyRoll.w + 0.5);
    vec3 BLU = uGlow.rgb * uGlow.w;
    vec3 SIG = vec3(0.42, 0.105, 0.075) * absScale;

    // Vulkan top-left vUv: y=0 is top (+uU), y=1 is bottom (-uU).
    vec2 ndc = vec2(vUv.x * 2.0 - 1.0, 1.0 - vUv.y * 2.0);
    vec3 rd = normalize(uF + ndc.x * uAspect * uTanF * uR + ndc.y * uTanF * uU);
    ivec2 rp = clamp(ivec2(vUv * vec2(textureSize(uRock, 0))), ivec2(0), textureSize(uRock, 0) - 1);
    vec4 rk = texelFetch(uRock, rp, 0);

    float hz = smoothstep(-0.0006, 0.0012, rd.y);
    if (hz >= 1.0) {
        oHdr = vec4(land(skyBase(uMilky, rd, uTime, milkyMul), rd, fwidth(rd.y) + 1e-4, lampMul), 1.0);
        oRayDist = (rk.a > 0.0) ? rk.a : 0.0;
        if (rk.a > 0.0) {
            oHdr = vec4(rk.rgb, 1.0);
        }
        return;
    }

    vec3 wd = rd;
    wd.y = min(wd.y, -0.0012);
    wd = normalize(wd);
    float t = -uCam.y / wd.y;
    if (t < 9.0) t = (0.07 - uCam.y) / wd.y;

    const mat2 M = mat2(0.8, -0.6, 0.6, 0.8);
    const float SC = 0.41;
    const float WB = 0.12;
    vec2 xz;
    vec4 A, B, R;
    float dzr = 0.0;
    for (int i = 0; i < 6; i++) {
        xz = uCam.xz + wd.xz * t;
        float tp = t;
        A = texture(uSurf, xz / uL);
        B = texture(uSurf, (M * xz) / (uL * SC) + 0.37);
        vec2 ru = ripUV(xz);
        R = inUV(ru) ? (i < 2 ? texture(uRipN, ru) : texBS(uRipN, ru)) : vec4(0.0);
        R.xyz *= ripScale;
        t = (A.x + WB * SC * B.x + R.x + roller(xz, rollScale, dzr) - uCam.y) / wd.y;
        t = max(t, 0.05);
        t = mix(tp, t, i < 2 ? 0.6 : 0.8);
        if (i > 1 && abs(t - tp) < 0.002) break;
    }

    vec3 P = uCam + wd * t;
    vec2 su = simUV(P.xz);
    bool ins = su.x > 0.0 && su.x < 1.0 && su.y > 0.0 && su.y < 1.0;
    A = texBS(uSurf, P.xz / uL);
    B = texBS(uSurf, (M * P.xz) / (uL * SC) + 0.37);
    {
        vec2 ru = ripUV(P.xz);
        R = inUV(ru) ? texBS(uRipN, ru) : vec4(0.0);
        R.xyz *= ripScale;
    }
    const mat2 M2 = mat2(0.28, 0.96, -0.96, 0.28);
    vec4 C = texture(uSurf, (M2 * P.xz) / (uL * 0.13) + 0.71);
    float gust = 0.55 + 0.9 * fbm(P.xz * 0.16 + vec2(uTime * 0.03, uTime * 0.05));
    vec2 sl = (A.yz + WB * (transpose(M) * B.yz)) * gust + R.yz +
              0.11 * gust * (1.0 + 2.6 * smoothstep(0.03, 0.35, length(R.yz))) * exp(-t * 0.16) * (transpose(M2) * C.yz);
    roller(P.xz, rollScale, dzr);
    sl.y += dzr * 0.6;
    float var = (max(A.w - dot(A.yz, A.yz), 0.0) + WB * WB * max(B.w - dot(B.yz, B.yz), 0.0)) * gust * gust;
    var += 0.045 * smoothstep(0.12, 0.7, length(R.yz));
    vec3 n = normalize(vec3(-sl.x, 1.0, -sl.y));
    vec3 v = -wd;
    float nv = dot(n, v);
    if (nv < 0.03) {
        n = normalize(n + v * (0.03 - nv));
        nv = dot(n, v);
    }
    float F = fresnel(nv);
    F = mix(F, F * 0.72, smoothstep(0.002, 0.02, var));

    // Reflection: sky, mirrored rocks, coastal lamps
    vec3 rr = reflect(wd, n);
    rr.y = abs(rr.y) + sqrt(var) * 0.55;
    rr = normalize(rr);
    float lod = clamp(log2(1.0 + sqrt(var + 1e-5) * 70.0), 0.0, 5.0);
    vec3 refl = skyRef(rr, lod);
    // Vulkan vUv.y goes downward, so negate vertical slope component.
    vec2 muv = vUv + vec2(dot(sl, uR.xz), -dot(sl, uF.xz)) * vec2(0.55 / uAspect, 0.75) * clamp(1.6 / t, 0.05, 0.6);
    vec4 mr = texture(uMirr, clamp(muv, 0.001, 0.999));
    if (mr.a > 0.5) refl = mix(refl, mr.rgb, clamp(mr.a, 0.0, 1.0));

    vec3 spec = vec3(0.0);
    for (int i = 0; i < 6; i++) {
        float la = LAMP[i].x;
        vec3 L = normalize(vec3(sin(la), LAMP[i].y + 0.004, -cos(la)));
        vec3 h = normalize(v + L);
        float a2 = 0.00035 + 1.4 * var;
        float nh = max(dot(n, h), 1e-3);
        float c2 = nh * nh;
        float D = exp(-(1.0 - c2) / c2 / a2) / (PI * a2 * c2 * c2);
        float Fh = fresnel(max(dot(h, v), 0.0));
        vec3 lc = (i == 2) ? vec3(0.9, 0.95, 1.0) : vec3(1.0, 0.62, 0.26);
        spec += lc * min(D * Fh * 0.25 / max(nv, 0.08), 900.0) * 0.0105 * LAMP[i].z * lampMul;
    }

    // Below the surface
    vec3 tr = refract(wd, n, 1.0 / IOR);
    float s = (floorDepth(P.xz) + P.y) / max(-tr.y, 0.05);
    vec3 Q = P + tr * s;
    for (int i = 0; i < 2; i++) {
        s = (floorDepth(Q.xz) + P.y) / max(-tr.y, 0.05);
        Q = P + tr * s;
    }
    vec3 bed;
    float path = s;
    vec4 ur = vec4(0.0);
    {
        float dd = (rk.a > t) ? min(rk.a - t, s) : s * 0.6;
        vec4 q = uVP * vec4(P + tr * dd, 1.0);
        vec2 uv2 = vec2(q.x / q.w * 0.5 + 0.5, 0.5 - q.y / q.w * 0.5);
        if (q.w > 0.01 && uv2.x >= 0.001 && uv2.x <= 0.999 && uv2.y >= 0.001 && uv2.y <= 0.999) {
            ur = texelFetch(uRock, ivec2(uv2 * vec2(textureSize(uRock, 0))), 0);
        }
        if (ur.a <= t && rk.a > t) ur = rk;
    }
    if (ur.a > t && ur.a - t < s * 1.02) {
        bed = ur.rgb;
        path = ur.a - t;
    } else {
        vec3 a, pn;
        peb(Q.xz, a, pn);
        a *= a;
        a *= mix(0.55, 1.15, vnoise(Q.xz * 0.6 + 2.0));
        float weed = smoothstep(0.55, 0.8, vnoise(Q.xz * 0.5 + 11.0));
        a = mix(a, a * vec3(0.35, 0.5, 0.38), weed * 0.8);
        vec3 fn = normalize(vec3(pn.x, pn.z * 1.1, -pn.y));
        float H = max(floorDepth(Q.xz) - 0.08, 0.1);
        vec2 g;
        vec3 E = glowE(Q.xz, H, g);
        vec3 Lg = normalize(vec3(g.x * 1.6, 1.0, g.y * 1.6));
        float nl = clamp(dot(fn, Lg), 0.0, 1.0);
        nl = nl * nl * 1.15;
        float fy = max(fn.y, 0.0);
        bed = a * (E * nl * exp(-H * 0.35) * 2.6 + vec3(0.0125, 0.0255, 0.050) * (0.04 + 1.15 * fy * fy * fy) * smoothstep(1.7, 0.45, path));
    }

    // 5 sheets of volumetric plankton filaments
    float gl = 0.0;
    float mxd = path * max(-tr.y, 0.05);
    float fw = clamp(t * 0.004, 0.0, 1.0);
    if (ins) {
        for (int i = 0; i < 5; i++) {
            float d = 0.018 + 0.062 * float(i) + 0.012 * float(i * i);
            if (d > mxd) break;
            vec2 q = P.xz + tr.xz * (d / max(-tr.y, 0.2));
            float w = exp(-d * 6.5);
            vec2 nq = q * vec2(9.0, 9.0) + float(i) * 3.7;
            vec2 wv = texture(uPlk, simUV(q)).rg;
            float n1 = fbm(nq + 2.8 * vec2(vnoise(q * 3.1 + uTime * 0.06), vnoise(q * 3.1 + 9.0 - uTime * 0.05)));
            float n2 = 1.0 - abs(2.0 * vnoise(nq * 2.6 + 3.0 * n1) - 1.0);
            float nz = mix(0.05, 1.75, smoothstep(0.34, 0.76, n1)) * (0.35 + 1.25 * n2 * n2 * n2);
            float gr = vnoise(q * 95.0 + float(i) * 13.0);
            float g2 = vnoise(q * 41.0 - float(i) * 7.0);
            nz *= mix(0.45 + 1.9 * gr * gr * (0.5 + g2), 1.0, smoothstep(2.5, 7.0, t));
            nz = mix(nz, 1.0, smoothstep(0.012, 0.05, fw * 0.6));
            gl += w * (wv.r * nz + wv.g * 0.85 * nz * nz);
        }
    }
    float halo = ins ? (plkI(P.xz + tr.xz * 0.12, 3.2) * 0.030 + plkI(P.xz + tr.xz * 0.2, 4.8) * 0.024) : 0.0;
    gl *= mix(0.62 + 0.62 * smoothstep(0.03, 0.40, length(sl)), 1.0, smoothstep(5.0, 11.0, t));
    float gi = gl * 0.21;
    gi = gi / (1.0 + gi * 0.20);
    vec3 em = BLU * gi * 0.85 + vec3(0.02, 0.50, 1.08) * uGlow.w * gi * gi * 0.50 + vec3(0.55, 0.85, 1.0) * uGlow.w * (gi * gi * gi) * 0.17 + BLU * halo;

    // Fish silhouettes inside their own wake
    float fish = 0.0;
    vec2 fp = P.xz + tr.xz * (0.16 / max(-tr.y, 0.2));
    for (int i = 0; i < 3; i++) {
        if (i >= fishCount) break;
        float sd = fishSD(fp, uFish[i], uBend[i]);
        fish = max(fish, smoothstep(0.022, -0.018, sd));
        em += BLU * 0.22 * exp(-max(sd, 0.0) * 24.0) * smoothstep(0.02, 0.8, plkI(uFish[i].xy, 2.0));
    }
    bed *= 1.0 - 0.9 * fish;
    em *= (1.0 - 0.72 * fish) * (1.0 - 0.30 * smoothstep(0.9, 2.4, gi));
    vec3 T = exp(-SIG * path);
    vec3 scat = vec3(0.0011, 0.0042, 0.0085) * (1.0 - exp(-path * 1.3));
    vec3 under = bed * T + scat + em;

    // Distant rollers light up as they break
    vec3 surf = vec3(0.0);
    for (int i = 0; i < 2; i++) {
        float zc = (i == 0 ? uRoll.x : uRoll.z) + 0.9 * sin(P.x * 0.23 + float(i) * 2.0) + 0.35 * sin(P.x * 0.71 + 1.0);
        float st = (i == 0 ? uRoll.y : uRoll.w) * rollScale;
        float u = P.z - zc;
        float br = smoothstep(0.40, 0.66, fbm(vec2(P.x * 0.28 + float(i) * 9.0, uTime * 0.10)));
        float du = (u - 0.18) / 0.17;
        float line = exp(-(du * du)) * 1.2 +
                     exp(-max(-(u - 0.1), 0.0) * 1.1) * step(u, 0.1) * 0.28 * smoothstep(0.35, 0.8, vnoise(P.xz * vec2(2.2, 3.5) + uTime * 0.2));
        surf += mix(BLU, vec3(0.25, 0.8, 1.0) * uGlow.w, 0.3) * line * br * st * (0.45 + 0.9 * vnoise(vec2(P.x * 3.3, uTime * 1.3)));
    }

    // Finger waves catch sky and bounce nearby blue glow
    float rs = length(R.yz);
    float rk1 = smoothstep(0.0, 0.45, rs);
    vec2 gg = vec2(0.0);
    vec3 Eg = (ins && rs > 0.02) ? glowE(P.xz, 0.10, gg) : vec3(0.0);
    vec3 c = min(F * (1.25 * mix(1.0, 0.25 + 1.1 * smoothstep(0.3, 0.75, vnoise(P.xz * vec2(9.0, 13.0) + uTime * 0.4)), smoothstep(0.04, 0.25, rs))) + 0.012, 1.0) * refl +
             (1.0 - F) * under +
             Eg * 0.16 * rk1 * clamp(dot(R.yz / max(rs, 1e-3), gg / max(length(gg), 1e-3)) * 0.5 + 0.5, 0.0, 1.0) +
             spec;

    float hzf = 1.0 - exp(-t * 0.0055);
    vec3 hv = normalize(vec3(wd.x, 0.012, wd.z));
    c = mix(c, skyRef(hv, 2.0) * 0.75, hzf * 0.75);

    float outDist = t;
    if (rk.a > 0.0 && rk.a <= t) {
        float k = smoothstep(0.0, 0.05, t - rk.a);
        c = mix(rk.rgb * 0.55 + c * 0.35, rk.rgb, k);
        outDist = rk.a;
    }
    if (hz > 0.0) {
        c = mix(c, land(skyBase(uMilky, rd, uTime, milkyMul), rd, 1e-3, lampMul), hz);
        if (!(rk.a > 0.0 && rk.a <= t)) outDist = 0.0;
    }

    oHdr = vec4(max(c, 0.0), 1.0);
    oRayDist = outDist;
}
