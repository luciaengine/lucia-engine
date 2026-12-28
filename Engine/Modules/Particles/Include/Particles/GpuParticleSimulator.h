#pragma once

#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/Device.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

namespace GameEngine::Rendering
{
class CommandList;
struct ResourceBarrier;
}

namespace GameEngine::Particles
{

// Per-particle status flags (mirrors GE_GPU_PARTICLE_FLAG_* in particle_gpu_common.glsl).
inline constexpr uint32_t kGpuParticleFlagAlive = 1u << 0u;
inline constexpr uint32_t kGpuParticleFlagHasRibbon = 1u << 1u;
inline constexpr uint32_t kGpuParticleFlagCollided = 1u << 2u;
inline constexpr uint32_t kGpuParticleFlagLocalSpace = 1u << 3u;

// Emitter flags (mirrors GE_GPU_EMITTER_FLAG_* in particle_gpu_common.glsl).
inline constexpr uint32_t kGpuEmitterFlagLocalSpace = 1u << 0u;
inline constexpr uint32_t kGpuEmitterFlagRibbon = 1u << 1u;
inline constexpr uint32_t kGpuEmitterFlagSurfaceOnly = 1u << 2u;

// Simulation flags (mirrors GE_GPU_SIM_FLAG_* in particle_gpu_common.glsl).
inline constexpr uint32_t kGpuSimFlagGroundBounce = 1u << 0u;
inline constexpr uint32_t kGpuSimFlagGroundKill = 1u << 1u;
inline constexpr uint32_t kGpuSimFlagDepthCollision = 1u << 2u;
inline constexpr uint32_t kGpuSimFlagDistanceFieldCollision = 1u << 3u;
inline constexpr uint32_t kGpuSimFlagSortEnabled = 1u << 4u;
inline constexpr uint32_t kGpuSimFlagKillOnDepth = 1u << 5u;
inline constexpr uint32_t kGpuSimFlagKillOnDistanceField = 1u << 6u;

/// Spawn shape for GPU particle emitters (matches GE_GPU_SHAPE_* in particle_gpu_common.glsl).
enum class GpuParticleSpawnShape : uint32_t
{
    Point = 0u,
    Sphere = 1u,
    Cone = 2u,
    Box = 3u
};

/// Transparent sort key order written by particle_gpu_compact.comp.
enum class GpuParticleSortMode : uint32_t
{
    BackToFront = 0u,
    FrontToBack = 1u
};

/// 128-byte std430 particle record mirroring GpuParticle in particle_gpu_common.glsl.
struct alignas(16) GpuParticle
{
    Mathematics::Vector4 PositionAge{};
    Mathematics::Vector4 VelocityLife{};
    Mathematics::Vector4 Color{1.0f, 1.0f, 1.0f, 1.0f};
    Mathematics::Vector4 StartColor{1.0f, 1.0f, 1.0f, 1.0f};
    Mathematics::Vector4 EndColor{1.0f, 1.0f, 1.0f, 0.0f};
    Mathematics::Vector4 SizeRotSeedRibbon{};
    Mathematics::Vector4 StartEndSizeDragFlags{};
    Mathematics::Vector4 PrevPosAndRestitution{};
};
static_assert(std::is_trivially_copyable_v<GpuParticle>);
static_assert(std::is_standard_layout_v<GpuParticle>);
static_assert(alignof(GpuParticle) == 16u);
static_assert(sizeof(GpuParticle) == 128u);
static_assert(offsetof(GpuParticle, PositionAge) == 0u);
static_assert(offsetof(GpuParticle, VelocityLife) == 16u);
static_assert(offsetof(GpuParticle, Color) == 32u);
static_assert(offsetof(GpuParticle, StartColor) == 48u);
static_assert(offsetof(GpuParticle, EndColor) == 64u);
static_assert(offsetof(GpuParticle, SizeRotSeedRibbon) == 80u);
static_assert(offsetof(GpuParticle, StartEndSizeDragFlags) == 96u);
static_assert(offsetof(GpuParticle, PrevPosAndRestitution) == 112u);

/// 32-byte std430 counter block mirroring GpuParticleCounters in particle_gpu_common.glsl.
/// DeadCount and PrevAliveCount persist across frames; fields from AliveCount onward reset each frame.
struct alignas(16) GpuParticleCounters
{
    uint32_t DeadCount = 0u;
    uint32_t PrevAliveCount = 0u;
    uint32_t AliveCount = 0u;
    uint32_t EmittedThisFrame = 0u;
    uint32_t KilledThisFrame = 0u;
    uint32_t SortCount = 0u;
    uint32_t RibbonVertexCount = 0u;
    uint32_t Reserved = 0u;
};
static_assert(std::is_trivially_copyable_v<GpuParticleCounters>);
static_assert(std::is_standard_layout_v<GpuParticleCounters>);
static_assert(alignof(GpuParticleCounters) == 16u);
static_assert(sizeof(GpuParticleCounters) == 32u);
static_assert(offsetof(GpuParticleCounters, DeadCount) == 0u);
static_assert(offsetof(GpuParticleCounters, PrevAliveCount) == 4u);
static_assert(offsetof(GpuParticleCounters, AliveCount) == 8u);
static_assert(offsetof(GpuParticleCounters, EmittedThisFrame) == 12u);
static_assert(offsetof(GpuParticleCounters, KilledThisFrame) == 16u);
static_assert(offsetof(GpuParticleCounters, SortCount) == 20u);
static_assert(offsetof(GpuParticleCounters, RibbonVertexCount) == 24u);
static_assert(offsetof(GpuParticleCounters, Reserved) == 28u);

/// 64-byte std430 indirect draw arguments mirroring GpuParticleDrawIndirect in particle_gpu_common.glsl.
struct alignas(16) GpuParticleDrawIndirect
{
    // Offset 0: DrawIndirectCommand (non-indexed sprite quad strip).
    uint32_t VertexCount = 0u;
    uint32_t InstanceCount = 0u;
    uint32_t FirstVertex = 0u;
    uint32_t FirstInstance = 0u;
    // Offset 16: DrawIndexedIndirectCommand (indexed quad/mesh particle).
    uint32_t IndexCount = 0u;
    uint32_t IndexedInstanceCount = 0u;
    uint32_t FirstIndex = 0u;
    int32_t VertexOffset = 0;
    uint32_t FirstIndexedInstance = 0u;
    uint32_t Pad0 = 0u;
    uint32_t Pad1 = 0u;
    uint32_t Pad2 = 0u;
    // Offset 48: DrawIndirectCommand (camera-facing ribbon triangle strip).
    uint32_t RibbonVertexCount = 0u;
    uint32_t RibbonInstanceCount = 0u;
    uint32_t RibbonFirstVertex = 0u;
    uint32_t RibbonFirstInstance = 0u;
};
static_assert(std::is_trivially_copyable_v<GpuParticleDrawIndirect>);
static_assert(std::is_standard_layout_v<GpuParticleDrawIndirect>);
static_assert(alignof(GpuParticleDrawIndirect) == 16u);
static_assert(sizeof(GpuParticleDrawIndirect) == 64u);
static_assert(offsetof(GpuParticleDrawIndirect, VertexCount) == 0u);
static_assert(offsetof(GpuParticleDrawIndirect, InstanceCount) == 4u);
static_assert(offsetof(GpuParticleDrawIndirect, IndexCount) == 16u);
static_assert(offsetof(GpuParticleDrawIndirect, IndexedInstanceCount) == 20u);
static_assert(offsetof(GpuParticleDrawIndirect, VertexOffset) == 28u);
static_assert(offsetof(GpuParticleDrawIndirect, FirstIndexedInstance) == 32u);
static_assert(offsetof(GpuParticleDrawIndirect, RibbonVertexCount) == 48u);
static_assert(offsetof(GpuParticleDrawIndirect, RibbonInstanceCount) == 52u);

/// 128-byte std430 emitter description mirroring GpuParticleEmitterDesc in particle_gpu_common.glsl.
struct alignas(16) GpuParticleEmitterDesc
{
    Mathematics::Vector4 PositionShape{0.0f, 0.0f, 0.0f, 0.0f};
    Mathematics::Vector4 DirectionSpeed{0.0f, 1.0f, 0.0f, 1.0f};
    Mathematics::Vector4 ShapeParams{1.0f, 1.0f, 1.0f, 0.0f};
    Mathematics::Vector4 StartColor{1.0f, 1.0f, 1.0f, 1.0f};
    Mathematics::Vector4 EndColor{1.0f, 1.0f, 1.0f, 0.0f};
    Mathematics::Vector4 LifetimeSize{1.0f, 2.0f, 0.25f, 0.0f};
    Mathematics::Vector4 PhysicsParams{0.0f, 0.5f, 0.0f, 0.0f};
    std::array<uint32_t, 4> EmitControl{0u, 1u, 0u, 0u}; // count, seed, ribbonId, emitterFlags
};
static_assert(std::is_trivially_copyable_v<GpuParticleEmitterDesc>);
static_assert(std::is_standard_layout_v<GpuParticleEmitterDesc>);
static_assert(alignof(GpuParticleEmitterDesc) == 16u);
static_assert(sizeof(GpuParticleEmitterDesc) == 128u);
static_assert(offsetof(GpuParticleEmitterDesc, PositionShape) == 0u);
static_assert(offsetof(GpuParticleEmitterDesc, DirectionSpeed) == 16u);
static_assert(offsetof(GpuParticleEmitterDesc, ShapeParams) == 32u);
static_assert(offsetof(GpuParticleEmitterDesc, StartColor) == 48u);
static_assert(offsetof(GpuParticleEmitterDesc, EndColor) == 64u);
static_assert(offsetof(GpuParticleEmitterDesc, LifetimeSize) == 80u);
static_assert(offsetof(GpuParticleEmitterDesc, PhysicsParams) == 96u);
static_assert(offsetof(GpuParticleEmitterDesc, EmitControl) == 112u);

/// 320-byte std140 simulation uniform block mirroring GpuParticleSimParams in particle_gpu_common.glsl.
struct alignas(16) GpuParticleSimParams
{
    Mathematics::Matrix4x4 ViewProj = Mathematics::Matrix4x4::Identity();
    Mathematics::Matrix4x4 InvViewProj = Mathematics::Matrix4x4::Identity();
    Mathematics::Vector4 GravityDt{0.0f, -9.81f, 0.0f, 1.0f / 60.0f};
    Mathematics::Vector4 CurlParams{0.0f, 0.5f, 0.0f, 1.0f};
    Mathematics::Vector4 GroundPlane{0.0f, 1.0f, 0.0f, 0.0f};
    Mathematics::Vector4 CollisionParams{1.0f, 0.2f, 0.5f, 0.0f};
    Mathematics::Vector4 CameraPosWS{0.0f, 0.0f, 0.0f, 0.01f};
    Mathematics::Vector4 RibbonAndViewport{1.0f, 1.0f, 0.1f, 0.7f};
    std::array<uint32_t, 4> DispatchParams{0u, 0u, 0u, 0u};
    std::array<uint32_t, 4> ExtraParams{0u, 6u, 0u, 0u};
    Mathematics::Vector4 CameraRightAndSdf{1.0f, 0.0f, 0.0f, 64.0f};
    Mathematics::Vector4 DepthViewportAndMisc{0.0f, 0.0f, 0.1f, 0.0f};
    Mathematics::Vector4 WindAndSeed{0.0f, 0.0f, 0.0f, 0.0f};
    std::array<uint32_t, 4> IndirectCounts{4u, 0u, 0u, 0u};
};
static_assert(std::is_trivially_copyable_v<GpuParticleSimParams>);
static_assert(std::is_standard_layout_v<GpuParticleSimParams>);
static_assert(alignof(GpuParticleSimParams) == 16u);
static_assert(sizeof(GpuParticleSimParams) == 320u);
static_assert(offsetof(GpuParticleSimParams, ViewProj) == 0u);
static_assert(offsetof(GpuParticleSimParams, InvViewProj) == 64u);
static_assert(offsetof(GpuParticleSimParams, GravityDt) == 128u);
static_assert(offsetof(GpuParticleSimParams, CurlParams) == 144u);
static_assert(offsetof(GpuParticleSimParams, GroundPlane) == 160u);
static_assert(offsetof(GpuParticleSimParams, CollisionParams) == 176u);
static_assert(offsetof(GpuParticleSimParams, CameraPosWS) == 192u);
static_assert(offsetof(GpuParticleSimParams, RibbonAndViewport) == 208u);
static_assert(offsetof(GpuParticleSimParams, DispatchParams) == 224u);
static_assert(offsetof(GpuParticleSimParams, ExtraParams) == 240u);
static_assert(offsetof(GpuParticleSimParams, CameraRightAndSdf) == 256u);
static_assert(offsetof(GpuParticleSimParams, DepthViewportAndMisc) == 272u);
static_assert(offsetof(GpuParticleSimParams, WindAndSeed) == 288u);
static_assert(offsetof(GpuParticleSimParams, IndirectCounts) == 304u);

/// 48-byte std430 ribbon vertex mirroring GpuRibbonVertex in particle_gpu_common.glsl.
struct alignas(16) GpuRibbonVertex
{
    Mathematics::Vector4 PositionWidth{};
    Mathematics::Vector4 Color{1.0f, 1.0f, 1.0f, 1.0f};
    Mathematics::Vector4 UvRibbonAge{};
};
static_assert(std::is_trivially_copyable_v<GpuRibbonVertex>);
static_assert(std::is_standard_layout_v<GpuRibbonVertex>);
static_assert(alignof(GpuRibbonVertex) == 16u);
static_assert(sizeof(GpuRibbonVertex) == 48u);
static_assert(offsetof(GpuRibbonVertex, PositionWidth) == 0u);
static_assert(offsetof(GpuRibbonVertex, Color) == 16u);
static_assert(offsetof(GpuRibbonVertex, UvRibbonAge) == 32u);

/// Encodes a spawn shape into the bit pattern stored in GpuParticleEmitterDesc::PositionShape.w.
float EncodeGpuParticleShape(GpuParticleSpawnShape shape) noexcept;

/// Decodes a spawn shape from GpuParticleEmitterDesc::PositionShape.w.
GpuParticleSpawnShape DecodeGpuParticleShape(float encoded) noexcept;

/// Result of validating emitter or simulation parameters before GPU upload.
struct GpuParticleValidationResult
{
    bool Ok = true;
    std::string Error;
};

/// Validates emitter shape, lifetime, size, drag, restitution, and color parameters.
GpuParticleValidationResult ValidateEmitterDesc(const GpuParticleEmitterDesc& desc);

/// Validates simulation timestep, plane normal, curl noise, collision, and ribbon parameters.
GpuParticleValidationResult ValidateSimParams(const GpuParticleSimParams& params);

/// CPU mirror of the GPU free-list stack accounting invariants.
struct GpuFreeListAccounting
{
    uint32_t Capacity = 0u;
    uint32_t DeadCount = 0u;
    uint32_t PrevAliveCount = 0u;
    uint32_t AliveCount = 0u;
    uint32_t EmittedThisFrame = 0u;
    uint32_t KilledThisFrame = 0u;

    void Reset(uint32_t capacity) noexcept;
    bool IsInvariantValid() const noexcept;
};

/// Advances one emit + simulate frame in the CPU free-list accounting mirror.
/// Returns false without mutating `state` when `state` is invalid or `killedCount` exceeds live particles.
bool StepFreeListAccounting(GpuFreeListAccounting& state,
                            uint32_t requestedEmit,
                            uint32_t killedCount,
                            uint32_t& outEmitted,
                            uint32_t& outSurvivors) noexcept;

/// Creation parameters for GpuParticleSimulator.
struct GpuParticleSimulatorDesc
{
    uint32_t Capacity = 4096u;
    uint32_t MaxEmitters = 64u;
    /// 0 allocates Capacity * 6 vertices when EnableRibbons is true.
    uint32_t MaxRibbonVertices = 0u;
    bool EnableRibbons = true;
    bool EnableSortBuffers = true;
    const char* DebugName = "GpuParticleSimulator";
};

/// Optional external depth and World Distance Field resources for collision passes.
struct GpuParticleCollisionResources
{
    Rendering::TextureHandle DepthTexture{};
    Rendering::TextureViewHandle DepthTextureView{};
    Rendering::SamplerHandle DepthSampler{};
    Rendering::BufferHandle WdfCascadesBuffer{};
    Rendering::BufferHandle WdfDataBuffer{};
};

/// Per-frame inputs consumed by GpuParticleSimulator::RecordFrame.
struct GpuParticleFrameInput
{
    std::span<const GpuParticleEmitterDesc> Emitters;
    GpuParticleSimParams Params{};
    GpuParticleCollisionResources Collision{};
    bool BuildRibbons = true;
};

/// Orchestrates the GPU compute particle simulation pipeline (emit, simulate, ribbon, compact).
/// Thread affinity: record and lifecycle calls belong to the caller's rendering thread.
class GpuParticleSimulator
{
  public:
    GpuParticleSimulator() = default;
    ~GpuParticleSimulator();

    GpuParticleSimulator(const GpuParticleSimulator&) = delete;
    GpuParticleSimulator& operator=(const GpuParticleSimulator&) = delete;
    GpuParticleSimulator(GpuParticleSimulator&& other) noexcept;
    GpuParticleSimulator& operator=(GpuParticleSimulator&& other) noexcept;

    /// Initializes GPU buffers and compute pipelines from Shaders/particle_gpu_*.shaderpkg.
    /// Returns false (with IsGpuSupported() == false) when headless or when core packages are absent.
    bool Initialize(Rendering::IDevice* device, const GpuParticleSimulatorDesc& desc = {});

    /// Releases every owned GPU resource and resets support flags. Safe to call multiple times.
    void Shutdown();

    /// Resets the dead free-list stack, counters, and indirect arguments on the GPU timeline.
    void Reset(Rendering::CommandList& cmd);

    /// Resets per-frame counters (AliveCount, Emitted, Killed, SortCount, RibbonVertexCount) while
    /// preserving DeadCount and PrevAliveCount across frames.
    void ResetFrameCounters(Rendering::CommandList& cmd);

    /// Records the full emit -> simulate -> (ribbon) -> compact sequence with exact barriers.
    /// Uploads Params and Emitters once before dispatch, then swaps the active alive ping-pong buffer.
    void RecordFrame(Rendering::CommandList& cmd, const GpuParticleFrameInput& input);

    /// Records the emit compute pass (call ResetFrameCounters before the first pass of a frame).
    void Emit(Rendering::CommandList& cmd,
              std::span<const GpuParticleEmitterDesc> emitters,
              const GpuParticleSimParams& params);

    /// Records the simulation compute pass (reads active alive list, writes pong alive list).
    void Simulate(Rendering::CommandList& cmd,
                  const GpuParticleSimParams& params,
                  const GpuParticleCollisionResources& collision = {});

    /// Records camera-facing ribbon vertex expansion for alive ribbon particles in the pong list.
    void BuildRibbons(Rendering::CommandList& cmd, const GpuParticleSimParams& params);

    /// Records indirect draw compaction, PrevAliveCount snapshot, optional sort keys, and swaps ping-pong lists.
    void Compact(Rendering::CommandList& cmd, const GpuParticleSimParams& params);

    bool IsGpuSupported() const noexcept { return m_GpuSupported; }
    bool IsRibbonSupported() const noexcept { return m_RibbonSupported; }
    uint32_t Capacity() const noexcept { return m_Capacity; }
    uint32_t MaxEmitters() const noexcept { return m_MaxEmitters; }
    uint32_t MaxRibbonVertices() const noexcept { return m_MaxRibbonVertices; }
    uint32_t CurrentAliveBufferIndex() const noexcept { return m_ActiveAliveIndex; }

    Rendering::BufferHandle ParticleBuffer() const noexcept { return m_ParticleBuffer; }
    Rendering::BufferHandle ActiveAliveBuffer() const noexcept { return m_AliveBuffers[m_ActiveAliveIndex]; }
    Rendering::BufferHandle DeadBuffer() const noexcept { return m_DeadBuffer; }
    Rendering::BufferHandle CounterBuffer() const noexcept { return m_CounterBuffer; }
    Rendering::BufferHandle IndirectBuffer() const noexcept { return m_IndirectBuffer; }
    Rendering::BufferHandle SortKeyBuffer() const noexcept { return m_SortKeyBuffer; }
    Rendering::BufferHandle SortValueBuffer() const noexcept { return m_SortValueBuffer; }
    Rendering::BufferHandle RibbonBuffer() const noexcept { return m_RibbonBuffer; }

  private:
    struct ComputePassState
    {
        Rendering::ComputePipelineId Id{};
        Rendering::PipelineHandle Pipeline{};
        Rendering::DescriptorSetLayoutDesc Set0{};
    };

    bool LoadPipelines();
    bool AllocateBuffers();
    bool AllocateDummyResources();
    void EnsureGpuInitialized(Rendering::CommandList& cmd);
    void TransitionBuffer(std::vector<Rendering::ResourceBarrier>& outBarriers,
                          Rendering::BufferHandle handle,
                          Rendering::ResourceState& currentState,
                          Rendering::ResourceState targetState) const;
    GpuParticleSimParams BuildEffectiveParams(const GpuParticleSimParams& params,
                                              uint32_t emitterCount,
                                              uint32_t totalEmitCount,
                                              bool buildRibbons) const;
    void UploadParamsIfChanged(const GpuParticleSimParams& params);
    uint32_t UploadEmitters(std::span<const GpuParticleEmitterDesc> emitters);

    Rendering::IDevice* m_Device = nullptr;
    std::string m_DebugName;
    uint32_t m_Capacity = 0u;
    uint32_t m_MaxEmitters = 0u;
    uint32_t m_MaxRibbonVertices = 0u;
    bool m_EnableRibbons = false;
    bool m_EnableSortBuffers = false;
    bool m_GpuSupported = false;
    bool m_RibbonSupported = false;
    bool m_NeedsInitialReset = false;
    bool m_HasUploadedParams = false;

    uint32_t m_ActiveAliveIndex = 0u;
    uint32_t m_FrameIndex = 0u;
    uint32_t m_ConservativeAliveBound = 0u;
    uint32_t m_LastEmitterCount = 0u;
    uint32_t m_LastTotalEmitCount = 0u;
    bool m_LastBuildRibbons = false;

    ComputePassState m_EmitPass{};
    ComputePassState m_SimulatePass{};
    ComputePassState m_CompactPass{};
    ComputePassState m_RibbonPass{};

    Rendering::BufferHandle m_ParticleBuffer{};
    std::array<Rendering::BufferHandle, 2> m_AliveBuffers{};
    Rendering::BufferHandle m_DeadBuffer{};
    Rendering::BufferHandle m_DeadInitStaging{};
    Rendering::BufferHandle m_CounterBuffer{};
    Rendering::BufferHandle m_CounterInitStaging{};
    Rendering::BufferHandle m_IndirectBuffer{};
    Rendering::BufferHandle m_EmitterBuffer{};
    Rendering::BufferHandle m_ParamsBuffer{};
    Rendering::BufferHandle m_SortKeyBuffer{};
    Rendering::BufferHandle m_SortValueBuffer{};
    Rendering::BufferHandle m_RibbonBuffer{};
    Rendering::BufferHandle m_DummyWdfCascades{};
    Rendering::BufferHandle m_DummyWdfData{};
    Rendering::TextureHandle m_DummyDepthTexture{};
    Rendering::SamplerHandle m_DummyDepthSampler{};

    Rendering::ResourceState m_ParticleState = Rendering::ResourceState::Common;
    std::array<Rendering::ResourceState, 2> m_AliveState{
        Rendering::ResourceState::Common, Rendering::ResourceState::Common};
    Rendering::ResourceState m_DeadState = Rendering::ResourceState::Common;
    Rendering::ResourceState m_CounterState = Rendering::ResourceState::Common;
    Rendering::ResourceState m_IndirectState = Rendering::ResourceState::Common;
    Rendering::ResourceState m_SortKeyState = Rendering::ResourceState::Common;
    Rendering::ResourceState m_SortValueState = Rendering::ResourceState::Common;
    Rendering::ResourceState m_RibbonState = Rendering::ResourceState::Common;
    Rendering::ResourceState m_DummyWdfCascadesState = Rendering::ResourceState::Common;
    Rendering::ResourceState m_DummyWdfDataState = Rendering::ResourceState::Common;
    Rendering::ResourceState m_DummyDepthState = Rendering::ResourceState::Undefined;

    GpuParticleSimParams m_LastUploadedParams{};
    std::vector<GpuParticleEmitterDesc> m_EmitterScratch;
};

} // namespace GameEngine::Particles
