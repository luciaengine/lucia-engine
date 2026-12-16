#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace GameEngine::ThreeJsRuntime
{

struct GlslAttributeDesc
{
    std::string Name;
    std::string GlslType;
    uint32_t Location = 0;
};

struct GlslVaryingDesc
{
    std::string Name;
    std::string GlslType;
    uint32_t Location = 0;
    std::string Interpolation; // "", "flat", "smooth", "noperspective"
};

struct GlslUniformDesc
{
    std::string Name;
    std::string GlslType;
    uint32_t ArrayCount = 1; // 1 for non-array, >1 for fixed array
};

struct GlslSamplerDesc
{
    std::string Name;
    std::string GlslType; // "sampler2D" | "samplerCube" | ...
    uint32_t Binding = 0;
};

struct GlslTranspileOptions
{
    std::vector<std::pair<std::string, std::string>> Defines;
    bool FlipY = false;
    bool IsPoints = false;
};

struct TranspiledProgram
{
    bool Success = false;
    std::string VertexGlsl450;
    std::string FragmentGlsl450;
    std::vector<GlslAttributeDesc> Attributes;
    std::vector<GlslVaryingDesc> Varyings;
    std::vector<GlslUniformDesc> Uniforms;
    std::vector<GlslSamplerDesc> Samplers;
    bool UsesInstanceMatrix = false;
    bool UsesProjectionMatrix = false;
    bool ReadsFragCoordZ = false;
    uint32_t ColorOutputCount = 1;
    std::string Error;
};

/// Transpiles Three.js ShaderMaterial GLSL (WebGL1 / GLSL ES 1.00 / ES 3.00 style) into
/// Vulkan-compatible `#version 450` vertex and fragment shaders with explicit descriptor bindings.
class GlslTranspiler
{
public:
    static TranspiledProgram Transpile(const std::string& vertexSource, const std::string& fragmentSource,
                                       const GlslTranspileOptions& options = {});

    /// Returns a built-in GLSL pair implementing THREE.MeshDepthMaterial (packed RGBA or depth-only).
    static TranspiledProgram BuildMeshDepthProgram();
};

} // namespace GameEngine::ThreeJsRuntime
