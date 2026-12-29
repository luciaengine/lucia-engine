#include "Particles/VfxGraph/VfxGraphCompiler.h"

#include "Types/FlatMap.h"
#include "Types/FlatSet.h"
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
        case VfxNodeType::SpawnPeriodic:
        {
            const std::string count = UniformExpr(compiled.Uniforms, nodeId, "count", "x", "16.0");
            const std::string period = UniformExpr(compiled.Uniforms, nodeId, "period", "x", "0.5");
            out += std::format("    if (mod(elapsedTime, max({}, 0.01)) < max(deltaTime, 0.0) && particle.positionAge.w <= 0.0) spawnCount += uint(max({}, 0.0));\n",
                               period, count);
            break;
        }
        case VfxNodeType::SpawnOnDistance:
        {
            const std::string distance = UniformExpr(compiled.Uniforms, nodeId, "distance", "x", "0.25");
            const std::string minSpeed = UniformExpr(compiled.Uniforms, nodeId, "minSpeed", "x", "0.1");
            out += std::format("    if (length(vel) >= max({}, 0.0) && length(vel) * max(deltaTime, 0.0) >= max({}, 0.001)) spawnCount += 1u;\n",
                               minSpeed, distance);
            break;
        }
        case VfxNodeType::InitPositionCone:
        {
            const std::string origin = UniformExpr(compiled.Uniforms, nodeId, "origin", "xyz", "vec3(0.0)");
            const std::string radius = UniformExpr(compiled.Uniforms, nodeId, "radius", "x", "0.5");
            const std::string height = UniformExpr(compiled.Uniforms, nodeId, "height", "x", "1.0");
            out += std::format("    if (particle.positionAge.w <= 0.0) {{ float h_{} = fract(randDir.y * 0.5 + 0.5); float a_{} = (randDir.x * 0.5 + 0.5) * 6.2831853; float r_{} = max({}, 0.0) * h_{}; pos = {} + vec3(cos(a_{}) * r_{}, h_{} * max({}, 0.0), sin(a_{}) * r_{}); }}\n",
                               nodeId, nodeId, nodeId, radius, nodeId, origin, nodeId, nodeId, nodeId, height, nodeId, nodeId);
            break;
        }
        case VfxNodeType::InitPositionRing:
        {
            const std::string center = UniformExpr(compiled.Uniforms, nodeId, "center", "xyz", "vec3(0.0)");
            const std::string radius = UniformExpr(compiled.Uniforms, nodeId, "radius", "x", "1.0");
            const std::string thickness = UniformExpr(compiled.Uniforms, nodeId, "thickness", "x", "0.1");
            out += std::format("    if (particle.positionAge.w <= 0.0) {{ float a_{} = (randDir.x * 0.5 + 0.5) * 6.2831853; float r_{} = max({}, 0.0) + randDir.z * max({}, 0.0); pos = {} + vec3(cos(a_{}) * r_{}, 0.0, sin(a_{}) * r_{}); }}\n",
                               nodeId, nodeId, radius, thickness, center, nodeId, nodeId, nodeId, nodeId);
            break;
        }
        case VfxNodeType::InitVelocityCone:
        {
            const std::string axis = UniformExpr(compiled.Uniforms, nodeId, "axis", "xyz", "vec3(0.0, 1.0, 0.0)");
            const std::string angle = UniformExpr(compiled.Uniforms, nodeId, "angle", "x", "0.45");
            const std::string speed = UniformExpr(compiled.Uniforms, nodeId, "speed", "x", "4.0");
            out += std::format("    if (particle.positionAge.w <= 0.0) {{ vec3 coneAxis_{} = normalize(dot({}, {}) > 1.0e-8 ? {} : vec3(0.0, 1.0, 0.0)); vec3 coneRef_{} = abs(coneAxis_{}.y) > 0.9 ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 1.0, 0.0); vec3 coneT_{} = normalize(cross(coneAxis_{}, coneRef_{})); vec3 coneB_{} = cross(coneAxis_{}, coneT_{}); float coneAz_{} = (randDir.x * 0.5 + 0.5) * 6.2831853; float coneSp_{} = tan(clamp({}, 0.0, 1.4)) * fract(abs(randDir.z) * 1.37); vel = normalize(coneAxis_{} + (coneT_{} * cos(coneAz_{}) + coneB_{} * sin(coneAz_{})) * coneSp_{}) * {}; }}\n",
                               nodeId, axis, axis, axis, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, angle, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, speed);
            break;
        }
        case VfxNodeType::InitSize:
        {
            const std::string minSize = UniformExpr(compiled.Uniforms, nodeId, "minSize", "x", "0.15");
            const std::string maxSize = UniformExpr(compiled.Uniforms, nodeId, "maxSize", "x", "0.35");
            out += std::format("    if (particle.positionAge.w <= 0.0) particle.sizeRotSeedRibbon.x = max(mix({}, {}, fract(randDir.y * 0.5 + 0.5)), 0.001);\n",
                               minSize, maxSize);
            break;
        }
        case VfxNodeType::InitColor:
        {
            const std::string color = UniformExpr(compiled.Uniforms, nodeId, "color", "xyzw", "vec4(1.0)");
            out += std::format("    if (particle.positionAge.w <= 0.0) {{ particle.startColor = {}; particle.color = {}; }}\n",
                               color, color);
            break;
        }
        case VfxNodeType::InitRotation:
        {
            const std::string minAngle = UniformExpr(compiled.Uniforms, nodeId, "minAngle", "x", "0.0");
            const std::string maxAngle = UniformExpr(compiled.Uniforms, nodeId, "maxAngle", "x", "6.2831853");
            out += std::format("    if (particle.positionAge.w <= 0.0) particle.sizeRotSeedRibbon.y = mix({}, {}, fract(randDir.z * 0.5 + 0.5));\n",
                               minAngle, maxAngle);
            break;
        }
        case VfxNodeType::ForceVortex:
        {
            const std::string axis = UniformExpr(compiled.Uniforms, nodeId, "axis", "xyz", "vec3(0.0, 1.0, 0.0)");
            const std::string center = UniformExpr(compiled.Uniforms, nodeId, "center", "xyz", "vec3(0.0)");
            const std::string strength = UniformExpr(compiled.Uniforms, nodeId, "strength", "x", "3.0");
            out += std::format("    vec3 vAxis_{} = normalize(dot({}, {}) > 1.0e-8 ? {} : vec3(0.0, 1.0, 0.0));\n",
                               nodeId, axis, axis, axis);
            out += std::format("    vec3 vDelta_{} = pos - {};\n", nodeId, center);
            out += std::format("    vel += normalize(cross(vAxis_{}, vDelta_{}) + vec3(1.0e-5, 0.0, 0.0)) * ({} * deltaTime);\n",
                               nodeId, nodeId, strength);
            break;
        }
        case VfxNodeType::ForcePointAttractor:
        {
            const std::string target = UniformExpr(compiled.Uniforms, nodeId, "target", "xyz", "vec3(0.0, 1.0, 0.0)");
            const std::string strength = UniformExpr(compiled.Uniforms, nodeId, "strength", "x", "6.0");
            const std::string radius = UniformExpr(compiled.Uniforms, nodeId, "radius", "x", "4.0");
            out += std::format("    vec3 attrTo_{} = {} - pos; float attrDist_{} = length(attrTo_{});\n",
                               nodeId, target, nodeId, nodeId);
            out += std::format("    if (attrDist_{} > 1.0e-4 && attrDist_{} < max({}, 0.01)) vel += (attrTo_{} / attrDist_{}) * ({} * (1.0 - attrDist_{} / max({}, 0.01)) * deltaTime);\n",
                               nodeId, nodeId, radius, nodeId, nodeId, strength, nodeId, radius);
            break;
        }
        case VfxNodeType::ForceWind:
        {
            const std::string direction = UniformExpr(compiled.Uniforms, nodeId, "direction", "xyz", "vec3(1.0, 0.0, 0.0)");
            const std::string strength = UniformExpr(compiled.Uniforms, nodeId, "strength", "x", "2.0");
            const std::string gust = UniformExpr(compiled.Uniforms, nodeId, "gustFrequency", "x", "1.0");
            out += std::format("    vec3 windDir_{} = normalize(dot({}, {}) > 1.0e-8 ? {} : vec3(1.0, 0.0, 0.0));\n",
                               nodeId, direction, direction, direction);
            out += std::format("    vel += windDir_{} * ({} * (0.65 + 0.35 * sin(elapsedTime * max({}, 0.0) + pos.x * 0.5)) * deltaTime);\n",
                               nodeId, strength, gust);
            break;
        }
        case VfxNodeType::ForceTurbulence:
        {
            const std::string strength = UniformExpr(compiled.Uniforms, nodeId, "strength", "x", "1.5");
            const std::string freq = UniformExpr(compiled.Uniforms, nodeId, "frequency", "x", "1.25");
            const std::string octaves = UniformExpr(compiled.Uniforms, nodeId, "octaves", "x", "2.0");
            out += std::format("    vec3 turb_{} = vec3(0.0); float turbFreq_{} = max({}, 0.01); float turbAmp_{} = 1.0;\n",
                               nodeId, nodeId, freq, nodeId);
            out += std::format("    for (int oct_{} = 0; oct_{} < clamp(int({}), 1, 4); ++oct_{}) {{ vec3 tp_{} = pos * turbFreq_{} + vec3(elapsedTime * 0.4); turb_{} += vec3(sin(tp_{}.y + tp_{}.z), cos(tp_{}.z - tp_{}.x), sin(tp_{}.x + tp_{}.y)) * turbAmp_{}; turbFreq_{} *= 2.0; turbAmp_{} *= 0.5; }}\n",
                               nodeId, nodeId, octaves, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId);
            out += std::format("    vel += turb_{} * ({} * deltaTime);\n", nodeId, strength);
            break;
        }
        case VfxNodeType::AlphaOverLife:
        {
            const std::string startAlpha = UniformExpr(compiled.Uniforms, nodeId, "startAlpha", "x", "1.0");
            const std::string endAlpha = UniformExpr(compiled.Uniforms, nodeId, "endAlpha", "x", "0.0");
            out += std::format("    particle.color.a = clamp(mix({}, {}, clamp(age / lifetime, 0.0, 1.0)), 0.0, 1.0);\n",
                               startAlpha, endAlpha);
            break;
        }
        case VfxNodeType::VelocityOverLife:
        {
            const std::string startScale = UniformExpr(compiled.Uniforms, nodeId, "startScale", "x", "1.0");
            const std::string endScale = UniformExpr(compiled.Uniforms, nodeId, "endScale", "x", "0.25");
            out += std::format("    vel *= mix({}, {}, clamp(age / lifetime, 0.0, 1.0));\n",
                               startScale, endScale);
            break;
        }
        case VfxNodeType::RotationOverLife:
        {
            const std::string angularSpeed = UniformExpr(compiled.Uniforms, nodeId, "angularSpeed", "x", "1.5");
            out += std::format("    particle.sizeRotSeedRibbon.y += {} * max(deltaTime, 0.0);\n", angularSpeed);
            break;
        }
        case VfxNodeType::SubUvAnimation:
        {
            const std::string columns = UniformExpr(compiled.Uniforms, nodeId, "columns", "x", "4.0");
            const std::string rows = UniformExpr(compiled.Uniforms, nodeId, "rows", "x", "4.0");
            const std::string speed = UniformExpr(compiled.Uniforms, nodeId, "speed", "x", "1.0");
            out += std::format("    float subCount_{} = max({}, 1.0) * max({}, 1.0);\n", nodeId, columns, rows);
            out += std::format("    particle.sizeRotSeedRibbon.w = floor(fract(clamp(age / lifetime, 0.0, 0.9999) * max({}, 0.0)) * subCount_{});\n",
                               speed, nodeId);
            break;
        }
        case VfxNodeType::CollisionPlane:
        {
            const std::string point = UniformExpr(compiled.Uniforms, nodeId, "point", "xyz", "vec3(0.0)");
            const std::string normal = UniformExpr(compiled.Uniforms, nodeId, "normal", "xyz", "vec3(0.0, 1.0, 0.0)");
            const std::string bounce = UniformExpr(compiled.Uniforms, nodeId, "bounce", "x", "0.4");
            const std::string friction = UniformExpr(compiled.Uniforms, nodeId, "friction", "x", "0.2");
            out += std::format("    vec3 cpN_{} = normalize(dot({}, {}) > 1.0e-8 ? {} : vec3(0.0, 1.0, 0.0));\n",
                               nodeId, normal, normal, normal);
            out += std::format("    float cpDist_{} = dot(pos - {}, cpN_{});\n", nodeId, point, nodeId);
            out += std::format("    if (cpDist_{} < 0.0) {{ pos -= cpN_{} * cpDist_{}; float cpVn_{} = dot(vel, cpN_{}); if (cpVn_{} < 0.0) {{ vec3 cpVt_{} = vel - cpN_{} * cpVn_{}; vel = cpVt_{} * (1.0 - clamp({}, 0.0, 1.0)) - cpN_{} * (cpVn_{} * clamp({}, 0.0, 1.0)); }} }}\n",
                               nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, friction, nodeId, nodeId, bounce);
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
        case VfxNodeType::SpawnPeriodic:
        {
            const std::string count = UniformExpr(compiled.Uniforms, nodeId, "count", "x", "16.0");
            const std::string period = UniformExpr(compiled.Uniforms, nodeId, "period", "x", "0.5");
            out += std::format("    let spPeriod_{} = max({}, 0.01);\n", nodeId, period);
            out += std::format("    if ((elapsedTime - floor(elapsedTime / spPeriod_{}) * spPeriod_{}) < deltaTime && wasBorn) {{ spawnCount += u32(max({}, 0.0)); }}\n",
                               nodeId, nodeId, count);
            break;
        }
        case VfxNodeType::SpawnOnDistance:
        {
            const std::string distance = UniformExpr(compiled.Uniforms, nodeId, "distance", "x", "0.25");
            const std::string minSpeed = UniformExpr(compiled.Uniforms, nodeId, "minSpeed", "x", "0.1");
            out += std::format("    if (length(vel) >= max({}, 0.0) && length(vel) * deltaTime >= max({}, 0.001)) {{ spawnCount += 1u; }}\n",
                               minSpeed, distance);
            break;
        }
        case VfxNodeType::InitPositionCone:
        {
            const std::string origin = UniformExpr(compiled.Uniforms, nodeId, "origin", "xyz", "vec3<f32>(0.0)");
            const std::string radius = UniformExpr(compiled.Uniforms, nodeId, "radius", "x", "0.5");
            const std::string height = UniformExpr(compiled.Uniforms, nodeId, "height", "x", "1.0");
            out += std::format("    if (wasBorn) {{ let h_{} = fract(randDir.y * 0.5 + 0.5); let a_{} = (randDir.x * 0.5 + 0.5) * 6.2831853; let r_{} = max({}, 0.0) * h_{}; pos = {} + vec3<f32>(cos(a_{}) * r_{}, h_{} * max({}, 0.0), sin(a_{}) * r_{}); }}\n",
                               nodeId, nodeId, nodeId, radius, nodeId, origin, nodeId, nodeId, nodeId, height, nodeId, nodeId);
            break;
        }
        case VfxNodeType::InitPositionRing:
        {
            const std::string center = UniformExpr(compiled.Uniforms, nodeId, "center", "xyz", "vec3<f32>(0.0)");
            const std::string radius = UniformExpr(compiled.Uniforms, nodeId, "radius", "x", "1.0");
            const std::string thickness = UniformExpr(compiled.Uniforms, nodeId, "thickness", "x", "0.1");
            out += std::format("    if (wasBorn) {{ let a_{} = (randDir.x * 0.5 + 0.5) * 6.2831853; let r_{} = max({}, 0.0) + randDir.z * max({}, 0.0); pos = {} + vec3<f32>(cos(a_{}) * r_{}, 0.0, sin(a_{}) * r_{}); }}\n",
                               nodeId, nodeId, radius, thickness, center, nodeId, nodeId, nodeId, nodeId);
            break;
        }
        case VfxNodeType::InitVelocityCone:
        {
            const std::string axis = UniformExpr(compiled.Uniforms, nodeId, "axis", "xyz", "vec3<f32>(0.0, 1.0, 0.0)");
            const std::string angle = UniformExpr(compiled.Uniforms, nodeId, "angle", "x", "0.45");
            const std::string speed = UniformExpr(compiled.Uniforms, nodeId, "speed", "x", "4.0");
            out += std::format("    if (wasBorn) {{ let rawAxis_{} = {}; let coneAxis_{} = normalize(select(vec3<f32>(0.0, 1.0, 0.0), rawAxis_{}, dot(rawAxis_{}, rawAxis_{}) > 1.0e-8)); let coneRef_{} = select(vec3<f32>(0.0, 1.0, 0.0), vec3<f32>(1.0, 0.0, 0.0), abs(coneAxis_{}.y) > 0.9); let coneT_{} = normalize(cross(coneAxis_{}, coneRef_{})); let coneB_{} = cross(coneAxis_{}, coneT_{}); let coneAz_{} = (randDir.x * 0.5 + 0.5) * 6.2831853; let coneSp_{} = tan(clamp({}, 0.0, 1.4)) * fract(abs(randDir.z) * 1.37); vel = normalize(coneAxis_{} + (coneT_{} * cos(coneAz_{}) + coneB_{} * sin(coneAz_{})) * coneSp_{}) * {}; }}\n",
                               nodeId, axis, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, angle, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, speed);
            break;
        }
        case VfxNodeType::InitSize:
        {
            const std::string minSize = UniformExpr(compiled.Uniforms, nodeId, "minSize", "x", "0.15");
            const std::string maxSize = UniformExpr(compiled.Uniforms, nodeId, "maxSize", "x", "0.35");
            out += std::format("    if (wasBorn) {{ particle.sizeRotSeedRibbon.x = max(mix({}, {}, fract(randDir.y * 0.5 + 0.5)), 0.001); }}\n",
                               minSize, maxSize);
            break;
        }
        case VfxNodeType::InitColor:
        {
            const std::string color = UniformExpr(compiled.Uniforms, nodeId, "color", "xyzw", "vec4<f32>(1.0)");
            out += std::format("    if (wasBorn) {{ particle.startColor = {}; particle.color = {}; }}\n",
                               color, color);
            break;
        }
        case VfxNodeType::InitRotation:
        {
            const std::string minAngle = UniformExpr(compiled.Uniforms, nodeId, "minAngle", "x", "0.0");
            const std::string maxAngle = UniformExpr(compiled.Uniforms, nodeId, "maxAngle", "x", "6.2831853");
            out += std::format("    if (wasBorn) {{ particle.sizeRotSeedRibbon.y = mix({}, {}, fract(randDir.z * 0.5 + 0.5)); }}\n",
                               minAngle, maxAngle);
            break;
        }
        case VfxNodeType::ForceVortex:
        {
            const std::string axis = UniformExpr(compiled.Uniforms, nodeId, "axis", "xyz", "vec3<f32>(0.0, 1.0, 0.0)");
            const std::string center = UniformExpr(compiled.Uniforms, nodeId, "center", "xyz", "vec3<f32>(0.0)");
            const std::string strength = UniformExpr(compiled.Uniforms, nodeId, "strength", "x", "3.0");
            out += std::format("    let rawVAxis_{} = {};\n", nodeId, axis);
            out += std::format("    let vAxis_{} = normalize(select(vec3<f32>(0.0, 1.0, 0.0), rawVAxis_{}, dot(rawVAxis_{}, rawVAxis_{}) > 1.0e-8));\n",
                               nodeId, nodeId, nodeId, nodeId);
            out += std::format("    let vDelta_{} = pos - {};\n", nodeId, center);
            out += std::format("    vel += normalize(cross(vAxis_{}, vDelta_{}) + vec3<f32>(1.0e-5, 0.0, 0.0)) * ({} * deltaTime);\n",
                               nodeId, nodeId, strength);
            break;
        }
        case VfxNodeType::ForcePointAttractor:
        {
            const std::string target = UniformExpr(compiled.Uniforms, nodeId, "target", "xyz", "vec3<f32>(0.0, 1.0, 0.0)");
            const std::string strength = UniformExpr(compiled.Uniforms, nodeId, "strength", "x", "6.0");
            const std::string radius = UniformExpr(compiled.Uniforms, nodeId, "radius", "x", "4.0");
            out += std::format("    let attrTo_{} = {} - pos;\n", nodeId, target);
            out += std::format("    let attrDist_{} = length(attrTo_{});\n", nodeId, nodeId);
            out += std::format("    if (attrDist_{} > 0.0001 && attrDist_{} < max({}, 0.01)) {{ vel += (attrTo_{} / attrDist_{}) * ({} * (1.0 - attrDist_{} / max({}, 0.01)) * deltaTime); }}\n",
                               nodeId, nodeId, radius, nodeId, nodeId, strength, nodeId, radius);
            break;
        }
        case VfxNodeType::ForceWind:
        {
            const std::string direction = UniformExpr(compiled.Uniforms, nodeId, "direction", "xyz", "vec3<f32>(1.0, 0.0, 0.0)");
            const std::string strength = UniformExpr(compiled.Uniforms, nodeId, "strength", "x", "2.0");
            const std::string gust = UniformExpr(compiled.Uniforms, nodeId, "gustFrequency", "x", "1.0");
            out += std::format("    let rawWDir_{} = {};\n", nodeId, direction);
            out += std::format("    let windDir_{} = normalize(select(vec3<f32>(1.0, 0.0, 0.0), rawWDir_{}, dot(rawWDir_{}, rawWDir_{}) > 1.0e-8));\n",
                               nodeId, nodeId, nodeId, nodeId);
            out += std::format("    vel += windDir_{} * ({} * (0.65 + 0.35 * sin(elapsedTime * max({}, 0.0) + pos.x * 0.5)) * deltaTime);\n",
                               nodeId, strength, gust);
            break;
        }
        case VfxNodeType::ForceTurbulence:
        {
            const std::string strength = UniformExpr(compiled.Uniforms, nodeId, "strength", "x", "1.5");
            const std::string freq = UniformExpr(compiled.Uniforms, nodeId, "frequency", "x", "1.25");
            const std::string octaves = UniformExpr(compiled.Uniforms, nodeId, "octaves", "x", "2.0");
            out += std::format("    var turb_{} = vec3<f32>(0.0);\n", nodeId);
            out += std::format("    var turbFreq_{}: f32 = max({}, 0.01);\n", nodeId, freq);
            out += std::format("    var turbAmp_{}: f32 = 1.0;\n", nodeId);
            out += std::format("    let turbOct_{}: i32 = clamp(i32({}), 1, 4);\n", nodeId, octaves);
            out += std::format("    for (var oct_{}: i32 = 0; oct_{} < turbOct_{}; oct_{} = oct_{} + 1) {{ let tp_{} = pos * turbFreq_{} + vec3<f32>(elapsedTime * 0.4); turb_{} += vec3<f32>(sin(tp_{}.y + tp_{}.z), cos(tp_{}.z - tp_{}.x), sin(tp_{}.x + tp_{}.y)) * turbAmp_{}; turbFreq_{} *= 2.0; turbAmp_{} *= 0.5; }}\n",
                               nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId);
            out += std::format("    vel += turb_{} * ({} * deltaTime);\n", nodeId, strength);
            break;
        }
        case VfxNodeType::AlphaOverLife:
        {
            const std::string startAlpha = UniformExpr(compiled.Uniforms, nodeId, "startAlpha", "x", "1.0");
            const std::string endAlpha = UniformExpr(compiled.Uniforms, nodeId, "endAlpha", "x", "0.0");
            out += std::format("    particle.color.a = clamp(mix({}, {}, clamp(age / lifetime, 0.0, 1.0)), 0.0, 1.0);\n",
                               startAlpha, endAlpha);
            break;
        }
        case VfxNodeType::VelocityOverLife:
        {
            const std::string startScale = UniformExpr(compiled.Uniforms, nodeId, "startScale", "x", "1.0");
            const std::string endScale = UniformExpr(compiled.Uniforms, nodeId, "endScale", "x", "0.25");
            out += std::format("    vel *= mix({}, {}, clamp(age / lifetime, 0.0, 1.0));\n",
                               startScale, endScale);
            break;
        }
        case VfxNodeType::RotationOverLife:
        {
            const std::string angularSpeed = UniformExpr(compiled.Uniforms, nodeId, "angularSpeed", "x", "1.5");
            out += std::format("    particle.sizeRotSeedRibbon.y += {} * deltaTime;\n", angularSpeed);
            break;
        }
        case VfxNodeType::SubUvAnimation:
        {
            const std::string columns = UniformExpr(compiled.Uniforms, nodeId, "columns", "x", "4.0");
            const std::string rows = UniformExpr(compiled.Uniforms, nodeId, "rows", "x", "4.0");
            const std::string speed = UniformExpr(compiled.Uniforms, nodeId, "speed", "x", "1.0");
            out += std::format("    let subCount_{} = max({}, 1.0) * max({}, 1.0);\n", nodeId, columns, rows);
            out += std::format("    particle.sizeRotSeedRibbon.w = floor(fract(clamp(age / lifetime, 0.0, 0.9999) * max({}, 0.0)) * subCount_{});\n",
                               speed, nodeId);
            break;
        }
        case VfxNodeType::CollisionPlane:
        {
            const std::string point = UniformExpr(compiled.Uniforms, nodeId, "point", "xyz", "vec3<f32>(0.0)");
            const std::string normal = UniformExpr(compiled.Uniforms, nodeId, "normal", "xyz", "vec3<f32>(0.0, 1.0, 0.0)");
            const std::string bounce = UniformExpr(compiled.Uniforms, nodeId, "bounce", "x", "0.4");
            const std::string friction = UniformExpr(compiled.Uniforms, nodeId, "friction", "x", "0.2");
            out += std::format("    let rawCpN_{} = {};\n", nodeId, normal);
            out += std::format("    let cpN_{} = normalize(select(vec3<f32>(0.0, 1.0, 0.0), rawCpN_{}, dot(rawCpN_{}, rawCpN_{}) > 1.0e-8));\n",
                               nodeId, nodeId, nodeId, nodeId);
            out += std::format("    let cpDist_{} = dot(pos - {}, cpN_{});\n", nodeId, point, nodeId);
            out += std::format("    if (cpDist_{} < 0.0) {{ pos -= cpN_{} * cpDist_{}; let cpVn_{} = dot(vel, cpN_{}); if (cpVn_{} < 0.0) {{ let cpVt_{} = vel - cpN_{} * cpVn_{}; vel = cpVt_{} * (1.0 - clamp({}, 0.0, 1.0)) - cpN_{} * (cpVn_{} * clamp({}, 0.0, 1.0)); }} }}\n",
                               nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, nodeId, friction, nodeId, nodeId, bounce);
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
    FlatSet<uint32_t> reachable;
    std::priority_queue<uint32_t, std::vector<uint32_t>, std::greater<uint32_t>> frontier;
    for (const uint32_t outputId : outputNodeIds)
    {
        if (reachable.Insert(outputId))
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
            if (reachable.Insert(link.SourceNodeId))
                frontier.push(link.SourceNodeId);
        }
    }

    for (const VfxNode& node : graph.Nodes())
    {
        if (!reachable.Contains(node.Id))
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
        if (!reachable.Contains(link.SourceNodeId) || !reachable.Contains(link.TargetNodeId))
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

    result.ExecutionOrder.reserve(reachable.Size());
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

    if (result.ExecutionOrder.size() != reachable.Size())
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
