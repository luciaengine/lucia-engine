// PBR objects with downward wet trails and moving beads on their vertical faces.
// @property float waterDropSizeOffset "Water Drop Size Offset" default=0 range=-1.75,1.75
// @property color surfaceColor "Surface Color" default=0.3,0.3,0.3
// @property float surfaceRoughness "Surface Roughness" default=0.7 range=0.02,1
// @property float surfaceMetallic "Surface Metallic" default=0 range=0,1
// @property float rainIntensity "Rain Intensity" default=0.7 range=0,1
// @property float rainSpeed "Rain Speed" default=1 range=0.1,3
// @property float dryingTime "Runoff Drying Time (s)" default=2.5 range=0.2,12
// @property float runoffDensity "Runoff Density" default=0.35 range=0,1
// @property float waterRippleStrength "Water Ripple Strength" default=0.12 range=0,0.5
// @property float waterRippleSize "Water Ripple Size (m)" default=0.1 range=0.025,1
// @property float runoffStrength "Runoff Strength" default=0.65 range=0,1
#define GE_SURFACE_HAS_CUSTOM_WATER
#include "Includes/water_weather.glsl"
#include "Includes/rain_runoff.glsl"
#include "Includes/surface_rain_beads.glsl"
#include "Includes/surface_rain_ripples.glsl"
#include "Includes/allweather_rain_skin.glsl"
SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();
    float dropSize = GE_WaterDropScale(Light.uWeatherWindCount.y, Props.waterDropSizeOffset);
    float waterTime = Light.uTimeParams.x * Light.uWeatherWindCount.z;
    vec3 n = normalize(sIn.normalWS), p = sIn.positionWS;
    vec3 outside = p + n * 0.065;
    float exposure = GE_SurfaceRainExposure(outside, 0.16);
    vec4 weather = GE_WaterWeather(outside, waterTime, exposure);
    // A weathered mesh supplies dampness, rust, and an active flag in objectWeathering.
    bool weathered = sIn.objectWeathering.z > 0.5;
    float rust = weathered ? sIn.objectWeathering.y : 0.0;
    float damp = weathered ? sIn.objectWeathering.x : Light.uClimate.y * exposure;
    o.baseColor = mix(Props.surfaceColor, vec3(0.32, 0.083, 0.026), rust);
    o.baseColor *= mix(1.0, 0.8, damp);
    o.roughness = mix(mix(Props.surfaceRoughness, 0.91, rust), min(0.24, Props.surfaceRoughness), damp);
    o.metallic = Props.surfaceMetallic * (1.0 - rust);
    o.normalWS = normalize(sIn.normalWS);
    vec2 worldSurface = GE_RainSurfaceCoordinates(p, n);
    vec2 relSurface = GE_RainSurfaceCoordinates(sIn.positionRelWS, n);
    float side = 1.0 - smoothstep(0.1, 0.65, abs(n.y));
    float horizontal = worldSurface.x;
    float pixelWidth = max(fwidth(relSurface.x), 0.001);
    float pixelHeight = max(fwidth(relSurface.y), 0.0001);
    float wet = 0.0, film = 0.0;
    vec2 waterSlope = vec2(0.0);
    // Short, intermittent trickles share the surface with longer drainage paths.
    // Keep bends fixed in world space so successive drops follow the same channel.
    for (int layer = 0; layer < 2; ++layer)
    for (int laneNeighbor = -1; laneNeighbor <= 1; ++laneNeighbor)
    {
        bool longRun = layer == 0;
        float spacing = longRun ? 0.19 : 0.135;
        float lane = floor(horizontal / spacing) + float(laneNeighbor);
        vec2 id = vec2(lane, float(layer) * 31.0);
        float seed = GE_RainHash(id + 13.0);
        float center = (lane + 0.04 + seed * 0.92) * spacing;
        if (abs(horizontal - center) > 0.019 + 3.0 * max(0.007, pixelWidth))
            continue;

        float size = GE_RainHash(id + 27.0);
        // A fixed sequence of attachment points guides the water. Use the same
        // interpolant for the center of the stream and its reflecting normal.
        float frequency = mix(3.1, 6.4, size);
        float path = p.y * frequency + seed;
        vec2 knot = id + vec2(7.0, floor(path) * 13.0 + 7.0);
        float start = GE_RainHash(knot);
        float end = GE_RainHash(knot + vec2(0.0, 13.0));
        float t = fract(path);
        float bend = (mix(start, end, smoothstep(0.0, 1.0, t)) - 0.5) * 0.023;
        float gradient = (end - start) * 0.138 * frequency * t * (1.0 - t);
        float phase = p.y * (31.0 + 19.0 * seed) + size * 17.0;
        bend += 0.0015 * sin(phase);
        gradient += 0.0015 * (31.0 + 19.0 * seed) * cos(phase);
        float pinch = mix(0.7, 1.2, GE_PuddleNoise(vec2(p.y * 24.0, lane + seed)));
        float radius = (longRun ? mix(0.0011, 0.0024, size) : mix(0.0005, 0.00135, size)) * dropSize;
        float width = max(radius * pinch, pixelWidth * 0.72);
        float across = (horizontal - center - bend) / width;
        if (abs(across) > 3.2)
            continue;
        // Residual drops pin to the wall at irregular distances. Their centers
        // stay in place as the connecting film recedes.
        float pocketRate = mix(16.0, 32.0, seed);
        float pocket = p.y * pocketRate;
        float pin = GE_RainHash(id + vec2(71.0, floor(pocket)));
        float along = (fract(pocket) - mix(0.22, 0.78, pin)) / clamp(pixelHeight * pocketRate, 0.052, 0.09);
        float bulge = exp(-along * along) * smoothstep(0.20, 0.82, pin) *
                      (1.0 - smoothstep(0.065, 0.24, pixelHeight * pocketRate));
        float span = mix(0.38, 0.91, GE_RainHash(id + 48.0)) * (longRun ? 3.2 : 1.0);
        float height = p.y / span + GE_RainHash(id + 95.0);
        float rate = mix(0.16, 0.36, GE_RainHash(id + 72.0)) * Props.rainSpeed;
        float density = Props.runoffDensity * weather.w * (longRun ? 1.0 : 0.67);
        for (int neighbor = -1; neighbor <= 1; ++neighbor)
        {
            float cell = floor(height) + float(neighbor);
            float progress = cell + 1.0 - height;
            float headRadius = max(2.6 * radius, pixelWidth);
            if (progress < -3.0 * headRadius / span || progress > 1.0 + 3.0 * headRadius / span)
                continue;
            vec2 beadId = id + vec2(0.0, cell * 17.0);
            GE_RunoffMotion motion = GE_SampleRunoff(beadId, waterTime, rate);
            float activeDrop = GE_RainActive(beadId, motion.cycle, density);
            float headOffset = (motion.travel - progress) * span / headRadius;
            // The moving tip gathers water and spreads while it is held on the wall.
            float hold = smoothstep(motion.intervals.y - 0.06, motion.intervals.y, motion.age) *
                         (1.0 - smoothstep(motion.intervals.z, motion.intervals.z + 0.08, motion.age));
            float cap = 0.79 + 0.40 * motion.travel + 0.28 * hold;
            float headX = across / cap;
            float bead = min(1.0, radius / width) * exp(-headX * headX - headOffset * headOffset) * activeDrop *
                         smoothstep(0.0, 0.04, motion.age) * (1.0 - smoothstep(0.96, 1.0, motion.age));

            // Keep the preceding trace while a new drop forms. Only wet points
            // already crossed by a head and let each point dry on its own clock.
            float trace = 0.0;
            if (progress >= 0.0 && progress <= 1.0)
            {
                float elapsed = motion.age * motion.duration;
                if (activeDrop > 0.0 && headOffset >= 0.0)
                {
                    float age = GE_RunoffTimeSincePass(motion, progress);
                    trace = (1.0 - smoothstep(0.0, Props.dryingTime, age)) * smoothstep(0.0, 0.9, headOffset);
                }
                if (elapsed < Props.dryingTime && GE_RainActive(beadId, motion.cycle - 1.0, density) > 0.0)
                {
                    GE_RunoffMotion previous = GE_SampleRunoff(beadId, waterTime - motion.duration, rate);
                    previous.age = 1.0;
                    float age = elapsed + GE_RunoffTimeSincePass(previous, progress);
                    trace = max(trace, 1.0 - smoothstep(0.0, Props.dryingTime, age));
                }
                // Taper at the source. Keep a wet bridge to the tip until it releases.
                trace *= smoothstep(0.0, 0.026, progress) *
                         smoothstep(0.0, headRadius, (1.0 - progress) * span);
            }
            float breakup = 1.0 - smoothstep(0.20, 0.70, trace);
            float neck = across / (mix(0.22, 0.86, trace) + 0.54 * bulge * breakup);
            float residue = bulge * breakup * smoothstep(0.0, 0.28, trace);
            float streak = exp(-neck * neck) * min(1.0, radius / width) *
                           mix(trace, residue, breakup * 0.92);
            wet += streak * 0.29 + bead * 0.38;
            film += streak + bead;
            float lateral = neck * streak + headX * bead;
            float vertical = headOffset * bead - gradient * lateral + along * bulge * breakup * streak;
            waterSlope += vec2(lateral, vertical);
        }
    }
    float moisture = side * clamp(Props.rainIntensity * weather.w, 0.0, 1.0) * Props.runoffStrength;
    wet = min(wet, 1.0) * moisture;
    film = clamp(film * moisture, 0.0, 1.0);
    // A cylindrical water lens concentrates light on one edge and shades the other.
    float crossLight = abs(n.z) > abs(n.x) ? Light.uLightDirWorld.x : Light.uLightDirWorld.z;
    float focus = clamp(waterSlope.x * crossLight - waterSlope.y * 0.55, -0.25, 0.7);
    o.baseColor *= 1.0 - wet * 0.3 + focus * moisture * 1.35;
    vec3 tangent = abs(n.z) > abs(n.x) ? vec3(1, 0, 0) : vec3(0, 0, 1);
    vec2 windOnWall = vec2(dot(weather.xyz, tangent), weather.y);
    vec2 ripple = GE_WaterRippleNormal(relSurface, windOnWall, waterTime,
                                      Props.waterRippleSize * dropSize) * Props.waterRippleStrength * film;
    vec2 slope = waterSlope * moisture * 3.0 + ripple;
    bool top = abs(n.y) > 0.65;
    vec2 beadUV = top ? p.xz : worldSurface;
    vec2 relBeadUV = top ? sIn.positionRelWS.xz : relSurface;
    float beadWetness = mix(weather.w, damp, Light.uClimate.w) * smoothstep(-0.2, 0.0, n.y + 0.1);
    vec2 downDir2D = top ? vec2(0.25, -0.96) : vec2(0.0, -1.0);
    // Keep falling streak size independent from the surface bead preset.
    float surfaceSize = Light.uRainElevation.z > 0.0 ? Light.uRainElevation.z : 1.0;
    // Steep faces shed larger drops, leaving smaller, more isolated beads.
    float beadScale = pow(dropSize * surfaceSize, 0.28) * mix(1.0, 0.65, side);
    beadWetness *= mix(1.0, 0.46, side);
    // Uneven adhesion and freshly swept paths break up otherwise uniform coverage.
    float retention = smoothstep(0.12, 0.75, GE_PuddleNoise(beadUV * 7.3));
    beadWetness *= mix(0.36, 1.0, retention) * (1.0 - film);
    GE_SurfaceBeadField beads = GE_SurfaceRainBeadsRich(
        beadUV, relBeadUV, downDir2D, side, Props.rainIntensity * beadWetness, beadScale, waterTime * Props.rainSpeed);
    o.baseColor *= 1.0 - beads.contactShadow * 0.28;
    float sharpness = clamp(Light.uRainElevation.w - 1.0, 0.0, 1.0);
    o.baseColor *= 1.0 + beads.internalCaustic * mix(0.45, 1.5, sharpness);
    film = max(film, beads.coverage);
    slope += beads.normalSlope;
    float puddleMask = smoothstep(0.15, 0.7, damp) * smoothstep(0.5, 0.85, n.y);
    vec2 impactRipples = GE_SurfaceRainRipples(p, sIn.positionRelWS, sIn.viewVectorWS, Props.rainIntensity * step(0.001, puddleMask),
        dropSize * Props.waterRippleSize * 10.0, Props.rainSpeed * Light.uWeatherWindCount.z,
        vec4(-1e30, -1e30, 1e30, 1e30)).xy;
    if (puddleMask > 0.001 && Props.rainIntensity * weather.w > 0.001)
    {
        slope += impactRipples * Props.waterRippleStrength * 2.2 * puddleMask;
        film = max(film, clamp(length(impactRipples) * 0.5 * puddleMask, 0.0, 0.65));
    }
    vec3 waterNormal = normalize(n + (top ? vec3(slope.x, 0, slope.y) : tangent * slope.x + vec3(0, slope.y, 0)));
    // Water reflects the sky and local lights as a separate dielectric layer;
    // the rough wall underneath retains its own normal and material response.
    o.clearCoat = film;
    o.clearCoatIor = 1.333;
    o.clearCoatRoughness = mix(0.06, 0.015, beads.coverage);
    o.coatNormalWS = waterNormal;
    o.coatDarkening = mix(0.1, 0.035, film);
#ifdef GE_CLEARCOAT_ENABLED
    o.roughness = mix(o.roughness, o.roughness * 0.75, wet);
#ifdef GE_COAT_NORMAL_ENABLED
    // Approximate the shift in the reflected environment seen through a curved water layer.
    o.normalWS = normalize(mix(n, waterNormal, o.metallic * film * mix(0.24, 0.65, sharpness)));
#else
    o.normalWS = waterNormal;
#endif
#else
    // Materials without the optional coat lobe still get a glossy wet region.
    o.roughness = mix(o.roughness, 0.055, smoothstep(0.0, 0.55, film));
    o.normalWS = waterNormal;
#endif
    return o;
}
