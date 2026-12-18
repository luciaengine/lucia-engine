// ACES 1 SDR-VIDEO_1.0, adapted from the GPU transform emitted by OpenColorIO 2.5.2.
// Copyright Contributors to the OpenColorIO Project, BSD-3-Clause (ThirdParty/OpenColorIO/LICENSE.txt).
// Linear Rec.709 -> AP0 -> RRT -> SDR ODT -> linear Rec.709. The display encoder runs separately.
#ifndef GE_TONEMAP_ACES1_GLSL
#define GE_TONEMAP_ACES1_GLSL

// Log10 splines. Each row stores the segment origin and the quadratic, linear and constant terms.
// The last knot bounds the segment domain. Both splines have flat tails.
const vec4 kAces1Rrt[8] = vec4[8](
    vec4(-5.26017761, 0.185970441, 0., -4.),
    vec4(-3.75502753, 0.403778881, 0.559826851, -3.57868838),
    vec4(-2.24987745, -0.0748505071, 1.77532244, -1.82131326),
    vec4(-0.744727492, -0.185833707, 1.54999995, 0.681241214),
    vec4(1.06145251, -0.192129433, 0.878701687, 2.87457752),
    vec4(1.96573484, -0.19314684, 0.531223178, 3.51206279),
    vec4(2.86763239, -0.0501050949, 0.182825878, 3.8340621),
    vec4(3.77526045, -0.0511224195, 0.0918722972, 3.95872402));
const float kAces1RrtEnd = 4.67381239;

const vec4 kAces1Odt[14] = vec4[14](
    vec4(-2.54062366, 0.521772683, 0., -1.69896996),
    vec4(-2.08035731, 0.0654487088, 0.480308801, -1.58843505),
    vec4(-1.62009084, 0.272604734, 0.54055649, -1.35350001),
    vec4(-1.15982437, 0.123911291, 0.791498125, -1.04694998),
    vec4(-0.69955802, 0.0858645961, 0.90556252, -0.656400025),
    vec4(-0.239291579, -0.0171162505, 0.984603703, -0.221410006),
    vec4(0.220974833, 0.0338416733, 0.968847632, 0.22814402),
    vec4(0.681241214, -0.194834962, 1., 0.681241214),
    vec4(1.01284635, -0.201688975, 0.870783448, 0.991421878),
    vec4(1.34445143, -0.476983279, 0.737021267, 1.25800002),
    vec4(1.6760565, -0.276004612, 0.420681119, 1.44994998),
    vec4(2.00766158, -0.139139131, 0.237632066, 1.55910003),
    vec4(2.33926654, -0.0922630876, 0.145353615, 1.62259996),
    vec4(2.67087173, -0.0665909499, 0.0841637775, 1.66065454));
const float kAces1OdtEnd = 3.00247669;


// Select by the input knot for forward evaluation or its output for the inverse.
// Rationalizing the quadratic root avoids cancellation close to a knot.
float Aces1Spline(float x, bool odt, bool invert)
{
    int lo = 0;
    int hi = odt ? 14 : 8;
    while (lo + 1 < hi)
    {
        int mid = (lo + hi) / 2;
        vec4 row = odt ? kAces1Odt[mid] : kAces1Rrt[mid];
        if (x < (invert ? row.w : row.x))
            hi = mid;
        else
            lo = mid;
    }
    vec4 p = odt ? kAces1Odt[lo] : kAces1Rrt[lo];
    float endKnot = odt ? kAces1OdtEnd : kAces1RrtEnd;
    if (invert)
    {
        float d = max(x - p.w, 0.0);
        float root = sqrt(max(p.z * p.z + 4.0 * p.y * d, 0.0));
        return min(p.x + 2.0 * d / max(p.z + root, 1e-10), endKnot);
    }
    float t = clamp(x, p.x, endKnot) - p.x;
    return (p.y * t + p.z) * t + p.w;
}

float Aces1Scale(float x)
{
    float rrt = Aces1Spline(log(max(x, 1e-10)) * 0.434294482, false, false);
    float odt = Aces1Spline(rrt, true, false);
    return max((pow(10.0, odt) - 0.02) / 47.98, 0.0);
}

float Aces1ResponseInverse(float y)
{
    if (y <= 0.0)
        return 0.0;
    float odt = log(pow(y, 1.0 / 0.9811) * 47.98 + 0.02) * 0.434294482;
    float rrt = Aces1Spline(odt, true, true);
    return pow(10.0, Aces1Spline(rrt, false, true));
}

float Aces1Saturation(vec3 c)
{
    float high = max(c.r, max(c.g, c.b));
    float low = min(c.r, min(c.g, c.b));
    return (max(high, 1e-10) - max(low, 1e-10)) / max(high, 0.01);
}

vec3 TonemapACES1(vec3 hdr)
{
    const mat3 toAp0 = mat3(0.439632982, 0.089776443, 0.017541170,
                            0.382988698, 0.813439429, 0.111546553,
                            0.177378320, 0.096784128, 0.870912276);
    const mat3 toAp1 = mat3(1.451439316, -0.076553773, 0.008316148,
                            -0.236510747, 1.176229700, -0.006032450,
                            -0.214928569, -0.099675926, 0.997716301);
    const mat3 toDisplay = mat3(1.604753433, -0.102082458, -0.003267112,
                                -0.531080949, 1.108134129, -0.072755424,
                                -0.073672485, -0.006051671, 1.076022536);
    const vec3 luma = vec3(0.272228717, 0.674081766, 0.053689517);
    vec3 c = toAp0 * hdr;

    // Glow and the red modifier operate in AP0.
    vec3 delta = c - c.gbr;
    float yc = (c.r + c.g + c.b + 1.75 * sqrt(0.5 * dot(delta, delta))) / 3.0;
    float x = 5.0 * (Aces1Saturation(c) - 0.4);
    float t = max(0.0, 1.0 - 0.5 * abs(x));
    float gain = 0.025 * (1.0 + sign(x) * (1.0 - t * t));
    c *= 1.0 + gain * clamp(0.08 / max(yc, 1e-10) - 0.5, 0.0, 1.0);
    float a = 2.0 * c.r - (c.g + c.b);
    float b = 1.732050808 * (c.g - c.b);
    float h = a == 0.0 && b == 0.0 ? 0.0 : min(abs(atan(b, a)) * 1.6976527, 2.0);
    float u = 2.0 - h;
    float weight = h < 1.0 ? 1.0 + h * h * (0.75 * h - 1.5) : 0.25 * u * u * u;
    c.r += weight * Aces1Saturation(c) * (0.03 - c.r) * 0.18;

    c = max(toAp1 * max(c, vec3(0.0)), vec3(0.0));
    c = mix(vec3(dot(c, luma)), c, 0.96);
    c = vec3(Aces1Scale(c.r), Aces1Scale(c.g), Aces1Scale(c.b));
    c *= pow(max(dot(c, luma), 1e-10), -0.0189);
    return clamp(toDisplay * c, 0.0, 1.0);
}

#endif // GE_TONEMAP_ACES1_GLSL
