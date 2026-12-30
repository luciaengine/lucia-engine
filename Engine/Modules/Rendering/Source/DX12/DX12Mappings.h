#pragma once

// Portable DirectX 12 enum, format, barrier, and root-signature layout mappings.
// Zero Win32/D3D12 header dependencies so layout planning and state translation
// compile and pass unit tests on every platform. On Windows builds, DX12Pipeline
// and DX12CommandList static_assert these values against the native SDK headers.

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::Rendering::DX12
{

// Permanent ABI constants matching DXGI_FORMAT from dxgiformat.h.
enum class DxgiFormatId : uint32_t
{
    Unknown = 0,
    R32G32B32A32Typeless = 1,
    R32G32B32A32Float = 2,
    R32G32B32A32Uint = 3,
    R32G32B32A32Sint = 4,
    R32G32B32Float = 6,
    R32G32B32Uint = 7,
    R32G32B32Sint = 8,
    R16G16B16A16Float = 10,
    R16G16B16A16Unorm = 11,
    R16G16B16A16Uint = 12,
    R16G16B16A16Sint = 14,
    R32G32Float = 16,
    R32G32Uint = 17,
    R32G32Sint = 18,
    R32G8X24Typeless = 19,
    D32FloatS8X24Uint = 20,
    R32FloatX8X24Typeless = 21,
    R10G10B10A2Unorm = 24,
    R11G11B10Float = 26,
    R8G8B8A8Unorm = 28,
    R8G8B8A8UnormSrgb = 29,
    R8G8B8A8Uint = 30,
    R8G8B8A8Sint = 32,
    R16G16Float = 34,
    R16G16Uint = 36,
    R16G16Sint = 38,
    R32Typeless = 39,
    D32Float = 40,
    R32Float = 41,
    R32Uint = 42,
    R32Sint = 43,
    R24G8Typeless = 44,
    D24UnormS8Uint = 45,
    R24UnormX8Typeless = 46,
    R8G8Unorm = 49,
    R8G8Uint = 50,
    R8G8Sint = 52,
    R16Typeless = 53,
    R16Float = 54,
    D16Unorm = 55,
    R16Unorm = 56,
    R16Uint = 57,
    R16Sint = 59,
    R8Unorm = 61,
    R8Uint = 62,
    R8Sint = 64,
    BC1Unorm = 71,
    BC1UnormSrgb = 72,
    BC3Unorm = 77,
    BC3UnormSrgb = 78,
    BC4Unorm = 80,
    BC5Unorm = 83,
    B8G8R8A8Unorm = 87,
    B8G8R8A8UnormSrgb = 91,
    BC6HUF16 = 95,
    BC7Unorm = 98,
    BC7UnormSrgb = 99,
};

// Matches D3D12_RESOURCE_STATES bitmasks from d3d12.h.
namespace ResourceStateBits
{
inline constexpr uint32_t kCommon = 0u;
inline constexpr uint32_t kVertexAndConstantBuffer = 0x1u;
inline constexpr uint32_t kIndexBuffer = 0x2u;
inline constexpr uint32_t kRenderTarget = 0x4u;
inline constexpr uint32_t kUnorderedAccess = 0x8u;
inline constexpr uint32_t kDepthWrite = 0x10u;
inline constexpr uint32_t kDepthRead = 0x20u;
inline constexpr uint32_t kNonPixelShaderResource = 0x40u;
inline constexpr uint32_t kPixelShaderResource = 0x80u;
inline constexpr uint32_t kStreamOut = 0x100u;
inline constexpr uint32_t kIndirectArgument = 0x200u;
inline constexpr uint32_t kCopyDest = 0x400u;
inline constexpr uint32_t kCopySource = 0x800u;
inline constexpr uint32_t kResolveDest = 0x1000u;
inline constexpr uint32_t kResolveSource = 0x2000u;
inline constexpr uint32_t kShadingRateSource = 0x1000000u;
inline constexpr uint32_t kAllShaderResource = kNonPixelShaderResource | kPixelShaderResource;
inline constexpr uint32_t kGenericRead = kVertexAndConstantBuffer | kIndexBuffer | kAllShaderResource |
                                         kIndirectArgument | kCopySource;
} // namespace ResourceStateBits

// Matches D3D12_BARRIER_SYNC bitmasks from d3d12.h.
namespace BarrierSyncBits
{
inline constexpr uint32_t kNone = 0x0u;
inline constexpr uint32_t kAll = 0x1u;
inline constexpr uint32_t kDraw = 0x2u;
inline constexpr uint32_t kIndexInput = 0x4u;
inline constexpr uint32_t kVertexShading = 0x8u;
inline constexpr uint32_t kPixelShading = 0x10u;
inline constexpr uint32_t kDepthStencil = 0x20u;
inline constexpr uint32_t kRenderTarget = 0x40u;
inline constexpr uint32_t kComputeShading = 0x80u;
inline constexpr uint32_t kCopy = 0x100u;
inline constexpr uint32_t kResolve = 0x200u;
inline constexpr uint32_t kExecuteIndirect = 0x400u;
inline constexpr uint32_t kAllShading = 0x1000u;
inline constexpr uint32_t kNonPixelShading = 0x2000u;
} // namespace BarrierSyncBits

// Matches D3D12_BARRIER_ACCESS bitmasks from d3d12.h.
namespace BarrierAccessBits
{
inline constexpr uint32_t kCommon = 0x0u;
inline constexpr uint32_t kVertexBuffer = 0x1u;
inline constexpr uint32_t kConstantBuffer = 0x2u;
inline constexpr uint32_t kIndexBuffer = 0x4u;
inline constexpr uint32_t kRenderTarget = 0x8u;
inline constexpr uint32_t kUnorderedAccess = 0x10u;
inline constexpr uint32_t kDepthStencilWrite = 0x20u;
inline constexpr uint32_t kDepthStencilRead = 0x40u;
inline constexpr uint32_t kShaderResource = 0x80u;
inline constexpr uint32_t kIndirectArgument = 0x200u;
inline constexpr uint32_t kCopyDest = 0x400u;
inline constexpr uint32_t kCopySource = 0x800u;
inline constexpr uint32_t kShadingRateSource = 0x20000u;
inline constexpr uint32_t kNoAccess = 0x80000000u;
} // namespace BarrierAccessBits

// Matches D3D12_BARRIER_LAYOUT from d3d12.h.
enum class BarrierLayoutId : uint32_t
{
    Undefined = 0xFFFFFFFFu,
    Common = 0u,
    GenericRead = 1u,
    RenderTarget = 2u,
    UnorderedAccess = 3u,
    DepthStencilWrite = 4u,
    DepthStencilRead = 5u,
    ShaderResource = 6u,
    CopySource = 7u,
    CopyDest = 8u,
    ResolveSource = 9u,
    ResolveDest = 10u,
    ShadingRateSource = 11u,
};

struct EnhancedBarrierState
{
    uint32_t Sync = BarrierSyncBits::kNone;
    uint32_t Access = BarrierAccessBits::kCommon;
    BarrierLayoutId Layout = BarrierLayoutId::Common;
};

struct FormatInfo
{
    DxgiFormatId Format = DxgiFormatId::Unknown;
    DxgiFormatId TypelessFormat = DxgiFormatId::Unknown;
    DxgiFormatId SrvFormat = DxgiFormatId::Unknown;
    uint32_t BytesPerTexelOrBlock = 0;
    uint32_t BlockWidth = 1;
    uint32_t BlockHeight = 1;
    bool IsCompressed = false;
    bool IsDepthStencil = false;
    bool HasStencil = false;
};

// Matches D3D12_BLEND enum values.
enum class BlendId : uint32_t
{
    Zero = 1,
    One = 2,
    SrcColor = 3,
    InvSrcColor = 4,
    SrcAlpha = 5,
    InvSrcAlpha = 6,
    DestAlpha = 7,
    InvDestAlpha = 8,
    DestColor = 9,
    InvDestColor = 10,
    SrcAlphaSat = 11,
    BlendFactor = 14,
    InvBlendFactor = 15,
    Src1Color = 16,
    InvSrc1Color = 17,
    Src1Alpha = 18,
    InvSrc1Alpha = 19,
};

// Matches D3D12_BLEND_OP enum values.
enum class BlendOpId : uint32_t
{
    Add = 1,
    Subtract = 2,
    RevSubtract = 3,
    Min = 4,
    Max = 5,
};

// Matches D3D12_COMPARISON_FUNC enum values.
enum class ComparisonFuncId : uint32_t
{
    Never = 1,
    Less = 2,
    Equal = 3,
    LessEqual = 4,
    Greater = 5,
    NotEqual = 6,
    GreaterEqual = 7,
    Always = 8,
};

// Matches D3D12_CULL_MODE enum values.
enum class CullModeId : uint32_t
{
    None = 1,
    Front = 2,
    Back = 3,
};

// Matches D3D12_FILL_MODE enum values.
enum class FillModeId : uint32_t
{
    Wireframe = 2,
    Solid = 3,
};

// Matches D3D12_PRIMITIVE_TOPOLOGY_TYPE enum values.
enum class PrimitiveTopologyTypeId : uint32_t
{
    Undefined = 0,
    Point = 1,
    Line = 2,
    Triangle = 3,
    Patch = 4,
};

// Matches D3D_PRIMITIVE_TOPOLOGY enum values.
enum class PrimitiveTopologyId : uint32_t
{
    Undefined = 0,
    PointList = 1,
    LineList = 2,
    LineStrip = 3,
    TriangleList = 4,
    TriangleStrip = 5,
    LineListAdj = 10,
    LineStripAdj = 11,
    TriangleListAdj = 12,
    TriangleStripAdj = 13,
    PatchList1ControlPoint = 33,
};

// Matches D3D12_SHADER_VISIBILITY enum values.
enum class ShaderVisibilityId : uint32_t
{
    All = 0,
    Vertex = 1,
    Hull = 2,
    Domain = 3,
    Geometry = 4,
    Pixel = 5,
    Amplification = 6,
    Mesh = 7,
};

// Matches D3D12_TEXTURE_ADDRESS_MODE enum values.
enum class AddressModeId : uint32_t
{
    Wrap = 1,
    Mirror = 2,
    Clamp = 3,
    Border = 4,
    MirrorOnce = 5,
};

// Matches D3D12_FILTER enum values (selected standard combinations).
enum class FilterId : uint32_t
{
    MinMagMipPoint = 0x0,
    MinMagPointMipLinear = 0x1,
    MinMagLinearMipPoint = 0x14,
    MinMagMipLinear = 0x15,
    Anisotropic = 0x55,
    ComparisonMinMagMipPoint = 0x80,
    ComparisonMinMagMipLinear = 0x95,
    ComparisonAnisotropic = 0xD5,
};

// Matches D3D12_RESOURCE_FLAGS bitmasks.
namespace ResourceFlagBits
{
inline constexpr uint32_t kNone = 0x0u;
inline constexpr uint32_t kAllowRenderTarget = 0x1u;
inline constexpr uint32_t kAllowDepthStencil = 0x2u;
inline constexpr uint32_t kAllowUnorderedAccess = 0x4u;
inline constexpr uint32_t kDenyShaderResource = 0x8u;
} // namespace ResourceFlagBits

// Matches D3D12_DESCRIPTOR_RANGE_TYPE enum values.
enum class DescriptorRangeTypeId : uint32_t
{
    Srv = 0,
    Uav = 1,
    Cbv = 2,
    Sampler = 3,
};

enum class RootParameterKind : uint8_t
{
    RootConstants = 0,
    DescriptorTable = 1,
};

// Matches D3D12_ROOT_SIGNATURE_FLAGS bitmasks from d3d12.h.
namespace RootSignatureFlagBits
{
inline constexpr uint32_t kNone = 0x0u;
inline constexpr uint32_t kAllowInputAssemblerInputLayout = 0x1u;
inline constexpr uint32_t kCbvSrvUavHeapDirectlyIndexed = 0x400u;
inline constexpr uint32_t kSamplerHeapDirectlyIndexed = 0x800u;
} // namespace RootSignatureFlagBits

// Matches DXGI_COLOR_SPACE_TYPE values from dxgicommon.h.
enum class DxgiColorSpaceId : uint32_t
{
    RgbFullG22NoneP709 = 0u,
    RgbFullG10NoneP709 = 1u,
    RgbFullG2084NoneP2020 = 12u,
};

// Matches D3D12_SHADING_RATE values from d3d12.h.
enum class ShadingRateId : uint32_t
{
    Rate1x1 = 0x0u,
    Rate1x2 = 0x1u,
    Rate2x1 = 0x4u,
    Rate2x2 = 0x5u,
    Rate2x4 = 0x6u,
    Rate4x2 = 0x9u,
    Rate4x4 = 0xAu,
};

// Matches D3D12_SHADING_RATE_COMBINER values from d3d12.h.
enum class ShadingRateCombinerId : uint32_t
{
    Passthrough = 0u,
    Override = 1u,
    Min = 2u,
    Max = 3u,
    Sum = 4u,
};

struct TextureBarrierSubresourcePlan
{
    uint32_t IndexOrFirstMipLevel = 0xFFFFFFFFu;
    uint32_t NumMipLevels = 0u;
    uint32_t FirstArraySlice = 0u;
    uint32_t NumArraySlices = 0u;
    uint32_t FirstPlane = 0u;
    uint32_t NumPlanes = 0u;
    bool IsAllSubresources = true;
};

enum class IndirectSignatureKind : uint8_t
{
    Draw = 0,
    DrawIndexed = 1,
    Dispatch = 2,
    DispatchMesh = 3,
    DrawIndexedCount = 4,
};

struct IndirectSignatureSpec
{
    IndirectSignatureKind Kind = IndirectSignatureKind::Draw;
    uint32_t StrideBytes = 0u;
    uint32_t ArgumentCount = 1u;
};

struct MeshPipelineStreamPlan
{
    bool Valid = false;
    std::string ErrorMessage;
    bool HasAmplificationShader = false;
    bool HasMeshShader = false;
    bool HasPixelShader = false;
    uint32_t ColorTargetCount = 0u;
    bool HasDepthTarget = false;
    uint32_t SampleCount = 1u;
};

struct HdrNegotiationPlan
{
    bool Valid = false;
    DxgiFormatId Format = DxgiFormatId::R8G8B8A8Unorm;
    TextureFormat EngineFormat = TextureFormat::RGBA8_UNORM;
    DxgiColorSpaceId ColorSpace = DxgiColorSpaceId::RgbFullG22NoneP709;
    HdrOutputMode ResolvedMode = HdrOutputMode::Off;
};

inline constexpr uint32_t kUnboundedDescriptorCount = 0xFFFFFFFFu;
inline constexpr uint32_t kMaxRootSignatureDwords = 64u;
inline constexpr uint32_t kConstantBufferAlignmentBytes = 256u;
inline constexpr uint32_t kTextureCopyRowPitchAlignmentBytes = 256u;
inline constexpr uint32_t kTextureCopyPlacementAlignmentBytes = 512u;
inline constexpr uint32_t kMaxBindlessTier3Resources = 1000000u;
inline constexpr uint32_t kMaxBindlessTier3Samplers = 2048u;

struct RootDescriptorRangePlan
{
    DescriptorRangeTypeId RangeType = DescriptorRangeTypeId::Srv;
    uint32_t BaseRegister = 0;
    uint32_t RegisterSpace = 0;
    uint32_t DescriptorCount = 1;
    uint32_t OffsetInTable = 0;
    uint32_t EngineBinding = 0;
    bool IsUnbounded = false;
};

struct RootParameterPlan
{
    RootParameterKind Kind = RootParameterKind::DescriptorTable;
    ShaderVisibilityId Visibility = ShaderVisibilityId::All;
    // For RootConstants:
    uint32_t ConstantRegister = 0;
    uint32_t ConstantSpace = 0;
    uint32_t ConstantCount32Bit = 0;
    // For DescriptorTable:
    uint32_t DescriptorSetIndex = 0;
    bool IsSamplerTable = false;
    bool HasUnboundedRange = false;
    uint32_t TotalDescriptors = 0;
    std::vector<RootDescriptorRangePlan> Ranges;

    uint32_t DwordCost() const noexcept
    {
        return Kind == RootParameterKind::RootConstants ? ConstantCount32Bit : 1u;
    }
};

struct RootSignaturePlan
{
    bool Valid = false;
    std::string ErrorMessage;
    std::vector<RootParameterPlan> Parameters;
    uint32_t TotalDwords = 0;
    uint32_t RootConstantParamIndex = UINT32_MAX;
    uint32_t RootConstantCount32Bit = 0;
    uint32_t RootConstantSizeBytes = 0;
    bool AllowInputAssembler = true;
    bool EnableDirectHeapIndexing = false;
    uint32_t Flags = RootSignatureFlagBits::kNone;
};

// Format queries and round-trip mappings.
DxgiFormatId ToDxgiFormat(TextureFormat format) noexcept;
TextureFormat FromDxgiFormat(DxgiFormatId format) noexcept;
FormatInfo GetFormatInfo(TextureFormat format) noexcept;
DxgiFormatId ToDxgiVertexFormat(Format format) noexcept;
DxgiFormatId ToDxgiIndexFormat(IndexType indexType) noexcept;
DxgiFormatId ToDxgiDepthDsvFormat(TextureFormat format) noexcept;
DxgiFormatId ToDxgiDepthSrvFormat(TextureFormat format) noexcept;
DxgiFormatId ToDxgiTypelessFormat(TextureFormat format) noexcept;

// Resource state & enhanced-barrier translation.
uint32_t ToDx12ResourceState(ResourceState state) noexcept;
EnhancedBarrierState ToDx12EnhancedBarrierState(ResourceState state) noexcept;
uint32_t ToDx12BufferResourceFlags(uint32_t engineBufferUsage) noexcept;
uint32_t ToDx12TextureResourceFlags(uint32_t engineTextureUsage, TextureFormat format) noexcept;

// Pipeline and sampler state mappings.
BlendId ToDx12BlendFactor(BlendFactor factor) noexcept;
BlendOpId ToDx12BlendOp(BlendOp op) noexcept;
ComparisonFuncId ToDx12ComparisonFunc(CompareOp op) noexcept;
uint8_t ToDx12ColorWriteMask(uint32_t engineMask) noexcept;
CullModeId ToDx12CullMode(CullModeFlags cullMode) noexcept;
FillModeId ToDx12FillMode(PolygonMode polygonMode) noexcept;
bool ToDx12FrontCounterClockwise(FrontFace frontFace) noexcept;
PrimitiveTopologyId ToDx12PrimitiveTopology(PrimitiveTopology topology) noexcept;
PrimitiveTopologyTypeId ToDx12PrimitiveTopologyType(PrimitiveTopology topology) noexcept;
ShaderVisibilityId ToDx12ShaderVisibility(uint32_t engineStageMask) noexcept;
AddressModeId ToDx12AddressMode(uint32_t engineAddressMode) noexcept;
FilterId ToDx12Filter(uint32_t minFilter, uint32_t magFilter, uint32_t mipFilter,
                      bool compareEnable, float maxAnisotropy) noexcept;

// Plans a D3D12 root signature from engine descriptor-set layouts and push constants.
// Rejects layouts exceeding the 64-DWORD hardware root-signature limit or invalid counts.
// Supports SM 6.6 direct heap indexing and unbounded descriptor ranges (kUnboundedDescriptorCount).
RootSignaturePlan BuildRootSignaturePlan(std::span<const DescriptorSetLayoutDesc> setLayouts,
                                         uint32_t pushConstantSizeBytes,
                                         uint32_t pushConstantStagesMask,
                                         bool allowInputAssembler = true,
                                         uint32_t pushConstantRegisterSpace = 99u,
                                         bool enableDirectHeapIndexing = false);

// Returns ABI stride/argument metadata for ExecuteIndirect command signatures.
IndirectSignatureSpec GetIndirectSignatureSpec(IndirectSignatureKind kind) noexcept;

// Validates a D3D12 mesh-shader pipeline state stream configuration.
MeshPipelineStreamPlan ValidateMeshPipelineStream(bool hasAmplificationShader,
                                                  bool hasMeshShader,
                                                  bool hasPixelShader,
                                                  uint32_t colorTargetCount,
                                                  bool hasDepthTarget,
                                                  uint32_t sampleCount);

// Selects DXGI format + color space for HDR10 (PQ / Rec.2020), scRGB (linear FP16), or SDR fallback.
HdrNegotiationPlan PlanDx12HdrSwapchain(HdrOutputMode requestedMode,
                                        HdrSwapchainBitDepth bitDepth,
                                        bool supportsHdr10Pq,
                                        bool supportsScRgb) noexcept;

// Maps Variable Rate Shading enums to D3D12_SHADING_RATE and D3D12_SHADING_RATE_COMBINER.
ShadingRateId ToDx12ShadingRate(ShadingRate rate) noexcept;
ShadingRateCombinerId ToDx12ShadingRateCombiner(ShadingRateCombiner combiner) noexcept;

// Plans full, single, or partial mip/layer ranges for Enhanced Barrier texture transitions.
TextureBarrierSubresourcePlan PlanTextureBarrierSubresources(uint32_t baseMip,
                                                             uint32_t levelCount,
                                                             uint32_t baseLayer,
                                                             uint32_t layerCount,
                                                             uint32_t totalMips,
                                                             uint32_t totalLayers) noexcept;

// Resolves custom ExecuteIndirect command stride while enforcing the ABI minimum stride.
uint32_t ResolveIndirectCommandStride(IndirectSignatureKind kind,
                                      uint32_t requestedStrideBytes) noexcept;

// Rounds `value` up to a power-of-two `alignment` boundary.
constexpr uint64_t AlignUp64(uint64_t value, uint64_t alignment) noexcept
{
    return alignment <= 1ull ? value : (value + alignment - 1ull) & ~(alignment - 1ull);
}

} // namespace GameEngine::Rendering::DX12
