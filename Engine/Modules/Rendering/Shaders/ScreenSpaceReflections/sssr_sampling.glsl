// Give approximate lighting less influence than a visible endpoint.
const float kEnvFallbackConfidence = 0.4;

// Eric Heitz's visible-normal GGX sampling, isotropic form.
vec3 SampleGGXVNDF(vec3 V, float alpha, vec2 Xi)
{
    vec3 Vh = normalize(vec3(alpha * V.x, alpha * V.y, V.z));
    float lensq = Vh.x * Vh.x + Vh.y * Vh.y;
    vec3 T1 = lensq > 0.0 ? vec3(-Vh.y, Vh.x, 0.0) * inversesqrt(lensq)
                          : vec3(1.0, 0.0, 0.0);
    vec3 T2 = cross(Vh, T1);
    float r = sqrt(Xi.x);
    float phi = 2.0 * GE_PI * Xi.y;
    float t1 = r * cos(phi);
    float t2 = r * sin(phi);
    float s = 0.5 * (1.0 + Vh.z);
    t2 = mix(sqrt(max(0.0, 1.0 - t1 * t1)), t2, s);
    vec3 Nh = t1 * T1 + t2 * T2 + sqrt(max(0.0, 1.0 - t1*t1 - t2*t2)) * Vh;
    return normalize(vec3(alpha * Nh.x, alpha * Nh.y, max(0.0, Nh.z)));
}

mat3 TangentFrame(vec3 N)
{
    vec3 T = normalize(abs(N.z) < 0.999 ? cross(vec3(0.0, 0.0, 1.0), N)
                                        : cross(vec3(0.0, 1.0, 0.0), N));
    return mat3(T, cross(N, T), N);
}
