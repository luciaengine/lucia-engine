#pragma once

#include "Engine/Rendering/Pipeline/Nodes/LightUploadNode.h"

#include <cstdint>
#include <glm/glm.hpp>
#include <span>
#include <vector>

namespace GameEngine::Engine::Renderer
{

/// 64-byte GPU Light-BVH node for ReSTIR DI many-light importance sampling (Conty & Kulla 2018).
/// Internal node: left child is `nodeIdx + 1`, right child is `bit_cast<uint32_t>(BoundsMaxAndChild.w)`.
/// Leaf node: `(bit_cast<uint32_t>(BoundsMaxAndChild.w) & 0x80000000u) != 0u`,
/// with light buffer index in bits `[30:0]`.
struct alignas(16) RestirLightBvhNodeGPU
{
    glm::vec4 BoundsMinAndFlux{0.0f};
    glm::vec4 BoundsMaxAndChild{0.0f};
    glm::vec4 ConeAxisAndCosHalf{0.0f, -1.0f, 0.0f, -1.0f};
    glm::vec4 ConeParams{-1.0f, 0.0f, 0.0f, 0.0f};
};
static_assert(sizeof(RestirLightBvhNodeGPU) == 64u, "RestirLightBvhNodeGPU must be 64 bytes for std430 parity");

/// Packed header preceding `RestirLightBvhNodeGPU nodes[]` in the GPU SSBO.
struct alignas(16) RestirLightBvhHeaderGPU
{
    uint32_t NodeCount = 0u;
    uint32_t ActiveLightCount = 0u;
    uint32_t RootIndex = 0u;
    uint32_t Reserved = 0u;
};
static_assert(sizeof(RestirLightBvhHeaderGPU) == 16u, "RestirLightBvhHeaderGPU must be 16 bytes for std430 parity");

/// Builds a pre-order binned SAOH Light-BVH over all active local lights (`type` 1/2/4)
/// in `lights`. Leaf indices match indices inside `lights` 1:1.
void BuildRestirLightBvh(
    std::span<const Pipeline::Nodes::LightUploadNode::GPULightPacked> lights,
    std::vector<RestirLightBvhNodeGPU>& outNodes,
    uint32_t* outActiveLightCount = nullptr);

/// Evaluates conservative node importance at shading point (`pos`, `normal`), matching
/// `GE_LightBvhNodeImportance` in `restir_light_bvh.glsl`.
float EvaluateRestirLightBvhNodeImportanceCpu(
    const RestirLightBvhNodeGPU& node,
    const glm::vec3& pos,
    const glm::vec3& normal);

/// Stochastic binary-descent sampler matching `GE_LightBvhSampleLight` in `restir_light_bvh.glsl`.
uint32_t SampleRestirLightBvhCpu(
    std::span<const RestirLightBvhNodeGPU> nodes,
    const glm::vec3& pos,
    const glm::vec3& normal,
    uint32_t& rngState,
    float& outPdf);

} // namespace GameEngine::Engine::Renderer
