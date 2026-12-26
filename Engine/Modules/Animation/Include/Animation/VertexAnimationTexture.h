#pragma once

// Clean-room Vertex Animation Texture (VAT) baker and CPU reference sampler for
// instanced crowd animation.
//
// Design reference:
//   https://blueprintbin.com/vertex-animation-textures (MIT, clean-room)
//
// Mirrors the GLSL 450 vertex modifier contract in:
//   Engine/Modules/Rendering/Shaders/VertexModifiers/vat_crowd.glsl

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"

#include <cstdint>
#include <string>
#include <type_traits>
#include <vector>

namespace GameEngine::Animation
{

/// Storage precision for baked VAT texels.
/// Every format stores 4 channels (RGBA) per texel for GPU upload alignment.
enum class VatTextureFormat : uint8_t
{
    RGBA32F = 0,     // 4 x float32 (16 bytes/texel), lossless positions & normals
    RGBA16F = 1,     // 4 x binary16 (8 bytes/texel), compact IEEE-754 half-float
    RGBA8UNorm = 2,  // 4 x uint8 [0, 255] (4 bytes/texel), bounds-quantized positions & normals
};

/// Whether baked positions represent absolute object-space coordinates or
/// displacements relative to the mesh bind pose.
enum class VatPositionMode : uint8_t
{
    Absolute = 0,
    Delta = 1,
};

/// Memory layout of baked position and normal textures.
enum class VatPackingMode : uint8_t
{
    /// Separate position and normal RGBA textures of size (TextureWidth x TextureHeight).
    PairedTextures = 0,
    /// Single RGBA atlas texture with position rows in [0, TotalFrameCount) and
    /// normal rows in [NormalRowOffset, NormalRowOffset + TotalFrameCount).
    PackedSingleAtlas = 1,
};

/// Atlas layout descriptor for one baked animation clip.
struct VatClipDescriptor
{
    std::string Name;
    uint32_t StartFrame = 0;
    uint32_t FrameCount = 0;
    float DurationSec = 0.0f;
    bool Loop = true;
    Mathematics::Vector3 BoundsMin{};
    Mathematics::Vector3 BoundsMax{};
};

/// Per-instance GPU playback parameters matching std140/std430 layout in
/// `vat_crowd.glsl` (struct GE_VatInstanceParams).
struct alignas(16) VatInstanceParams
{
    uint32_t ClipIndex = 0;
    float PhaseOffset = 0.0f;
    float PlaybackSpeed = 1.0f;
    float BlendWeight = 1.0f;
};

static_assert(std::is_standard_layout_v<VatInstanceParams>);
static_assert(sizeof(VatInstanceParams) == 16);

/// Input animation clip frames for baking into a VAT atlas.
struct VatClipInput
{
    std::string Name;
    float DurationSec = 0.0f;
    bool Loop = true;
    uint32_t VertexCount = 0;
    uint32_t FrameCount = 0;
    /// Frame-major layout: index = frame * VertexCount + vertex.
    std::vector<Mathematics::Vector3> Positions;
    /// Optional frame-major normals; if empty, defaults to (0, 1, 0).
    std::vector<Mathematics::Vector3> Normals;
};

/// Options controlling VAT baking, quantization, and packing.
struct VatBakeOptions
{
    VatTextureFormat Format = VatTextureFormat::RGBA16F;
    VatPositionMode PositionMode = VatPositionMode::Absolute;
    VatPackingMode PackingMode = VatPackingMode::PairedTextures;
    /// Encodes normals using 2-channel octahedral mapping in RG (reusing
    /// Mathematics::OctahedralEncode / GE_OctEncode) for higher precision.
    bool UseOctahedralNormals = true;
    /// Pads TextureWidth and TextureHeight up to the next power of two.
    bool PowerOfTwoPadding = false;
    /// Bind-pose object-space positions (size = VertexCount) used when
    /// PositionMode == Delta. If empty in Delta mode, clip 0 frame 0 is used.
    std::vector<Mathematics::Vector3> BindPosePositions;
};

/// Result of baking one or more animation clips into GPU-ready VAT buffers.
struct VatTextureAtlas
{
    uint32_t VertexCount = 0;
    uint32_t TotalFrameCount = 0;
    uint32_t TextureWidth = 0;
    uint32_t TextureHeight = 0;
    /// Row offset where normal rows begin in PackedSingleAtlas mode (0 in PairedTextures).
    uint32_t NormalRowOffset = 0;
    VatTextureFormat Format = VatTextureFormat::RGBA16F;
    VatPositionMode PositionMode = VatPositionMode::Absolute;
    VatPackingMode PackingMode = VatPackingMode::PairedTextures;
    bool UseOctahedralNormals = true;
    /// Exact global bounds across all sanitized baked positions (or deltas).
    Mathematics::Vector3 BoundsMin{};
    Mathematics::Vector3 BoundsMax{};
    /// Stored bind pose when PositionMode == Delta for CPU reference reconstruction.
    std::vector<Mathematics::Vector3> BindPosePositions;
    std::vector<VatClipDescriptor> Clips;
    /// Populated when PackingMode == PairedTextures.
    std::vector<uint8_t> PositionBytes;
    /// Populated when PackingMode == PairedTextures.
    std::vector<uint8_t> NormalBytes;
    /// Populated when PackingMode == PackedSingleAtlas.
    std::vector<uint8_t> PackedAtlasBytes;

    [[nodiscard]] bool IsValid() const;
    [[nodiscard]] uint32_t BytesPerTexel() const;
    [[nodiscard]] const std::vector<uint8_t>& PositionBuffer() const;
    [[nodiscard]] const std::vector<uint8_t>& NormalBuffer() const;
};

/// Resolved frame pair and linear interpolation factor for one sample.
struct VatFrameCursor
{
    uint32_t FrameA = 0;
    uint32_t FrameB = 0;
    float Blend = 0.0f;
};

/// Sampled vertex pose returned by the CPU reference sampler.
struct VatSampleResult
{
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 Normal{0.0f, 1.0f, 0.0f};
};

/// Replaces non-finite components with the corresponding component of @p fallback.
[[nodiscard]] Mathematics::Vector3 SanitizeVatVector(
    const Mathematics::Vector3& value,
    const Mathematics::Vector3& fallback = Mathematics::Vector3(0.0f, 0.0f, 0.0f));

/// Encodes a normal into octahedral [0, 1]^2 coordinates after sanitizing
/// non-finite and degenerate inputs. Mirrors GE_OctEncode in vat_crowd.glsl.
[[nodiscard]] Mathematics::Vector2 EncodeVatOctahedralNormal(const Mathematics::Vector3& normal);

/// Decodes octahedral [0, 1]^2 coordinates back to a unit normal.
/// Mirrors GE_OctDecode in vat_crowd.glsl.
[[nodiscard]] Mathematics::Vector3 DecodeVatOctahedralNormal(const Mathematics::Vector2& encoded);

/// Bakes one or more clips sharing the same vertex count into a VAT atlas.
/// Returns false with a human-readable error message on invalid inputs.
[[nodiscard]] bool BakeVertexAnimationTexture(
    const std::vector<VatClipInput>& clips,
    const VatBakeOptions& options,
    VatTextureAtlas& outAtlas,
    std::string* outError = nullptr);

/// Computes the global atlas frame pair and linear blend factor for a clip and
/// instance playback parameters. Matches GE_VatComputeFrameCursor in vat_crowd.glsl.
[[nodiscard]] VatFrameCursor ComputeVatFrameCursor(
    const VatClipDescriptor& clip,
    float timeSeconds,
    const VatInstanceParams& instance);

/// Pure CPU reference sampler matching `vat_crowd.glsl` within floating-point tolerance.
/// When PositionMode == Delta, @p bindPosePosition is added to the sampled delta.
[[nodiscard]] VatSampleResult SampleVatVertex(
    const VatTextureAtlas& atlas,
    uint32_t vertexIndex,
    float timeSeconds,
    const VatInstanceParams& instance,
    const Mathematics::Vector3& bindPosePosition = Mathematics::Vector3(0.0f, 0.0f, 0.0f));

/// Evaluates a single vertex across a batch of instances into @p outResults.
/// Deterministic and allocation-free when @p outResults already has capacity.
void SampleVatBatch(
    const VatTextureAtlas& atlas,
    const std::vector<VatInstanceParams>& instances,
    float timeSeconds,
    uint32_t vertexIndex,
    std::vector<VatSampleResult>& outResults);

} // namespace GameEngine::Animation
