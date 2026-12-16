#version 450
#include "Ocean/ocean_spray_gpu_common.glsl"
layout(std430, set = 0, binding = 1) readonly buffer Particles
{
    SprayParticle particles[];
};
layout(std430, set = 0, binding = 2) readonly buffer Visible
{
    uint visible[];
};
layout(location = 0) out vec2 uv;
layout(location = 1) out float opacity;
layout(location = 2) out float eyeDepth;
layout(location = 3) out float seed;
layout(location = 4) out vec4 radiance;
layout(location = 5) out float ageOut;
layout(location = 6) out vec3 viewDirOut;
layout(location = 7) out vec3 spriteRightOut;
layout(location = 8) out vec3 spriteUpOut;

// Exposure (s) a droplet's streak covers: fast droplets stretch along screen motion.
const float kSprayStreakSeconds = 0.025;

void main()
{
    const vec2 corners[6] =
        vec2[6](vec2(-1, -1), vec2(1, -1), vec2(-1, 1), vec2(-1, 1), vec2(1, -1), vec2(1, 1));
    SprayParticle p = particles[visible[gl_InstanceIndex]];
    float age = clamp(p.positionAge.w / max(p.velocityLife.w, 0.001), 0.0, 1.0);
    float s = p.look.w;
    bool isMist = s >= 0.38;
    vec2 corner = corners[gl_VertexIndex];
    float size = mix(p.look.x, p.look.y, isMist ? sqrt(age) : age);

    // Orient along velocity (droplets stabilize near zero speed; mist plumes fan downwind).
    vec2 screenVelocity = vec2(dot(p.velocityLife.xyz, cameraRight.xyz), dot(p.velocityLife.xyz, cameraUp.xyz));
    float screenSpeed = length(screenVelocity);
    vec2 velDir = screenSpeed > 1e-3 ? screenVelocity / screenSpeed : vec2(0.0, 1.0);
    vec2 along = screenSpeed > 0.35
        ? velDir
        : normalize(mix(vec2(0.0, 1.0), velDir, smoothstep(0.05, 0.35, screenSpeed)));

    float halfWidth = size;
    float halfLength = size;
    float flipX = 1.0;
    if (isMist)
    {
        // Velocity-aligned plume expansion adapted from heldeneye/storm-passage
        // (MIT; see Engine/Modules/Ocean/NOTICE).
        float velAlign = smoothstep(0.25, 3.0, screenSpeed);
        vec2 windDir2D = screenSpeed > 0.25 ? velDir : normalize(vec2(1.0, 0.2));
        float baseAngle = atan(windDir2D.y, windDir2D.x) + (fract(s * 17.3) - 0.5) * 0.75 - 0.26 * age;
        along = vec2(cos(baseAngle), sin(baseAngle));
        float aspect = mix(1.25, 1.85, velAlign * fract(s * 9.7));
        halfLength = size * aspect;
        if (screenVelocity.x < -0.05)
            flipX = -1.0;
    }
    else
    {
        halfLength = min(size + 0.5 * screenSpeed * kSprayStreakSeconds, size * 3.2);
    }

    vec3 alongWorld = cameraRight.xyz * along.x + cameraUp.xyz * along.y;
    vec3 acrossWorld = cameraUp.xyz * along.x - cameraRight.xyz * along.y;
    vec3 world = p.positionAge.xyz + acrossWorld * (corner.x * halfWidth) + alongWorld * (corner.y * halfLength);

    gl_Position = viewProjection * vec4(world, 1.0);
    uv = vec2(corner.x * flipX, corner.y);
    seed = s;
    radiance = p.radiance;
    ageOut = age;
    viewDirOut = normalize(camera.xyz - p.positionAge.xyz);
    spriteRightOut = acrossWorld;
    spriteUpOut = alongWorld;

    float fadeIn = smoothstep(0.0, 0.08, age);
    float fadeOut = isMist ? (1.0 - smoothstep(0.28, 1.0, age)) * (1.0 - 0.42 * age) : pow(1.0 - age, 1.4);
    opacity = p.look.z * fadeIn * fadeOut;
    eyeDepth = abs((viewMatrix * vec4(world, 1.0)).z);
}
