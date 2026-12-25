#pragma once

#include "Engine/Rendering/Material.h"
#include "Rendering/Materials/MaterialParamsLayout.h"

#include <cstdint>

namespace GameEngine::Engine::Renderer
{

// One MaterialParams SSBO row (set 0, binding 13), the GLSL `MaterialData`: the param block,
// kTextureSlotArraySize texture indices, their two UV rows, the two packed sampler words, the
// normal-variance index and the albedo coverage word. The param size comes from the shared field
// list (material_params.glsl): a hardcoded size misaligns every texture index.
inline constexpr uint32_t kMaterialParamBytes = GameEngine::kMaterialParamBlockBytes;
inline constexpr uint32_t kTextureIndexBytes = kTextureSlotArraySize * sizeof(uint32_t);
inline constexpr uint32_t kTextureSTBytes = kTextureSlotArraySize * 8 * sizeof(float); // two affine rows per slot
inline constexpr uint32_t kSamplerIndicesOffset = kMaterialParamBytes + kTextureIndexBytes + kTextureSTBytes;
inline constexpr uint32_t kSamplerIndicesBytes = 2u * sizeof(uint32_t); // two words carry 12 nibbles
static_assert(kTextureSlotArraySize <= 16u, "two sampler words carry at most 16 four-bit presets");
// Not a material slot: the texture service writes it when the normal slot binds, black otherwise.
inline constexpr uint32_t kNormalVarianceIndexOffset = kSamplerIndicesOffset + kSamplerIndicesBytes;
// 1 when the albedo slot's texture keeps its alpha coverage in each mip (Material::IsAlbedoCoverageKept).
inline constexpr uint32_t kAlbedoCoverageKeptOffset = kNormalVarianceIndexOffset + sizeof(uint32_t);
// Virtual material bundle id (0 = conventional textures; >= 1 resolves through VirtualMaterialPageTableBuffer).
inline constexpr uint32_t kVirtualMaterialBundleIdOffset = kAlbedoCoverageKeptOffset + sizeof(uint32_t);
// Bindless index of the height map's 64x64 3x3-dilated R8 max-height slab (white when none).
inline constexpr uint32_t kHeightMaxSlabIndexOffset = kVirtualMaterialBundleIdOffset + sizeof(uint32_t);
// std430 rounds the MaterialData array stride up to vec4 alignment after the tail fields.
inline constexpr uint32_t kMaterialEntryStride = ((kHeightMaxSlabIndexOffset + sizeof(uint32_t) + 15u) & ~15u);
static_assert(kMaterialEntryStride % 16 == 0, "MaterialData std430 array stride must be 16-byte aligned");
static_assert(kHeightMaxSlabIndexOffset + sizeof(uint32_t) <= kMaterialEntryStride,
              "the tail fields must fit inside the std430 stride");
static_assert(kMaterialEntryStride == ((kVirtualMaterialBundleIdOffset + sizeof(uint32_t) + 15u) & ~15u),
              "HeightMaxSlabIndex must fit inside the existing std430 tail padding");

} // namespace GameEngine::Engine::Renderer
