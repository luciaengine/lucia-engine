#pragma once

#include "Particles/VfxGraph/VfxGraph.h"

#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::Particles
{

/// Shader target(s) produced by VfxGraphCompiler.
enum class VfxShaderTarget : uint8_t
{
    GlslCompute,
    WgslCompute,
    Both
};

/// Extracted uniform parameter occupying a single 16-byte vec4 lane in the compiled uniform block.
struct VfxUniformParam
{
    std::string Name;
    uint32_t NodeId = 0u;
    std::string ParameterName;
    VfxSocketType Type = VfxSocketType::Float;
    VfxValue DefaultValue = 0.0f;
    /// Float index inside the uniform block (always aligned to 4 floats for std140/WGSL parity).
    uint32_t FloatOffset = 0u;
    /// Number of active scalar components used from the 4-float lane (1..4).
    uint32_t ComponentCount = 1u;
};

/// Options controlling VFX graph compilation.
struct VfxGraphCompileOptions
{
    VfxShaderTarget Target = VfxShaderTarget::Both;
    uint32_t WorkgroupSize = 64u;
};

/// Output of compiling a VfxGraph into deterministic compute shader source.
struct VfxGraphCompileResult
{
    bool Success = false;
    std::vector<uint32_t> ExecutionOrder;
    std::vector<uint32_t> PrunedNodeIds;
    std::vector<VfxUniformParam> Uniforms;
    uint32_t UniformBufferFloatCount = 0u;
    std::string GlslSource;
    std::string WgslSource;
    uint64_t ContentHash = 0u;
    std::vector<VfxDiagnostic> Diagnostics;
};

/// Compiles a VfxGraph into deterministic GLSL 450 and/or WGSL compute-stage snippets targeting
/// the GpuParticle ABI defined in particle_gpu_common.glsl.
class VfxGraphCompiler
{
  public:
    static VfxGraphCompileResult Compile(const VfxGraph& graph,
                                         const VfxGraphCompileOptions& options = {});
};

} // namespace GameEngine::Particles
