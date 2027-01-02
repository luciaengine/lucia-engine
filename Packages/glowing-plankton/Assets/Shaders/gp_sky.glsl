// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.

const float GLOW_AZ = -0.30;

const vec3 LAMP[6] = vec3[6](
    vec3(-0.545, 0.0085, 0.75),
    vec3(-0.505, 0.0065, 0.35),
    vec3(-0.178, 0.0080, 1.05),
    vec3(-0.150, 0.0060, 0.40),
    vec3(0.085, 0.0070, 0.55),
    vec3(0.460, 0.0100, 0.85));

float azOf(vec3 d) {
    return atan(d.x, -d.z);
}

float ridge(float a) {
    float k = smoothstep(0.55, -0.35, a) * smoothstep(-2.4, -0.7, a) +
              0.8 * smoothstep(0.5, 1.3, a) * smoothstep(3.0, 1.8, a);
    float h = 0.004 + k * (0.022 + 0.012 * sin(a * 7.0 + 0.6) + 0.007 * sin(a * 17.0 + 2.0) + 0.003 * sin(a * 41.0));
    return h + k * (0.0022 * (vnoise(vec2(a * 240.0, 0.0)) - 0.5) + 0.0012 * (vnoise(vec2(a * 800.0, 3.0)) - 0.5));
}

vec3 skyBase(sampler2D milkyTex, vec3 d, float time, float milkyMul) {
    float e = max(d.y, 0.0);
    float az = azOf(d);
    float da = az - GLOW_AZ;
    vec3 zen = vec3(0.0024, 0.0068, 0.0215);
    vec3 mid = vec3(0.0044, 0.0150, 0.0440);
    vec3 hor = vec3(0.019, 0.043, 0.076);
    vec3 c = mix(mid, zen, smoothstep(0.05, 0.8, e));
    c = mix(c, hor, exp(-e * 8.5));
    float gl = exp(-da * da * 5.5);
    c += vec3(0.30, 0.125, 0.032) * gl * exp(-e * 27.0) + vec3(0.030, 0.017, 0.016) * exp(-da * da * 1.6) * exp(-e * 8.0);

    float el = asin(clamp(e, 0.0, 1.0));
    vec3 mw = texture(milkyTex, vec2(az / (2.0 * PI) + 0.5, el / (PI * 0.5))).rgb;
    mw = max(pow(max(mw, vec3(0.0)), vec3(1.65)) - 0.07, 0.0) * 1.15 * milkyMul;
    c += mw * vec3(0.050, 0.060, 0.084) * smoothstep(0.02, 0.35, e);

    vec2 q = vec2(az * 2.6, e * 15.0);
    q.x += time * 0.0016;
    float n = fbm(q * vec2(1.0, 1.4) + fbm(q * 2.3) * 0.55) * 0.78 + 0.22 * fbm(q * vec2(5.0, 6.0) + 4.0);
    float cl = smoothstep(0.50, 0.74, n) * smoothstep(0.015, 0.07, e) * smoothstep(0.36, 0.12, e);
    vec3 cc = mix(vec3(0.012, 0.019, 0.036), vec3(0.19, 0.088, 0.040), gl * exp(-e * 9.0));
    c = mix(c, cc, cl * 0.58);
    return c * 0.70;
}

vec3 land(vec3 c, vec3 d, float w, float lampMul) {
    float a = azOf(d);
    float e = d.y;
    float r = ridge(a);
    float da = a - GLOW_AZ;
    vec3 l = vec3(0.0032, 0.0050, 0.0090) + vec3(0.020, 0.0095, 0.004) * exp(-da * da * 3.0) * exp(-max(e, 0.0) * 30.0);
    l += vec3(0.010, 0.014, 0.020) * exp(-max(e, 0.0) * 180.0);
    c = mix(c, l, smoothstep(r + w, r - w, e));
    for (int i = 0; i < 6; i++) {
        vec2 q = vec2(a - LAMP[i].x, e - LAMP[i].y);
        float s2 = 1.1e-6 + w * w * 0.5;
        vec3 col = (i == 2) ? vec3(0.9, 0.95, 1.0) : vec3(1.0, 0.62, 0.26);
        c += col * exp(-dot(q, q) / s2) * LAMP[i].z * lampMul * min(2.6 * 1.1e-6 / s2, 2.6) * 2.0;
    }
    return c;
}
