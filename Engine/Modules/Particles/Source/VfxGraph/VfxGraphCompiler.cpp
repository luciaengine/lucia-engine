#include "Particles/VfxGraph/VfxGraphCompiler.h"

#include "Types/FlatMap.h"
#include "Types/Fnv1a.h"
#include "Types/FormatNumber.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <functional>
#include <queue>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace GameEngine::Particles
{
namespace
{

constexpr uint32_t kMinWorkgroupSize = 1u;
constexpr uint32_t kMaxWorkgroupSize = 1024u;
constexpr uint32_t kUniformLaneFloats = 4u;

VfxSocketType ValueSocketType(const VfxValue& value) noexcept
{
    if (std::holds_alternative<Mathematics::Vector2>(value))
        return VfxSocketType::Vec2;
    if (std::holds_alternative<Mathematics::Vector3>(value))
        return VfxSocketType::Vec3;
    if (std::holds_alternative<Mathematics::Vector4>(value))
        return VfxSocketType::Vec4;
    if (std::holds_alternative<ColorLinear>(value))
        return VfxSocketType::Color;
    return VfxSocketType::Float;
}

uint32_t ValueComponentCount(VfxSocketType type) noexcept
{
    switch (type)
    {
    case VfxSocketType::Float:
        return 1u;
    case VfxSocketType::Vec2:
        return 2u;
    case VfxSocketType::Vec3:
        return 3u;
    case VfxSocketType::Vec4:
    case VfxSocketType::Color:
        return 4u;
    case VfxSocketType::Flow:
        return 1u;
    }
    return 1u;
}

std::string SanitizeIdentifier(std::string_view text)
{
    std::string sanitized;
    sanitized.reserve(text.size());
    for (const char character : text)
    {
        if (IsAsciiAlphanumeric(character) || character == '_')
            sanitized.push_back(character);
        else
            sanitized.push_back('_');
    }
    if (sanitized.empty() || (!IsAsciiLetter(sanitized.front()) && sanitized.front() != '_'))
        sanitized.insert(sanitized.begin(), '_');
    return sanitized;
}

std::string FormatShaderFloat(float value)
{
    std::string text = FormatFloat(value);
    if (text == "-0")
        text = "0";
    if (text.find('.') == std::string::npos && text.find('e') == std::string::npos &&
        text.find('E') == std::string::npos)
    {
        text.append(".0");
    }
    return text;
}

std::string FormatUniformName(uint32_t nodeId, std::string_view paramName)
{
    return std::format("u_n{}_{}", nodeId, SanitizeIdentifier(paramName));
}

void AppendDiagnostic(VfxGraphCompileResult& result,
                      VfxDiagnostic::Severity severity,
                      uint32_t nodeId,
                      std::string_view code,
                      std::string message)
{
    result.Diagnostics.push_back(VfxDiagnostic{
        .Level = severity,
        .NodeId = nodeId,
        .Code = std::string(code),
        .Message = std::move(message),
    });
}

const VfxUniformParam* FindUniform(const std::vector<VfxUniformParam>& uniforms,
                                   uint32_t nodeId,
                                   std::string_view paramName)
{
    for (const VfxUniformParam& uniform : uniforms)
    {
        if (uniform.NodeId == nodeId && uniform.ParameterName == paramName)
            return &uniform;
    }
    return nullptr;
}

std::string UniformExpr(const std::vector<VfxUniformParam>& uniforms,
                        uint32_t nodeId,
                        std::string_view paramName,
                        std::string_view swizzle,
                        std::string_view fallback)
{
    if (const VfxUniformParam* uniform = FindUniform(uniforms, nodeId, paramName))
        return std::format("vfxParams.{}.{}", uniform->Name, swizzle);
    return std::string(fallback);
}

std::string EmitUniformComment(const VfxUniformParam& uniform)
{
    if (const auto* scalar = std::get_if<float>(&uniform.DefaultValue))
        return std::format("default {}", FormatShaderFloat(*scalar));
    if (const auto* vec2 = std::get_if<Mathematics::Vector2>(&uniform.DefaultValue))
        return std::format("default ({}, {})", FormatShaderFloat(vec2->x), FormatShaderFloat(vec2->y));
    if (const auto* vec3 = std::get_if<Mathematics::Vector3>(&uniform.DefaultValue))
    {
        return std::format("default ({}, {}, {})",
                           FormatShaderFloat(vec3->x),
                           FormatShaderFloat(vec3->y),
                           FormatShaderFloat(vec3->z));
    }
    if (const auto* vec4 = std::get_if<Mathematics::Vector4>(&uniform.DefaultValue))
    {
        return std::format("default ({}, {}, {}, {})",
                           FormatShaderFloat(vec4->x),
                           FormatShaderFloat(vec4->y),
                           FormatShaderFloat(vec4->z),
                           FormatShaderFloat(vec4->w));
    }
    if (const auto* color = std::get_if<ColorLinear>(&uniform.DefaultValue))
    {
        return std::format("default ({}, {}, {}, {})",
                           FormatShaderFloat(color->r),
                           FormatShaderFloat(color->g),
                           FormatShaderFloat(color->b),
                           FormatShaderFloat(color->a));
    }
    return "default 0.0";
}

std::string EmitGlslCompute(const VfxGraph& graph,
                            const VfxGraphCompileResult& compiled,
                            uint32_t workgroupSize)
{
    std::string out;
    out.reserve(2048u);
    out += "#version 450\n";
    out += std::format("// Generated VFX GPU compute snippet (schema v{}, maxParticles={}, reachable={}, pruned={}).\n",
                       graph.Version(),
                       graph.MaxParticles(),
                       compiled.ExecutionOrder.size(),
                       compiled.PrunedNodeIds.size());
    out += "// Integrates with the GpuParticle std430 ABI in particle_gpu_common.glsl.\n\n";
    out += std::format("layout(local_size_x = {}, local_size_y = 1, local_size_z = 1) in;\n\n", workgroupSize);
    out += "struct VfxGpuParticle\n{\n";
    out += "    vec4 positionAge;\n";
    out += "    vec4 velocityLife;\n";
    out += "    vec4 color;\n";
    out += "    vec4 startColor;\n";
    out += "    vec4 endColor;\n";
    out += "    vec4 sizeRotSeedRibbon;\n";
    out += "    vec4 startEndSizeDragFlags;\n";
    out += "    vec4 prevPosAndRestitution;\n";
    out += "};\n\n";
    out += "layout(std430, set = 0, binding = 0) buffer ParticlesSSBO { VfxGpuParticle particles[]; };\n";
    out += "layout(std140, set = 0, binding = 5) uniform VfxGraphParams\n{\n";
    if (compiled.Uniforms.empty())
    {
        out += "    vec4 u_reserved;\n";
    }
    else
    {
        for (const VfxUniformParam& uniform : compiled.Uniforms)
        {
            out += std::format("    vec4 {}; // {} (offset {} floats, {})\n",
                               uniform.Name,
                               VfxSocketTypeToString(uniform.Type),
                               uniform.FloatOffset,
                               EmitUniformComment(uniform));
        }
    }
    out += "} vfxParams;\n\n";

    out += "vec3 VfxHashDirection(uint seed)\n{\n";
    out += "    uint h = seed * 747796405u + 2891336453u;\n";
    out += "    h = ((h >> ((h >> 28u) + 4u)) ^ h) * 277803737u;\n";
    out += "    h = (h >> 22u) ^ h;\n";
    out += "    float x = float(h & 1023u) / 511.5 - 1.0;\n";
    out += "    float y = float((h >> 10u) & 1023u) / 511.5 - 1.0;\n";
    out += "    float z = float((h >> 20u) & 1023u) / 511.5 - 1.0;\n";
    out += "    float lenSq = dot(vec3(x, y, z), vec3(x, y, z));\n";
    out += "    return lenSq > 1.0e-8 ? vec3(x, y, z) * inversesqrt(lenSq) : vec3(0.0, 1.0, 0.0);\n";
    out += "}\n\n";

    out += "void VfxEvaluateGraph(inout VfxGpuParticle particle, uint particleId, float deltaTime, float elapsedTime)\n{\n";
    out += "    vec3 pos = particle.positionAge.xyz;\n";
    out += "    vec3 vel = particle.velocityLife.xyz;\n";
    out += "    float age = particle.positionAge.w + max(deltaTime, 0.0);\n";
    out += "    float lifetime = max(particle.velocityLife.w, 1.0e-4);\n";
    out += "    float drag = 0.0;\n";
    out += "    uint spawnCount = 0u;\n";
    out += "    vec3 randDir = VfxHashDirection(particleId ^ 0x9E3779B9u);\n\n";

    for (const uint32_t nodeId : compiled.ExecutionOrder)
    {
        const VfxNode* node = graph.FindNode(nodeId);
        if (node == nullptr)
            continue;
        out += std::format("    // Node {}: {}\n", node->Id, VfxNodeTypeToString(node->Type));
        switch (node->Type)
        {
        case VfxNodeType::SpawnRate:
        {
            const std::string rate = UniformExpr(compiled.Uniforms, nodeId, "rate", "x", "0.0");
            out += std::format("    spawnCount += uint(max({} * max(deltaTime, 0.0), 0.0));\n", rate);
            break;
        }
        case VfxNodeType::SpawnBurst:
        {
            const std::string count = UniformExpr(compiled.Uniforms, nodeId, "count", "x", "0.0");
            const std::string delay = UniformExpr(compiled.Uniforms, nodeId, "delay", "x", "0.0");
            out += std::format("    if (elapsedTime >= {} && particle.positionAge.w <= 0.0) spawnCount += uint(max({}, 0.0));\n",
                               delay, count);
            break;
        }
        case VfxNodeType::InitPositionSphere:
        {
            const std::string center = UniformExpr(compiled.Uniforms, nodeId, "center", "xyz", "vec3(0.0)");
            const std::string radius = UniformExpr(compiled.Uniforms, nodeId, "radius", "x", "1.0");
            out += std::format("    if (particle.positionAge.w <= 0.0) pos = {} + randDir * max({}, 0.0);\n",
                               center, radius);
            break;
        }
        case VfxNodeType::InitPositionBox:
        {
            const std::string center = UniformExpr(compiled.Uniforms, nodeId, "center", "xyz", "vec3(0.0)");
            const std::string extents = UniformExpr(compiled.Uniforms, nodeId, "extents", "xyz", "vec3(1.0)");
            out += std::format("    if (particle.positionAge.w <= 0.0) pos = {} + randDir * max({}, vec3(0.0));\n",
                               center, extents);
            break;
        }
        case VfxNodeType::InitVelocity:
        {
            const std::string dir = UniformExpr(compiled.Uniforms, nodeId, "direction", "xyz", "vec3(0.0, 1.0, 0.0)");
            const std::string speed = UniformExpr(compiled.Uniforms, nodeId, "speed", "x", "1.0");
            const std::string spread = UniformExpr(compiled.Uniforms, nodeId, "spread", "x", "0.0");
            out += std::format("    if (particle.positionAge.w <= 0.0) {{ vec3 initDir_{} = {} + randDir * {}; if (dot(initDir_{}, initDir_{}) > 1.0e-12) vel = normalize(initDir_{}) * {}; }}\n",
                               nodeId, dir, spread, nodeId, nodeId, nodeId, speed);
            break;
        }
        case VfxNodeType::InitLifetime:
        {
            const std::string minLife = UniformExpr(compiled.Uniforms, nodeId, "minLife", "x", "1.0");
            const std::string maxLife = UniformExpr(compiled.Uniforms, nodeId, "maxLife", "x", "1.0");
            out += std::format("    if (particle.positionAge.w <= 0.0) lifetime = max(mix({}, {}, fract(randDir.x * 0.5 + 0.5)), 1.0e-4);\n",
                               minLife, maxLife);
            break;
        }
        case VfxNodeType::ForceGravity:
        {
            const std::string accel = UniformExpr(compiled.Uniforms, nodeId, "acceleration", "xyz", "vec3(0.0, -9.81, 0.0)");
            out += std::format("    vel += {} * deltaTime;\n", accel);
            break;
        }
        case VfxNodeType::ForceCurlNoise:
        {
            const std::string strength = UniformExpr(compiled.Uniforms, nodeId, "strength", "x", "0.0");
            const std::string freq = UniformExpr(compiled.Uniforms, nodeId, "frequency", "x", "1.0");
            const std::string scroll = UniformExpr(compiled.Uniforms, nodeId, "scrollSpeed", "x", "0.0");
            out += std::format("    vec3 curlArg_{} = pos * max({}, 1.0e-4) + vec3(elapsedTime * {});\n",
                               nodeId, freq, scroll);
            out += std::format("    vel += vec3(sin(curlArg_{}.y), cos(curlArg_{}.z), sin(curlArg_{}.x)) * ({} * deltaTime);\n",
                               nodeId, nodeId, nodeId, strength);
            break;
        }
        case VfxNodeType::ForceDrag:
        {
            const std::string coeff = UniformExpr(compiled.Uniforms, nodeId, "coefficient", "x", "0.0");
            out += std::format("    drag += max({}, 0.0);\n", coeff);
            break;
        }
        case VfxNodeType::ColorOverLife:
        {
            const std::string startCol = UniformExpr(compiled.Uniforms, nodeId, "startColor", "xyzw", "vec4(1.0)");
            const std::string endCol = UniformExpr(compiled.Uniforms, nodeId, "endColor", "xyzw", "vec4(1.0, 1.0, 1.0, 0.0)");
            out += std::format("    particle.startColor = {};\n", startCol);
            out += std::format("    particle.endColor = {};\n", endCol);
            out += "    particle.color = mix(particle.startColor, particle.endColor, clamp(age / lifetime, 0.0, 1.0));\n";
            break;
        }
        case VfxNodeType::SizeOverLife:
        {
            const std::string startSize = UniformExpr(compiled.Uniforms, nodeId, "startSize", "x", "0.25");
            const std::string endSize = UniformExpr(compiled.Uniforms, nodeId, "endSize", "x", "0.05");
            out += std::format("    particle.startEndSizeDragFlags.x = {};\n", startSize);
            out += std::format("    particle.startEndSizeDragFlags.y = {};\n", endSize);
            out += "    particle.sizeRotSeedRibbon.x = mix(particle.startEndSizeDragFlags.x, particle.startEndSizeDragFlags.y, clamp(age / lifetime, 0.0, 1.0));\n";
            break;
        }
        case VfxNodeType::BillboardOutput:
        {
            out += "    // Output mode: camera-facing billboard\n";
            out += "    particle.prevPosAndRestitution.xyz = particle.positionAge.xyz;\n";
            break;
        }
        case VfxNodeType::RibbonOutput:
        {
            out += "    // Output mode: camera-facing ribbon strip\n";
            out += "    particle.prevPosAndRestitution.xyz = particle.positionAge.xyz;\n";
            out += "    particle.startEndSizeDragFlags.w = uintBitsToFloat(floatBitsToUint(particle.startEndSizeDragFlags.w) | 2u);\n";
            break;
        }
        case VfxNodeType::MeshOutput:
        {
            const std::string meshSlot = UniformExpr(compiled.Uniforms, nodeId, "meshSlot", "x", "0.0");
            out += std::format("    // Output mode: instanced mesh slot {}\n", meshSlot);
            out += "    particle.prevPosAndRestitution.xyz = particle.positionAge.xyz;\n";
            break;
        }
        }
    }

    out += "\n    if (spawnCount > 0u && particle.positionAge.w <= 0.0)\n";
    out += "        particle.startEndSizeDragFlags.w = uintBitsToFloat(floatBitsToUint(particle.startEndSizeDragFlags.w) | 1u);\n";
    out += "    if (drag > 0.0) vel *= exp(-drag * max(deltaTime, 0.0));\n";
    out += "    pos += vel * max(deltaTime, 0.0);\n";
    out += "    particle.positionAge = vec4(pos, age);\n";
    out += "    particle.velocityLife = vec4(vel, lifetime);\n";
    out += "}\n\n";
    out += "void main()\n{\n";
    out += "    uint gid = gl_GlobalInvocationID.x;\n";
    out += std::format("    if (gid >= {}u) return;\n", graph.MaxParticles());
    out += "    VfxEvaluateGraph(particles[gid], gid, 1.0 / 60.0, 0.0);\n";
    out += "}\n";
    return out;
}

std::string EmitWgslCompute(const VfxGraph& graph,
                            const VfxGraphCompileResult& compiled,
                            uint32_t workgroupSize)
{
    std::string out;
    out.reserve(2048u);
    out += std::format("// Generated VFX GPU compute snippet (schema v{}, maxParticles={}, reachable={}, pruned={}).\n",
                       graph.Version(),
                       graph.MaxParticles(),
                       compiled.ExecutionOrder.size(),
                       compiled.PrunedNodeIds.size());
    out += "struct VfxGpuParticle {\n";
    out += "    positionAge: vec4<f32>,\n";
    out += "    velocityLife: vec4<f32>,\n";
    out += "    color: vec4<f32>,\n";
    out += "    startColor: vec4<f32>,\n";
    out += "    endColor: vec4<f32>,\n";
    out += "    sizeRotSeedRibbon: vec4<f32>,\n";
    out += "    startEndSizeDragFlags: vec4<f32>,\n";
    out += "    prevPosAndRestitution: vec4<f32>,\n";
    out += "};\n\n";
    out += "struct VfxGraphParams {\n";
    if (compiled.Uniforms.empty())
    {
        out += "    u_reserved: vec4<f32>,\n";
    }
    else
    {
        for (const VfxUniformParam& uniform : compiled.Uniforms)
        {
            out += std::format("    {}: vec4<f32>, // {} (offset {} floats, {})\n",
                               uniform.Name,
                               VfxSocketTypeToString(uniform.Type),
                               uniform.FloatOffset,
                               EmitUniformComment(uniform));
        }
    }
    out += "};\n\n";
    out += "@group(0) @binding(0) var<storage, read_write> particles: array<VfxGpuParticle>;\n";
    out += "@group(0) @binding(5) var<uniform> vfxParams: VfxGraphParams;\n\n";
    out += "fn vfxHashDirection(seed: u32) -> vec3<f32> {\n";
    out += "    var state = seed * 747796405u + 2891336453u;\n";
    out += "    state = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;\n";
    out += "    state = (state >> 22u) ^ state;\n";
    out += "    let x = f32(state & 1023u) / 511.5 - 1.0;\n";
    out += "    let y = f32((state >> 10u) & 1023u) / 511.5 - 1.0;\n";
    out += "    let z = f32((state >> 20u) & 1023u) / 511.5 - 1.0;\n";
    out += "    let dir = vec3<f32>(x, y, z);\n";
    out += "    let lenSq = dot(dir, dir);\n";
    out += "    return select(vec3<f32>(0.0, 1.0, 0.0), dir * inverseSqrt(lenSq), lenSq > 1.0e-8);\n";
    out += "}\n\n";
    out += std::format("@compute @workgroup_size({}, 1, 1)\n", workgroupSize);
    out += "fn main(@builtin(global_invocation_id) gid: vec3<u32>) {\n";
    out += std::format("    if (gid.x >= {}u) {{ return; }}\n", graph.MaxParticles());
    out += "    let deltaTime: f32 = 1.0 / 60.0;\n";
    out += "    let elapsedTime: f32 = 0.0;\n";
    out += "    var particle = particles[gid.x];\n";
    out += "    let wasBorn = particle.positionAge.w <= 0.0;\n";
    out += "    var pos = particle.positionAge.xyz;\n";
    out += "    var vel = particle.velocityLife.xyz;\n";
    out += "    let age = particle.positionAge.w + deltaTime;\n";
    out += "    var lifetime = max(particle.velocityLife.w, 0.0001);\n";
    out += "    var drag: f32 = 0.0;\n";
    out += "    var spawnCount: u32 = 0u;\n";
    out += "    let randDir = vfxHashDirection(gid.x ^ 0x9E3779B9u);\n";

    for (const uint32_t nodeId : compiled.ExecutionOrder)
    {
        const VfxNode* node = graph.FindNode(nodeId);
        if (node == nullptr)
            continue;
        out += std::format("    // Node {}: {}\n", node->Id, VfxNodeTypeToString(node->Type));
        switch (node->Type)
        {
        case VfxNodeType::SpawnRate:
        {
            const std::string rate = UniformExpr(compiled.Uniforms, nodeId, "rate", "x", "0.0");
            out += std::format("    spawnCount += u32(max({} * deltaTime, 0.0));\n", rate);
            break;
        }
        case VfxNodeType::SpawnBurst:
        {
            const std::string count = UniformExpr(compiled.Uniforms, nodeId, "count", "x", "0.0");
            const std::string delay = UniformExpr(compiled.Uniforms, nodeId, "delay", "x", "0.0");
            out += std::format("    if (elapsedTime >= {} && wasBorn) {{ spawnCount += u32(max({}, 0.0)); }}\n",
                               delay, count);
            break;
        }
        case VfxNodeType::InitPositionSphere:
        {
            const std::string center = UniformExpr(compiled.Uniforms, nodeId, "center", "xyz", "vec3<f32>(0.0)");
            const std::string radius = UniformExpr(compiled.Uniforms, nodeId, "radius", "x", "1.0");
            out += std::format("    if (wasBorn) {{ pos = {} + randDir * max({}, 0.0); }}\n", center, radius);
            break;
        }
        case VfxNodeType::InitPositionBox:
        {
            const std::string center = UniformExpr(compiled.Uniforms, nodeId, "center", "xyz", "vec3<f32>(0.0)");
            const std::string extents = UniformExpr(compiled.Uniforms, nodeId, "extents", "xyz", "vec3<f32>(1.0)");
            out += std::format("    if (wasBorn) {{ pos = {} + randDir * max({}, vec3<f32>(0.0)); }}\n", center, extents);
            break;
        }
        case VfxNodeType::InitVelocity:
        {
            const std::string dir = UniformExpr(compiled.Uniforms, nodeId, "direction", "xyz", "vec3<f32>(0.0, 1.0, 0.0)");
            const std::string speed = UniformExpr(compiled.Uniforms, nodeId, "speed", "x", "1.0");
            const std::string spread = UniformExpr(compiled.Uniforms, nodeId, "spread", "x", "0.0");
            out += std::format("    if (wasBorn) {{ let initDir_{} = {} + randDir * {}; if (dot(initDir_{}, initDir_{}) > 1.0e-12) {{ vel = normalize(initDir_{}) * {}; }} }}\n",
                               nodeId, dir, spread, nodeId, nodeId, nodeId, speed);
            break;
        }
        case VfxNodeType::InitLifetime:
        {
            const std::string minLife = UniformExpr(compiled.Uniforms, nodeId, "minLife", "x", "1.0");
            const std::string maxLife = UniformExpr(compiled.Uniforms, nodeId, "maxLife", "x", "1.0");
            out += std::format("    if (wasBorn) {{ lifetime = max(mix({}, {}, fract(randDir.x * 0.5 + 0.5)), 0.0001); }}\n",
                               minLife, maxLife);
            break;
        }
        case VfxNodeType::ForceGravity:
        {
            const std::string accel = UniformExpr(compiled.Uniforms, nodeId, "acceleration", "xyz", "vec3<f32>(0.0, -9.81, 0.0)");
            out += std::format("    vel += {} * deltaTime;\n", accel);
            break;
        }
        case VfxNodeType::ForceCurlNoise:
        {
            const std::string strength = UniformExpr(compiled.Uniforms, nodeId, "strength", "x", "0.0");
            const std::string freq = UniformExpr(compiled.Uniforms, nodeId, "frequency", "x", "1.0");
            const std::string scroll = UniformExpr(compiled.Uniforms, nodeId, "scrollSpeed", "x", "0.0");
            out += std::format("    let curlArg_{} = pos * max({}, 0.0001) + vec3<f32>(elapsedTime * {});\n",
                               nodeId, freq, scroll);
            out += std::format("    vel += vec3<f32>(sin(curlArg_{}.y), cos(curlArg_{}.z), sin(curlArg_{}.x)) * ({} * deltaTime);\n",
                               nodeId, nodeId, nodeId, strength);
            break;
        }
        case VfxNodeType::ForceDrag:
        {
            const std::string coeff = UniformExpr(compiled.Uniforms, nodeId, "coefficient", "x", "0.0");
            out += std::format("    drag += max({}, 0.0);\n", coeff);
            break;
        }
        case VfxNodeType::ColorOverLife:
        {
            const std::string startCol = UniformExpr(compiled.Uniforms, nodeId, "startColor", "xyzw", "vec4<f32>(1.0)");
            const std::string endCol = UniformExpr(compiled.Uniforms, nodeId, "endColor", "xyzw", "vec4<f32>(1.0, 1.0, 1.0, 0.0)");
            out += std::format("    particle.startColor = {};\n", startCol);
            out += std::format("    particle.endColor = {};\n", endCol);
            out += "    particle.color = mix(particle.startColor, particle.endColor, clamp(age / lifetime, 0.0, 1.0));\n";
            break;
        }
        case VfxNodeType::SizeOverLife:
        {
            const std::string startSize = UniformExpr(compiled.Uniforms, nodeId, "startSize", "x", "0.25");
            const std::string endSize = UniformExpr(compiled.Uniforms, nodeId, "endSize", "x", "0.05");
            out += std::format("    particle.startEndSizeDragFlags.x = {};\n", startSize);
            out += std::format("    particle.startEndSizeDragFlags.y = {};\n", endSize);
            out += "    particle.sizeRotSeedRibbon.x = mix(particle.startEndSizeDragFlags.x, particle.startEndSizeDragFlags.y, clamp(age / lifetime, 0.0, 1.0));\n";
            break;
        }
        case VfxNodeType::BillboardOutput:
            out += "    particle.prevPosAndRestitution = vec4<f32>(particle.positionAge.xyz, particle.prevPosAndRestitution.w);\n";
            break;
        case VfxNodeType::RibbonOutput:
            out += "    particle.prevPosAndRestitution = vec4<f32>(particle.positionAge.xyz, particle.prevPosAndRestitution.w);\n";
            out += "    particle.startEndSizeDragFlags.w = bitcast<f32>(bitcast<u32>(particle.startEndSizeDragFlags.w) | 2u);\n";
            break;
        case VfxNodeType::MeshOutput:
        {
            const std::string meshSlot = UniformExpr(compiled.Uniforms, nodeId, "meshSlot", "x", "0.0");
            out += std::format("    // Output mode: instanced mesh slot {}\n", meshSlot);
            out += "    particle.prevPosAndRestitution = vec4<f32>(particle.positionAge.xyz, particle.prevPosAndRestitution.w);\n";
            break;
        }
        }
    }

    out += "    if (spawnCount > 0u && wasBorn) { particle.startEndSizeDragFlags.w = bitcast<f32>(bitcast<u32>(particle.startEndSizeDragFlags.w) | 1u); }\n";
    out += "    if (drag > 0.0) { vel *= exp(-drag * deltaTime); }\n";
    out += "    pos += vel * deltaTime;\n";
    out += "    particle.positionAge = vec4<f32>(pos, age);\n";
    out += "    particle.velocityLife = vec4<f32>(vel, lifetime);\n";
    out += "    particles[gid.x] = particle;\n";
    out += "}\n";
    return out;
}

uint64_t ComputeResultHash(const VfxGraphCompileResult& result) noexcept
{
    uint64_t hash = Hashing::kFnv1a64OffsetBasis;
    for (const uint32_t nodeId : result.ExecutionOrder)
        hash = Hashing::Fnv1a64Value(hash, nodeId);
    hash = Hashing::Fnv1a64(result.GlslSource, hash);
    hash = Hashing::Fnv1a64(result.WgslSource, hash);
    return hash;
}

} // namespace

VfxGraphCompileResult VfxGraphCompiler::Compile(const VfxGraph& graph,
                                                const VfxGraphCompileOptions& options)
{
    VfxGraphCompileResult result;

    if (!graph.Validate(result.Diagnostics))
        return result;

    if (options.WorkgroupSize < kMinWorkgroupSize || options.WorkgroupSize > kMaxWorkgroupSize)
    {
        AppendDiagnostic(result,
                         VfxDiagnostic::Severity::Error,
                         0u,
                         "VFX_WORKGROUP_SIZE",
                         std::format("Workgroup size {} is outside [{}, {}].",
                                     options.WorkgroupSize, kMinWorkgroupSize, kMaxWorkgroupSize));
        return result;
    }

    std::vector<uint32_t> outputNodeIds;
    for (const VfxNode& node : graph.Nodes())
    {
        if (IsVfxOutputNode(node.Type))
            outputNodeIds.push_back(node.Id);
    }
    if (outputNodeIds.empty())
    {
        AppendDiagnostic(result,
                         VfxDiagnostic::Severity::Error,
                         0u,
                         "VFX_NO_OUTPUT",
                         "VFX graph has no output node (BillboardOutput, RibbonOutput, or MeshOutput).");
        return result;
    }
    std::sort(outputNodeIds.begin(), outputNodeIds.end());

    // Reverse reachability from outputs across both flow and data links.
    std::unordered_set<uint32_t> reachable;
    std::priority_queue<uint32_t, std::vector<uint32_t>, std::greater<uint32_t>> frontier;
    for (const uint32_t outputId : outputNodeIds)
    {
        if (reachable.insert(outputId).second)
            frontier.push(outputId);
    }
    while (!frontier.empty())
    {
        const uint32_t current = frontier.top();
        frontier.pop();
        for (const VfxLink& link : graph.Links())
        {
            if (link.TargetNodeId != current)
                continue;
            if (reachable.insert(link.SourceNodeId).second)
                frontier.push(link.SourceNodeId);
        }
    }

    for (const VfxNode& node : graph.Nodes())
    {
        if (!reachable.contains(node.Id))
            result.PrunedNodeIds.push_back(node.Id);
    }
    std::sort(result.PrunedNodeIds.begin(), result.PrunedNodeIds.end());
    for (const uint32_t prunedId : result.PrunedNodeIds)
    {
        const VfxNode* prunedNode = graph.FindNode(prunedId);
        const std::string_view typeName =
            prunedNode != nullptr ? VfxNodeTypeToString(prunedNode->Type) : std::string_view("Node");
        AppendDiagnostic(result,
                         VfxDiagnostic::Severity::Info,
                         prunedId,
                         "VFX_NODE_PRUNED",
                         std::format("Pruned unreachable {} node {}.", typeName, prunedId));
    }

    // Kahn's topological sort over the reachable subgraph with min-id tie-breaking.
    FlatMap<uint32_t, size_t> inDegree;
    FlatMap<uint32_t, std::vector<uint32_t>> outgoing;
    for (const uint32_t nodeId : reachable)
    {
        inDegree.InsertOrAssign(nodeId, 0u);
        outgoing.InsertOrAssign(nodeId, {});
    }
    for (const VfxLink& link : graph.Links())
    {
        if (!reachable.contains(link.SourceNodeId) || !reachable.contains(link.TargetNodeId))
            continue;
        if (std::vector<uint32_t>* targets = outgoing.Find(link.SourceNodeId))
            targets->push_back(link.TargetNodeId);
        if (size_t* degree = inDegree.Find(link.TargetNodeId))
            ++(*degree);
    }

    std::priority_queue<uint32_t, std::vector<uint32_t>, std::greater<uint32_t>> ready;
    for (const auto& [nodeId, degree] : inDegree)
    {
        if (degree == 0u)
            ready.push(nodeId);
    }

    result.ExecutionOrder.reserve(reachable.size());
    while (!ready.empty())
    {
        const uint32_t current = ready.top();
        ready.pop();
        result.ExecutionOrder.push_back(current);
        if (std::vector<uint32_t>* targets = outgoing.Find(current))
        {
            std::sort(targets->begin(), targets->end());
            for (const uint32_t targetId : *targets)
            {
                if (size_t* degree = inDegree.Find(targetId))
                {
                    if (*degree > 0u && --(*degree) == 0u)
                        ready.push(targetId);
                }
            }
        }
    }

    if (result.ExecutionOrder.size() != reachable.size())
    {
        AppendDiagnostic(result,
                         VfxDiagnostic::Severity::Error,
                         0u,
                         "VFX_CYCLE",
                         "Reachable VFX subgraph contains a cycle.");
        return result;
    }

    // Extract deterministic vec4-aligned uniforms in execution order (FlatMap sorts parameter names).
    uint32_t nextFloatOffset = 0u;
    for (const uint32_t nodeId : result.ExecutionOrder)
    {
        const VfxNode* node = graph.FindNode(nodeId);
        if (node == nullptr)
            continue;
        for (const auto& [paramName, paramValue] : node->Parameters)
        {
            const VfxSocketType type = ValueSocketType(paramValue);
            result.Uniforms.push_back(VfxUniformParam{
                .Name = FormatUniformName(nodeId, paramName),
                .NodeId = nodeId,
                .ParameterName = paramName,
                .Type = type,
                .DefaultValue = paramValue,
                .FloatOffset = nextFloatOffset,
                .ComponentCount = ValueComponentCount(type),
            });
            nextFloatOffset += kUniformLaneFloats;
        }
    }
    result.UniformBufferFloatCount = nextFloatOffset;

    if (options.Target == VfxShaderTarget::GlslCompute || options.Target == VfxShaderTarget::Both)
        result.GlslSource = EmitGlslCompute(graph, result, options.WorkgroupSize);
    if (options.Target == VfxShaderTarget::WgslCompute || options.Target == VfxShaderTarget::Both)
        result.WgslSource = EmitWgslCompute(graph, result, options.WorkgroupSize);

    result.ContentHash = ComputeResultHash(result);
    result.Success = true;
    return result;
}

} // namespace GameEngine::Particles
