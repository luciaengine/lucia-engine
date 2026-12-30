diagnostic(off, derivative_uniformity);

// Shared by the startup lighting pass and the frame shaders.
// Uniform layout matches Globals in src/render.rs.
struct Globals{
    vp:mat4x4f, inv:mat4x4f, sun:mat4x4f, sky:mat4x4f, history:mat4x4f,
    eye:vec4f, light:vec4f, res:vec4f, motion:vec4f, wake:vec4f, sampleOffset:vec4f,
    windows:array<mat4x4f,6>, sources:array<vec4f,6>,
    mirror:mat4x4f, domeShift:vec4f, brink:vec2f, impact:vec2f,
    lipWidth:f32, lipHeight:f32, jetSpeed:f32, flightTime:f32,
    rockPools:array<vec4f,12>, priorEye:vec4f, windOrigin:vec4f, breeze:vec4f, skyMode:vec4f,
}
