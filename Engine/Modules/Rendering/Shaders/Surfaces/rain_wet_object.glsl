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
        float frequency = mix(6.0, 13.0, size);
        float phase = p.y * frequency + 32.0 * seed;
        float bend = 0.009 * sin(phase) + 0.003 * sin(phase * 2.71 + seed)
                   + 0.0009 * sin(phase * 7.83);
        float bulgePhase = phase * 5.37 + 19.0 * size + sin(phase * 3.2);
        float bulge = smoothstep(0.52, 1.0, sin(bulgePhase));
        float pinch = 0.88 + 0.23 * sin(phase * 4.13 + 19.0 * size) + 0.46 * bulge;
        float radius = (longRun ? mix(0.0011, 0.0024, size) : mix(0.0005, 0.00135, size)) * dropSize;
        float width = max(radius * pinch, pixelWidth * 0.72);
        float across = (horizontal - center - bend) / width;
        if (abs(across) > 3.2)
            continue;
        float column = exp(-across * across) * min(1.0, radius / width);
        // Tilt the water normal across each bend and along the raised edge of a pinned bulge.
        float gradient = frequency * (0.009 * cos(phase) + 0.00813 * cos(phase * 2.71 + seed)
                                      + 0.007047 * cos(phase * 7.83));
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
            float bead = column * exp(-headOffset * headOffset) * activeDrop *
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
                trace *= smoothstep(0.0, 0.026, min(progress, 1.0 - progress));
            }
            float neck = across / mix(0.32, 0.91, trace);
            float streak = exp(-neck * neck) * trace * min(1.0, radius / width);
            wet += streak * 0.34 + bead * 0.42;
            film += streak + bead;
            float lateral = neck * streak + across * bead;
            float vertical = headOffset * bead - gradient * lateral - bulge * cos(bulgePhase) * streak * 0.55;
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
        beadUV, relBeadUV, downDir2D, side, Props.rainIntensity * beadWetness, beadScale);
    o.baseColor *= 1.0 - beads.contactShadow * 0.28;
    float sharpness = clamp(Light.uRainElevation.w - 1.0, 0.0, 1.0);
    o.baseColor *= 1.0 + beads.internalCaustic * mix(0.35, 0.92, sharpness);
    film = max(film, beads.coverage);
    slope += beads.normalSlope;
    float puddleMask = smoothstep(0.15, 0.7, damp) * smoothstep(0.5, 0.85, n.y);
    vec2 impactRipples = GE_SurfaceRainRipples(
        p.xz, sIn.positionRelWS.xz, waterTime, Props.rainIntensity * weather.w * puddleMask,
        1.0 / max(Props.waterRippleSize * dropSize, 0.06));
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
    o.normalWS = normalize(mix(n, waterNormal, o.metallic * film * mix(0.18, 0.48, sharpness)));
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
