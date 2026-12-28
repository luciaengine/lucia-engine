#include "Particles/GpuParticleSimulator.h"

#include "Logger/Logger.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Types/Color.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <memory>
#include <utility>
#include <vector>

namespace GameEngine::Particles
{
namespace
{
using Rendering::BufferDesc;
using Rendering::BufferHandle;
using Rendering::BufferMemoryUsage;
using Rendering::BufferUsage;
using Rendering::CommandList;
using Rendering::DescriptorSetHandle;
using Rendering::DescriptorType;
using Rendering::DescriptorWrite;
using Rendering::IDevice;
using Rendering::ResourceBarrier;
using Rendering::ResourceState;
using Rendering::SamplerDesc;
using Rendering::TextureDesc;
using Rendering::TextureFormat;
using Rendering::TextureUsage;

constexpr uint32_t kWorkgroupSize = 64u;
constexpr uint32_t kCounterResetOffsetBytes = static_cast<uint32_t>(offsetof(GpuParticleCounters, AliveCount));
constexpr uint32_t kCounterResetSizeBytes = sizeof(uint32_t) * 5u; // Alive..RibbonVertexCount
constexpr size_t kDummyWdfCascadesBytes = 32u;
constexpr size_t kDummyWdfDataBytes = 16u;

constexpr const char* kEmitShaderPkg = "Shaders/particle_gpu_emit.shaderpkg";
constexpr const char* kSimulateShaderPkg = "Shaders/particle_gpu_simulate.shaderpkg";
constexpr const char* kCompactShaderPkg = "Shaders/particle_gpu_compact.shaderpkg";
constexpr const char* kRibbonShaderPkg = "Shaders/particle_gpu_ribbon.shaderpkg";

constexpr uint32_t kKnownEmitterFlagsMask =
    kGpuEmitterFlagLocalSpace | kGpuEmitterFlagRibbon | kGpuEmitterFlagSurfaceOnly;
constexpr uint32_t kKnownSimFlagsMask = kGpuSimFlagGroundBounce | kGpuSimFlagGroundKill |
                                        kGpuSimFlagDepthCollision | kGpuSimFlagDistanceFieldCollision |
                                        kGpuSimFlagSortEnabled | kGpuSimFlagKillOnDepth |
                                        kGpuSimFlagKillOnDistanceField;

uint32_t DispatchGroups(uint32_t itemCount) noexcept
{
    return (itemCount + kWorkgroupSize - 1u) / kWorkgroupSize;
}

bool IsFiniteVec4(const Mathematics::Vector4& v) noexcept
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::isfinite(v.w);
}

bool IsFiniteVec3(const Mathematics::Vector4& v) noexcept
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

DescriptorWrite MakeStorageWrite(uint32_t binding, BufferHandle buffer) noexcept
{
    DescriptorWrite w{};
    w.Binding = binding;
    w.Type = DescriptorType::StorageBuffer;
    w.Buffer = buffer;
    w.Offset = 0u;
    w.Range = 0u;
    return w;
}

DescriptorWrite MakeUniformWrite(uint32_t binding, BufferHandle buffer) noexcept
{
    DescriptorWrite w{};
    w.Binding = binding;
    w.Type = DescriptorType::UniformBuffer;
    w.Buffer = buffer;
    w.Offset = 0u;
    w.Range = sizeof(GpuParticleSimParams);
    return w;
}

DescriptorWrite MakeSampledTextureWrite(uint32_t binding,
                                        Rendering::TextureHandle texture,
                                        Rendering::TextureViewHandle view,
                                        Rendering::SamplerHandle sampler) noexcept
{
    DescriptorWrite w{};
    w.Binding = binding;
    w.Type = DescriptorType::CombinedImageSampler;
    w.Texture = texture;
    w.View = view;
    w.Sampler = sampler;
    return w;
}

BufferHandle CreateGpuBuffer(IDevice& device,
                             size_t sizeBytes,
                             BufferUsage usage,
                             BufferMemoryUsage memoryUsage,
                             const char* debugName)
{
    BufferDesc desc{};
    desc.size = sizeBytes;
    desc.usage = static_cast<uint32_t>(usage);
    desc.memoryUsage = memoryUsage;
    desc.persistent = true;
    desc.debugName = debugName;
    return device.CreateBuffer(desc);
}

void DestroyIfValid(IDevice& device, BufferHandle& handle)
{
    if (handle.IsValid())
    {
        device.DestroyBuffer(handle);
        handle = {};
    }
}

} // namespace

float EncodeGpuParticleShape(GpuParticleSpawnShape shape) noexcept
{
    return std::bit_cast<float>(static_cast<uint32_t>(shape));
}

GpuParticleSpawnShape DecodeGpuParticleShape(float encoded) noexcept
{
    const uint32_t raw = std::bit_cast<uint32_t>(encoded);
    if (raw <= static_cast<uint32_t>(GpuParticleSpawnShape::Box))
        return static_cast<GpuParticleSpawnShape>(raw);
    return GpuParticleSpawnShape::Point;
}

GpuParticleValidationResult ValidateEmitterDesc(const GpuParticleEmitterDesc& desc)
{
    if (!IsFiniteVec3(desc.PositionShape))
        return {false, "Emitter position contains non-finite components."};

    const uint32_t rawShape = std::bit_cast<uint32_t>(desc.PositionShape.w);
    if (rawShape > static_cast<uint32_t>(GpuParticleSpawnShape::Box))
        return {false, "Emitter spawn shape enum is out of range."};

    if (!IsFiniteVec4(desc.DirectionSpeed) || desc.DirectionSpeed.w < 0.0f)
        return {false, "Emitter direction/speed must be finite with non-negative speed."};

    if (!IsFiniteVec4(desc.ShapeParams))
        return {false, "Emitter shape parameters contain non-finite components."};

    if (desc.ShapeParams.x < 0.0f || desc.ShapeParams.y < 0.0f || desc.ShapeParams.z < 0.0f)
        return {false, "Emitter shape extents/radius must be non-negative."};

    if (desc.ShapeParams.w < 0.0f || desc.ShapeParams.w > 1.0f)
        return {false, "Emitter speed jitter must lie in [0, 1]."};

    if (!IsFiniteVec4(desc.StartColor) || !IsFiniteVec4(desc.EndColor))
        return {false, "Emitter colors contain non-finite components."};

    if (!IsFiniteVec4(desc.LifetimeSize) || desc.LifetimeSize.x <= 0.0f || desc.LifetimeSize.y < desc.LifetimeSize.x)
        return {false, "Emitter lifetime range must satisfy 0 < min <= max."};

    if (desc.LifetimeSize.z < 0.0f || desc.LifetimeSize.w < 0.0f)
        return {false, "Emitter particle sizes must be non-negative."};

    if (!IsFiniteVec4(desc.PhysicsParams) || desc.PhysicsParams.x < 0.0f)
        return {false, "Emitter drag must be finite and non-negative."};

    if (desc.PhysicsParams.y < 0.0f || desc.PhysicsParams.y > 1.0f)
        return {false, "Emitter restitution must lie in [0, 1]."};

    if ((desc.EmitControl[3] & ~kKnownEmitterFlagsMask) != 0u)
        return {false, "Emitter flags contain unknown bits."};

    return {true, {}};
}

GpuParticleValidationResult ValidateSimParams(const GpuParticleSimParams& params)
{
    if (!IsFiniteVec4(params.GravityDt) || params.GravityDt.w < 0.0f)
        return {false, "Simulation gravity/deltaTime must be finite with non-negative deltaTime."};

    if (!IsFiniteVec4(params.CurlParams) || params.CurlParams.y <= 0.0f || params.CurlParams.w < 0.0f)
        return {false, "Curl noise frequency must be positive and global drag scale non-negative."};

    if (!IsFiniteVec4(params.GroundPlane))
        return {false, "Ground plane parameters contain non-finite components."};

    const uint32_t simFlags = params.DispatchParams[3];
    if ((simFlags & ~kKnownSimFlagsMask) != 0u)
        return {false, "Simulation flags contain unknown bits."};

    if ((simFlags & (kGpuSimFlagGroundBounce | kGpuSimFlagGroundKill)) != 0u)
    {
        const float normalLenSq = params.GroundPlane.x * params.GroundPlane.x +
                                  params.GroundPlane.y * params.GroundPlane.y +
                                  params.GroundPlane.z * params.GroundPlane.z;
        if (normalLenSq <= 1.0e-8f)
            return {false, "Ground plane normal must be non-zero when ground collision is enabled."};
    }

    if (!IsFiniteVec4(params.CollisionParams) || params.CollisionParams.x < 0.0f ||
        params.CollisionParams.y < 0.0f || params.CollisionParams.y > 1.0f || params.CollisionParams.z < 0.0f)
    {
        return {false, "Collision parameters must be finite with friction in [0, 1] and non-negative thickness."};
    }

    if (!IsFiniteVec4(params.CameraPosWS) || params.CameraPosWS.w < 0.0f)
        return {false, "Camera position and collision bias must be finite with non-negative bias."};

    if (!IsFiniteVec4(params.RibbonAndViewport) || params.RibbonAndViewport.x < 0.0f ||
        params.RibbonAndViewport.y <= 0.0f || params.RibbonAndViewport.z < 0.0f ||
        params.RibbonAndViewport.z > 1.0f || params.RibbonAndViewport.w < 0.0f ||
        params.RibbonAndViewport.w >= 1.0f)
    {
        return {false, "Ribbon parameters must have non-negative width, positive UV scale, taper in [0, 1], fadeStart in [0, 1)."};
    }

    if (params.IndirectCounts[2] > static_cast<uint32_t>(GpuParticleSortMode::FrontToBack))
        return {false, "Sort mode is out of range."};

    return {true, {}};
}

void GpuFreeListAccounting::Reset(uint32_t capacity) noexcept
{
    Capacity = capacity;
    DeadCount = capacity;
    PrevAliveCount = 0u;
    AliveCount = 0u;
    EmittedThisFrame = 0u;
    KilledThisFrame = 0u;
}

bool GpuFreeListAccounting::IsInvariantValid() const noexcept
{
    if (DeadCount > Capacity || PrevAliveCount > Capacity || AliveCount > Capacity)
        return false;
    return (static_cast<uint64_t>(PrevAliveCount) + static_cast<uint64_t>(DeadCount)) ==
           static_cast<uint64_t>(Capacity);
}

bool StepFreeListAccounting(GpuFreeListAccounting& state,
                            uint32_t requestedEmit,
                            uint32_t killedCount,
                            uint32_t& outEmitted,
                            uint32_t& outSurvivors) noexcept
{
    outEmitted = 0u;
    outSurvivors = 0u;
    if (!state.IsInvariantValid())
        return false;

    const uint32_t emitted = std::min(requestedEmit, state.DeadCount);
    const uint32_t enteringSim = state.PrevAliveCount + emitted;
    if (killedCount > enteringSim)
        return false;

    const uint32_t deadAfterEmit = state.DeadCount - emitted;
    const uint32_t survivors = enteringSim - killedCount;
    const uint32_t deadAfterSim = deadAfterEmit + killedCount;

    state.EmittedThisFrame = emitted;
    state.KilledThisFrame = killedCount;
    state.AliveCount = survivors;
    state.PrevAliveCount = survivors;
    state.DeadCount = deadAfterSim;

    outEmitted = emitted;
    outSurvivors = survivors;
    return state.IsInvariantValid();
}

GpuParticleSimulator::~GpuParticleSimulator()
{
    Shutdown();
}

GpuParticleSimulator::GpuParticleSimulator(GpuParticleSimulator&& other) noexcept
    : m_Device(std::exchange(other.m_Device, nullptr)),
      m_DebugName(std::move(other.m_DebugName)),
      m_Capacity(std::exchange(other.m_Capacity, 0u)),
      m_MaxEmitters(std::exchange(other.m_MaxEmitters, 0u)),
      m_MaxRibbonVertices(std::exchange(other.m_MaxRibbonVertices, 0u)),
      m_EnableRibbons(std::exchange(other.m_EnableRibbons, false)),
      m_EnableSortBuffers(std::exchange(other.m_EnableSortBuffers, false)),
      m_GpuSupported(std::exchange(other.m_GpuSupported, false)),
      m_RibbonSupported(std::exchange(other.m_RibbonSupported, false)),
      m_NeedsInitialReset(std::exchange(other.m_NeedsInitialReset, false)),
      m_HasUploadedParams(std::exchange(other.m_HasUploadedParams, false)),
      m_ActiveAliveIndex(std::exchange(other.m_ActiveAliveIndex, 0u)),
      m_FrameIndex(std::exchange(other.m_FrameIndex, 0u)),
      m_ConservativeAliveBound(std::exchange(other.m_ConservativeAliveBound, 0u)),
      m_LastEmitterCount(std::exchange(other.m_LastEmitterCount, 0u)),
      m_LastTotalEmitCount(std::exchange(other.m_LastTotalEmitCount, 0u)),
      m_LastBuildRibbons(std::exchange(other.m_LastBuildRibbons, false)),
      m_EmitPass(std::exchange(other.m_EmitPass, {})),
      m_SimulatePass(std::exchange(other.m_SimulatePass, {})),
      m_CompactPass(std::exchange(other.m_CompactPass, {})),
      m_RibbonPass(std::exchange(other.m_RibbonPass, {})),
      m_ParticleBuffer(std::exchange(other.m_ParticleBuffer, {})),
      m_AliveBuffers(std::exchange(other.m_AliveBuffers, {})),
      m_DeadBuffer(std::exchange(other.m_DeadBuffer, {})),
      m_DeadInitStaging(std::exchange(other.m_DeadInitStaging, {})),
      m_CounterBuffer(std::exchange(other.m_CounterBuffer, {})),
      m_CounterInitStaging(std::exchange(other.m_CounterInitStaging, {})),
      m_IndirectBuffer(std::exchange(other.m_IndirectBuffer, {})),
      m_EmitterBuffer(std::exchange(other.m_EmitterBuffer, {})),
      m_ParamsBuffer(std::exchange(other.m_ParamsBuffer, {})),
      m_SortKeyBuffer(std::exchange(other.m_SortKeyBuffer, {})),
      m_SortValueBuffer(std::exchange(other.m_SortValueBuffer, {})),
      m_RibbonBuffer(std::exchange(other.m_RibbonBuffer, {})),
      m_DummyWdfCascades(std::exchange(other.m_DummyWdfCascades, {})),
      m_DummyWdfData(std::exchange(other.m_DummyWdfData, {})),
      m_DummyDepthTexture(std::exchange(other.m_DummyDepthTexture, {})),
      m_DummyDepthSampler(std::exchange(other.m_DummyDepthSampler, {})),
      m_ParticleState(other.m_ParticleState),
      m_AliveState(other.m_AliveState),
      m_DeadState(other.m_DeadState),
      m_CounterState(other.m_CounterState),
      m_IndirectState(other.m_IndirectState),
      m_SortKeyState(other.m_SortKeyState),
      m_SortValueState(other.m_SortValueState),
      m_RibbonState(other.m_RibbonState),
      m_DummyWdfCascadesState(other.m_DummyWdfCascadesState),
      m_DummyWdfDataState(other.m_DummyWdfDataState),
      m_DummyDepthState(other.m_DummyDepthState),
      m_LastUploadedParams(other.m_LastUploadedParams),
      m_EmitterScratch(std::move(other.m_EmitterScratch))
{
}

GpuParticleSimulator& GpuParticleSimulator::operator=(GpuParticleSimulator&& other) noexcept
{
    if (this == &other)
        return *this;

    Shutdown();
    m_Device = std::exchange(other.m_Device, nullptr);
    m_DebugName = std::move(other.m_DebugName);
    m_Capacity = std::exchange(other.m_Capacity, 0u);
    m_MaxEmitters = std::exchange(other.m_MaxEmitters, 0u);
    m_MaxRibbonVertices = std::exchange(other.m_MaxRibbonVertices, 0u);
    m_EnableRibbons = std::exchange(other.m_EnableRibbons, false);
    m_EnableSortBuffers = std::exchange(other.m_EnableSortBuffers, false);
    m_GpuSupported = std::exchange(other.m_GpuSupported, false);
    m_RibbonSupported = std::exchange(other.m_RibbonSupported, false);
    m_NeedsInitialReset = std::exchange(other.m_NeedsInitialReset, false);
    m_HasUploadedParams = std::exchange(other.m_HasUploadedParams, false);
    m_ActiveAliveIndex = std::exchange(other.m_ActiveAliveIndex, 0u);
    m_FrameIndex = std::exchange(other.m_FrameIndex, 0u);
    m_ConservativeAliveBound = std::exchange(other.m_ConservativeAliveBound, 0u);
    m_LastEmitterCount = std::exchange(other.m_LastEmitterCount, 0u);
    m_LastTotalEmitCount = std::exchange(other.m_LastTotalEmitCount, 0u);
    m_LastBuildRibbons = std::exchange(other.m_LastBuildRibbons, false);
    m_EmitPass = std::exchange(other.m_EmitPass, {});
    m_SimulatePass = std::exchange(other.m_SimulatePass, {});
    m_CompactPass = std::exchange(other.m_CompactPass, {});
    m_RibbonPass = std::exchange(other.m_RibbonPass, {});
    m_ParticleBuffer = std::exchange(other.m_ParticleBuffer, {});
    m_AliveBuffers = std::exchange(other.m_AliveBuffers, {});
    m_DeadBuffer = std::exchange(other.m_DeadBuffer, {});
    m_DeadInitStaging = std::exchange(other.m_DeadInitStaging, {});
    m_CounterBuffer = std::exchange(other.m_CounterBuffer, {});
    m_CounterInitStaging = std::exchange(other.m_CounterInitStaging, {});
    m_IndirectBuffer = std::exchange(other.m_IndirectBuffer, {});
    m_EmitterBuffer = std::exchange(other.m_EmitterBuffer, {});
    m_ParamsBuffer = std::exchange(other.m_ParamsBuffer, {});
    m_SortKeyBuffer = std::exchange(other.m_SortKeyBuffer, {});
    m_SortValueBuffer = std::exchange(other.m_SortValueBuffer, {});
    m_RibbonBuffer = std::exchange(other.m_RibbonBuffer, {});
    m_DummyWdfCascades = std::exchange(other.m_DummyWdfCascades, {});
    m_DummyWdfData = std::exchange(other.m_DummyWdfData, {});
    m_DummyDepthTexture = std::exchange(other.m_DummyDepthTexture, {});
    m_DummyDepthSampler = std::exchange(other.m_DummyDepthSampler, {});
    m_ParticleState = other.m_ParticleState;
    m_AliveState = other.m_AliveState;
    m_DeadState = other.m_DeadState;
    m_CounterState = other.m_CounterState;
    m_IndirectState = other.m_IndirectState;
    m_SortKeyState = other.m_SortKeyState;
    m_SortValueState = other.m_SortValueState;
    m_RibbonState = other.m_RibbonState;
    m_DummyWdfCascadesState = other.m_DummyWdfCascadesState;
    m_DummyWdfDataState = other.m_DummyWdfDataState;
    m_DummyDepthState = other.m_DummyDepthState;
    m_LastUploadedParams = other.m_LastUploadedParams;
    m_EmitterScratch = std::move(other.m_EmitterScratch);
    return *this;
}

bool GpuParticleSimulator::Initialize(IDevice* device, const GpuParticleSimulatorDesc& desc)
{
    Shutdown();

    if (!device || desc.Capacity == 0u || desc.MaxEmitters == 0u)
        return false;

    m_Device = device;
    m_DebugName = desc.DebugName ? desc.DebugName : "GpuParticleSimulator";
    m_Capacity = desc.Capacity;
    m_MaxEmitters = desc.MaxEmitters;
    m_EnableRibbons = desc.EnableRibbons;
    m_EnableSortBuffers = desc.EnableSortBuffers;
    m_MaxRibbonVertices =
        m_EnableRibbons ? (desc.MaxRibbonVertices > 0u ? desc.MaxRibbonVertices : m_Capacity * 6u) : 0u;

    if (!LoadPipelines())
    {
        Shutdown();
        return false;
    }

    if (!AllocateBuffers() || !AllocateDummyResources())
    {
        Logger::Log::Warning("{}: failed to allocate GPU particle buffers.", m_DebugName);
        Shutdown();
        return false;
    }

    m_EmitterScratch.reserve(m_MaxEmitters);
    m_NeedsInitialReset = true;
    m_GpuSupported = true;
    return true;
}

void GpuParticleSimulator::Shutdown()
{
    if (m_Device)
    {
        DestroyIfValid(*m_Device, m_ParticleBuffer);
        DestroyIfValid(*m_Device, m_AliveBuffers[0]);
        DestroyIfValid(*m_Device, m_AliveBuffers[1]);
        DestroyIfValid(*m_Device, m_DeadBuffer);
        DestroyIfValid(*m_Device, m_DeadInitStaging);
        DestroyIfValid(*m_Device, m_CounterBuffer);
        DestroyIfValid(*m_Device, m_CounterInitStaging);
        DestroyIfValid(*m_Device, m_IndirectBuffer);
        DestroyIfValid(*m_Device, m_EmitterBuffer);
        DestroyIfValid(*m_Device, m_ParamsBuffer);
        DestroyIfValid(*m_Device, m_SortKeyBuffer);
        DestroyIfValid(*m_Device, m_SortValueBuffer);
        DestroyIfValid(*m_Device, m_RibbonBuffer);
        DestroyIfValid(*m_Device, m_DummyWdfCascades);
        DestroyIfValid(*m_Device, m_DummyWdfData);
        if (m_DummyDepthTexture.IsValid())
        {
            m_Device->DestroyTexture(m_DummyDepthTexture);
            m_DummyDepthTexture = {};
        }
        if (m_DummyDepthSampler.IsValid())
        {
            m_Device->DestroySampler(m_DummyDepthSampler);
            m_DummyDepthSampler = {};
        }
    }

    m_Device = nullptr;
    m_Capacity = 0u;
    m_MaxEmitters = 0u;
    m_MaxRibbonVertices = 0u;
    m_EnableRibbons = false;
    m_EnableSortBuffers = false;
    m_GpuSupported = false;
    m_RibbonSupported = false;
    m_NeedsInitialReset = false;
    m_HasUploadedParams = false;
    m_ActiveAliveIndex = 0u;
    m_FrameIndex = 0u;
    m_ConservativeAliveBound = 0u;
    m_LastEmitterCount = 0u;
    m_LastTotalEmitCount = 0u;
    m_LastBuildRibbons = false;
    m_EmitPass = {};
    m_SimulatePass = {};
    m_CompactPass = {};
    m_RibbonPass = {};
    m_ParticleState = ResourceState::Common;
    m_AliveState = {ResourceState::Common, ResourceState::Common};
    m_DeadState = ResourceState::Common;
    m_CounterState = ResourceState::Common;
    m_IndirectState = ResourceState::Common;
    m_SortKeyState = ResourceState::Common;
    m_SortValueState = ResourceState::Common;
    m_RibbonState = ResourceState::Common;
    m_DummyWdfCascadesState = ResourceState::Common;
    m_DummyWdfDataState = ResourceState::Common;
    m_DummyDepthState = ResourceState::Undefined;
    m_LastUploadedParams = {};
    m_EmitterScratch.clear();
}

bool GpuParticleSimulator::LoadPipelines()
{
    auto loadOne = [this](const char* pkgPath, const char* debugName, ComputePassState& outPass) -> bool
    {
        std::unique_ptr<Rendering::ShaderMeta> meta;
        std::string err;
        const Rendering::ComputePipelineId id =
            Rendering::MaterialHelper::InternComputePackage(*m_Device, pkgPath, debugName, meta, outPass.Set0, &err);
        if (!id.IsValid())
        {
            Logger::Log::Warning("{}: {} unavailable ({}); GPU particle simulation disabled.",
                                 m_DebugName, pkgPath, err);
            return false;
        }
        const Rendering::PipelineHandle handle = m_Device->GetOrCreateComputePipeline(id);
        if (!handle.IsValid())
        {
            Logger::Log::Warning("{}: failed to create compute pipeline for {}.", m_DebugName, pkgPath);
            return false;
        }
        outPass.Id = id;
        outPass.Pipeline = handle;
        return true;
    };

    if (!loadOne(kEmitShaderPkg, "GpuParticles.Emit", m_EmitPass) ||
        !loadOne(kSimulateShaderPkg, "GpuParticles.Simulate", m_SimulatePass) ||
        !loadOne(kCompactShaderPkg, "GpuParticles.Compact", m_CompactPass))
    {
        return false;
    }

    m_RibbonSupported = false;
    if (m_EnableRibbons)
    {
        std::unique_ptr<Rendering::ShaderMeta> ribbonMeta;
        std::string err;
        const Rendering::ComputePipelineId id = Rendering::MaterialHelper::InternComputePackage(
            *m_Device, kRibbonShaderPkg, "GpuParticles.Ribbon", ribbonMeta, m_RibbonPass.Set0, &err);
        if (id.IsValid())
        {
            const Rendering::PipelineHandle handle = m_Device->GetOrCreateComputePipeline(id);
            if (handle.IsValid())
            {
                m_RibbonPass.Id = id;
                m_RibbonPass.Pipeline = handle;
                m_RibbonSupported = true;
            }
        }
        if (!m_RibbonSupported)
        {
            Logger::Log::Warning("{}: {} unavailable ({}); GPU ribbons disabled.",
                                 m_DebugName, kRibbonShaderPkg, err);
        }
    }

    return true;
}

bool GpuParticleSimulator::AllocateBuffers()
{
    const BufferUsage ssboRw = BufferUsage::Storage | BufferUsage::TransferSrc | BufferUsage::TransferDst;
    const size_t particleBytes = static_cast<size_t>(m_Capacity) * sizeof(GpuParticle);
    const size_t indexListBytes = static_cast<size_t>(m_Capacity) * sizeof(uint32_t);
    const size_t sortBytes = m_EnableSortBuffers ? indexListBytes : sizeof(uint32_t) * 4u;
    const size_t ribbonBytes =
        (m_EnableRibbons && m_MaxRibbonVertices > 0u)
            ? static_cast<size_t>(m_MaxRibbonVertices) * sizeof(GpuRibbonVertex)
            : sizeof(GpuRibbonVertex);
    const size_t emitterBytes = static_cast<size_t>(m_MaxEmitters) * sizeof(GpuParticleEmitterDesc);

    m_ParticleBuffer = CreateGpuBuffer(*m_Device, particleBytes, ssboRw, BufferMemoryUsage::DeviceLocal,
                                       "GpuParticles.Pool");
    m_AliveBuffers[0] = CreateGpuBuffer(*m_Device, indexListBytes, ssboRw, BufferMemoryUsage::DeviceLocal,
                                        "GpuParticles.AliveA");
    m_AliveBuffers[1] = CreateGpuBuffer(*m_Device, indexListBytes, ssboRw, BufferMemoryUsage::DeviceLocal,
                                        "GpuParticles.AliveB");
    m_DeadBuffer = CreateGpuBuffer(*m_Device, indexListBytes, ssboRw, BufferMemoryUsage::DeviceLocal,
                                   "GpuParticles.DeadList");
    m_DeadInitStaging = CreateGpuBuffer(*m_Device, indexListBytes, BufferUsage::TransferSrc,
                                        BufferMemoryUsage::Upload, "GpuParticles.DeadInitStaging");
    m_CounterBuffer = CreateGpuBuffer(*m_Device, sizeof(GpuParticleCounters), ssboRw,
                                      BufferMemoryUsage::DeviceLocal, "GpuParticles.Counters");
    m_CounterInitStaging = CreateGpuBuffer(*m_Device, sizeof(GpuParticleCounters), BufferUsage::TransferSrc,
                                           BufferMemoryUsage::Upload, "GpuParticles.CounterInitStaging");
    m_IndirectBuffer = CreateGpuBuffer(*m_Device, sizeof(GpuParticleDrawIndirect),
                                       ssboRw | BufferUsage::Indirect, BufferMemoryUsage::DeviceLocal,
                                       "GpuParticles.IndirectArgs");
    m_EmitterBuffer = CreateGpuBuffer(*m_Device, emitterBytes, BufferUsage::Storage | BufferUsage::TransferDst,
                                      BufferMemoryUsage::Upload, "GpuParticles.Emitters");
    m_ParamsBuffer = CreateGpuBuffer(*m_Device, sizeof(GpuParticleSimParams),
                                     BufferUsage::Uniform | BufferUsage::TransferDst,
                                     BufferMemoryUsage::Upload, "GpuParticles.SimParams");
    m_SortKeyBuffer = CreateGpuBuffer(*m_Device, sortBytes, ssboRw, BufferMemoryUsage::DeviceLocal,
                                      "GpuParticles.SortKeys");
    m_SortValueBuffer = CreateGpuBuffer(*m_Device, sortBytes, ssboRw, BufferMemoryUsage::DeviceLocal,
                                        "GpuParticles.SortValues");
    m_RibbonBuffer = CreateGpuBuffer(*m_Device, ribbonBytes, ssboRw | BufferUsage::Vertex,
                                     BufferMemoryUsage::DeviceLocal, "GpuParticles.Ribbons");

    if (!m_ParticleBuffer.IsValid() || !m_AliveBuffers[0].IsValid() || !m_AliveBuffers[1].IsValid() ||
        !m_DeadBuffer.IsValid() || !m_DeadInitStaging.IsValid() || !m_CounterBuffer.IsValid() ||
        !m_CounterInitStaging.IsValid() || !m_IndirectBuffer.IsValid() || !m_EmitterBuffer.IsValid() ||
        !m_ParamsBuffer.IsValid() || !m_SortKeyBuffer.IsValid() || !m_SortValueBuffer.IsValid() ||
        !m_RibbonBuffer.IsValid())
    {
        return false;
    }

    // Seed the immutable GPU reset staging buffers with [0..Capacity-1] and DeadCount = Capacity.
    std::vector<uint32_t> deadIndices(m_Capacity);
    for (uint32_t i = 0u; i < m_Capacity; ++i)
        deadIndices[i] = i;
    m_Device->UpdateBuffer(m_DeadInitStaging, 0u, deadIndices.size() * sizeof(uint32_t), deadIndices.data());

    GpuParticleCounters initialCounters{};
    initialCounters.DeadCount = m_Capacity;
    m_Device->UpdateBuffer(m_CounterInitStaging, 0u, sizeof(GpuParticleCounters), &initialCounters);

    return true;
}

bool GpuParticleSimulator::AllocateDummyResources()
{
    m_DummyWdfCascades = CreateGpuBuffer(*m_Device, kDummyWdfCascadesBytes,
                                         BufferUsage::Storage | BufferUsage::TransferDst,
                                         BufferMemoryUsage::DeviceLocal, "GpuParticles.DummyWdfCascades");
    m_DummyWdfData = CreateGpuBuffer(*m_Device, kDummyWdfDataBytes,
                                     BufferUsage::Storage | BufferUsage::TransferDst,
                                     BufferMemoryUsage::DeviceLocal, "GpuParticles.DummyWdfData");

    TextureDesc depthDesc{};
    depthDesc.width = 1u;
    depthDesc.height = 1u;
    depthDesc.depth = 1u;
    depthDesc.mipLevels = 1u;
    depthDesc.arrayLayers = 1u;
    depthDesc.format = static_cast<uint32_t>(TextureFormat::R32_FLOAT);
    depthDesc.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
    depthDesc.persistent = true;
    depthDesc.debugName = "GpuParticles.DummyDepth";
    m_DummyDepthTexture = m_Device->CreateTexture(depthDesc);

    m_DummyDepthSampler = m_Device->CreateSampler(SamplerDesc::PointClamp("GpuParticles.PointClamp"));

    return m_DummyWdfCascades.IsValid() && m_DummyWdfData.IsValid() && m_DummyDepthTexture.IsValid() &&
           m_DummyDepthSampler.IsValid();
}

void GpuParticleSimulator::TransitionBuffer(std::vector<ResourceBarrier>& outBarriers,
                                            BufferHandle handle,
                                            ResourceState& currentState,
                                            ResourceState targetState) const
{
    if (!handle.IsValid())
        return;
    // UnorderedAccess -> UnorderedAccess must always emit a barrier for UAV write-after-read / read-after-write.
    if (currentState != targetState || targetState == ResourceState::UnorderedAccess)
    {
        outBarriers.push_back(ResourceBarrier::CreateBufferBarrier(handle, currentState, targetState));
        currentState = targetState;
    }
}

void GpuParticleSimulator::EnsureGpuInitialized(CommandList& cmd)
{
    if (m_NeedsInitialReset)
        Reset(cmd);
}

void GpuParticleSimulator::Reset(CommandList& cmd)
{
    if (!m_GpuSupported || !m_Device)
        return;

    std::vector<ResourceBarrier> preBarriers;
    preBarriers.reserve(6u);
    TransitionBuffer(preBarriers, m_DeadBuffer, m_DeadState, ResourceState::CopyDest);
    TransitionBuffer(preBarriers, m_CounterBuffer, m_CounterState, ResourceState::CopyDest);
    TransitionBuffer(preBarriers, m_IndirectBuffer, m_IndirectState, ResourceState::CopyDest);
    TransitionBuffer(preBarriers, m_DummyWdfCascades, m_DummyWdfCascadesState, ResourceState::CopyDest);
    TransitionBuffer(preBarriers, m_DummyWdfData, m_DummyWdfDataState, ResourceState::CopyDest);
    if (!preBarriers.empty())
        cmd.BarrierBatch(preBarriers);

    cmd.CopyBuffer(m_DeadInitStaging, m_DeadBuffer, static_cast<size_t>(m_Capacity) * sizeof(uint32_t));
    cmd.CopyBuffer(m_CounterInitStaging, m_CounterBuffer, sizeof(GpuParticleCounters));
    cmd.FillBuffer(m_IndirectBuffer, 0u, sizeof(GpuParticleDrawIndirect), 0u);
    cmd.FillBuffer(m_DummyWdfCascades, 0u, kDummyWdfCascadesBytes, 0u);
    cmd.FillBuffer(m_DummyWdfData, 0u, kDummyWdfDataBytes, 0u);
    if (m_DummyDepthState == ResourceState::Undefined)
    {
        cmd.ClearColorImageSubresource(m_DummyDepthTexture, 0u, 0u, ColorLinear(0.0f, 0.0f, 0.0f, 0.0f));
        m_DummyDepthState = ResourceState::CopyDest;
    }

    std::vector<ResourceBarrier> postBarriers;
    postBarriers.reserve(6u);
    TransitionBuffer(postBarriers, m_DeadBuffer, m_DeadState, ResourceState::UnorderedAccess);
    TransitionBuffer(postBarriers, m_CounterBuffer, m_CounterState, ResourceState::UnorderedAccess);
    TransitionBuffer(postBarriers, m_IndirectBuffer, m_IndirectState, ResourceState::IndirectArgs);
    TransitionBuffer(postBarriers, m_DummyWdfCascades, m_DummyWdfCascadesState, ResourceState::ShaderResource);
    TransitionBuffer(postBarriers, m_DummyWdfData, m_DummyWdfDataState, ResourceState::ShaderResource);
    if (m_DummyDepthState != ResourceState::ShaderResource)
    {
        postBarriers.push_back(ResourceBarrier::CreateTextureBarrier(
            m_DummyDepthTexture, m_DummyDepthState, ResourceState::ShaderResource));
        m_DummyDepthState = ResourceState::ShaderResource;
    }
    if (!postBarriers.empty())
        cmd.BarrierBatch(postBarriers);

    m_ActiveAliveIndex = 0u;
    m_ConservativeAliveBound = 0u;
    m_LastEmitterCount = 0u;
    m_LastTotalEmitCount = 0u;
    m_LastBuildRibbons = false;
    m_NeedsInitialReset = false;
    m_HasUploadedParams = false;
}

void GpuParticleSimulator::ResetFrameCounters(CommandList& cmd)
{
    if (!m_GpuSupported || !m_Device)
        return;

    EnsureGpuInitialized(cmd);

    cmd.Barrier(ResourceBarrier::CreateBufferBarrier(m_CounterBuffer, m_CounterState, ResourceState::CopyDest));
    m_CounterState = ResourceState::CopyDest;
    cmd.FillBuffer(m_CounterBuffer, kCounterResetOffsetBytes, kCounterResetSizeBytes, 0u);
    cmd.Barrier(ResourceBarrier::CreateBufferBarrier(m_CounterBuffer, m_CounterState, ResourceState::UnorderedAccess));
    m_CounterState = ResourceState::UnorderedAccess;
    m_LastEmitterCount = 0u;
    m_LastTotalEmitCount = 0u;
    m_LastBuildRibbons = false;
}

GpuParticleSimParams GpuParticleSimulator::BuildEffectiveParams(const GpuParticleSimParams& params,
                                                                uint32_t emitterCount,
                                                                uint32_t totalEmitCount,
                                                                bool buildRibbons) const
{
    GpuParticleSimParams effective = params;
    effective.DispatchParams[0] = m_Capacity;
    effective.DispatchParams[1] = totalEmitCount;
    effective.DispatchParams[2] = emitterCount;
    if (!m_EnableSortBuffers)
        effective.DispatchParams[3] &= ~kGpuSimFlagSortEnabled;

    effective.ExtraParams[0] = m_MaxRibbonVertices;
    effective.ExtraParams[1] = std::max(effective.ExtraParams[1], 6u);

    effective.IndirectCounts[0] = std::max(effective.IndirectCounts[0], 4u);
    effective.IndirectCounts[1] = m_FrameIndex;
    effective.IndirectCounts[3] = (buildRibbons && m_RibbonSupported && m_MaxRibbonVertices >= 6u) ? 1u : 0u;
    return effective;
}

void GpuParticleSimulator::UploadParamsIfChanged(const GpuParticleSimParams& params)
{
    if (m_HasUploadedParams && std::memcmp(&m_LastUploadedParams, &params, sizeof(GpuParticleSimParams)) == 0)
        return;
    m_Device->UpdateBuffer(m_ParamsBuffer, 0u, sizeof(GpuParticleSimParams), &params);
    m_LastUploadedParams = params;
    m_HasUploadedParams = true;
}

uint32_t GpuParticleSimulator::UploadEmitters(std::span<const GpuParticleEmitterDesc> emitters)
{
    m_EmitterScratch.clear();
    uint32_t totalEmitCount = 0u;

    for (const GpuParticleEmitterDesc& emitter : emitters)
    {
        if (m_EmitterScratch.size() >= m_MaxEmitters)
            break;
        const GpuParticleValidationResult check = ValidateEmitterDesc(emitter);
        if (!check.Ok)
        {
            Logger::Log::Warning("{}: skipping invalid emitter ({}).", m_DebugName, check.Error);
            continue;
        }
        if (emitter.EmitControl[0] == 0u)
            continue;
        m_EmitterScratch.push_back(emitter);
        const uint64_t nextTotal = static_cast<uint64_t>(totalEmitCount) + emitter.EmitControl[0];
        totalEmitCount = static_cast<uint32_t>(std::min<uint64_t>(nextTotal, m_Capacity));
    }

    if (!m_EmitterScratch.empty())
    {
        m_Device->UpdateBuffer(m_EmitterBuffer, 0u,
                               m_EmitterScratch.size() * sizeof(GpuParticleEmitterDesc),
                               m_EmitterScratch.data());
    }
    return totalEmitCount;
}

void GpuParticleSimulator::RecordFrame(CommandList& cmd, const GpuParticleFrameInput& input)
{
    if (!m_GpuSupported || !m_Device)
        return;

    const GpuParticleValidationResult paramCheck = ValidateSimParams(input.Params);
    if (!paramCheck.Ok)
    {
        Logger::Log::Warning("{}: invalid simulation params ({}).", m_DebugName, paramCheck.Error);
        return;
    }

    EnsureGpuInitialized(cmd);
    ResetFrameCounters(cmd);

    const uint32_t totalEmit = UploadEmitters(input.Emitters);
    const uint32_t emitterCount = static_cast<uint32_t>(m_EmitterScratch.size());
    const bool runRibbons = input.BuildRibbons && m_RibbonSupported && m_MaxRibbonVertices >= 6u;
    m_LastEmitterCount = emitterCount;
    m_LastTotalEmitCount = totalEmit;
    m_LastBuildRibbons = runRibbons;
    const GpuParticleSimParams effective = BuildEffectiveParams(input.Params, emitterCount, totalEmit, runRibbons);
    UploadParamsIfChanged(effective);

    if (totalEmit > 0u && emitterCount > 0u)
    {
        const uint32_t inIdx = m_ActiveAliveIndex;
        std::vector<ResourceBarrier> preEmit;
        preEmit.reserve(4u);
        TransitionBuffer(preEmit, m_ParticleBuffer, m_ParticleState, ResourceState::UnorderedAccess);
        TransitionBuffer(preEmit, m_DeadBuffer, m_DeadState, ResourceState::UnorderedAccess);
        TransitionBuffer(preEmit, m_AliveBuffers[inIdx], m_AliveState[inIdx], ResourceState::UnorderedAccess);
        TransitionBuffer(preEmit, m_CounterBuffer, m_CounterState, ResourceState::UnorderedAccess);
        if (!preEmit.empty())
            cmd.BarrierBatch(preEmit);

        const std::array<DescriptorWrite, 6> writes{
            MakeStorageWrite(0u, m_ParticleBuffer),
            MakeStorageWrite(1u, m_DeadBuffer),
            MakeStorageWrite(2u, m_AliveBuffers[inIdx]),
            MakeStorageWrite(3u, m_CounterBuffer),
            MakeStorageWrite(4u, m_EmitterBuffer),
            MakeUniformWrite(5u, m_ParamsBuffer),
        };
        const DescriptorSetHandle ds =
            m_Device->GetOrCreateDescriptorSet(m_EmitPass.Set0, writes, "GpuParticles.EmitSet0");
        if (ds.IsValid())
        {
            cmd.SetPipeline(m_EmitPass.Pipeline);
            cmd.BindDescriptorSet(0u, ds, m_EmitPass.Pipeline);
            cmd.Dispatch(DispatchGroups(totalEmit), 1u, 1u);
            const uint64_t nextBound = static_cast<uint64_t>(m_ConservativeAliveBound) + totalEmit;
            m_ConservativeAliveBound = static_cast<uint32_t>(std::min<uint64_t>(nextBound, m_Capacity));
        }
    }

    Simulate(cmd, effective, input.Collision);
    if (runRibbons)
        BuildRibbons(cmd, effective);
    Compact(cmd, effective);
    ++m_FrameIndex;
}

void GpuParticleSimulator::Emit(CommandList& cmd,
                                std::span<const GpuParticleEmitterDesc> emitters,
                                const GpuParticleSimParams& params)
{
    if (!m_GpuSupported || !m_Device)
        return;

    const GpuParticleValidationResult paramCheck = ValidateSimParams(params);
    if (!paramCheck.Ok)
    {
        Logger::Log::Warning("{}: invalid emit params ({}).", m_DebugName, paramCheck.Error);
        return;
    }

    EnsureGpuInitialized(cmd);
    const uint32_t totalEmit = UploadEmitters(emitters);
    const uint32_t emitterCount = static_cast<uint32_t>(m_EmitterScratch.size());
    if (totalEmit == 0u || emitterCount == 0u)
        return;

    const bool runRibbons = m_RibbonSupported && m_MaxRibbonVertices >= 6u;
    m_LastEmitterCount = emitterCount;
    m_LastTotalEmitCount = totalEmit;
    m_LastBuildRibbons = runRibbons;
    const GpuParticleSimParams effective = BuildEffectiveParams(params, emitterCount, totalEmit, runRibbons);
    UploadParamsIfChanged(effective);

    const uint32_t inIdx = m_ActiveAliveIndex;
    std::vector<ResourceBarrier> barriers;
    barriers.reserve(4u);
    TransitionBuffer(barriers, m_ParticleBuffer, m_ParticleState, ResourceState::UnorderedAccess);
    TransitionBuffer(barriers, m_DeadBuffer, m_DeadState, ResourceState::UnorderedAccess);
    TransitionBuffer(barriers, m_AliveBuffers[inIdx], m_AliveState[inIdx], ResourceState::UnorderedAccess);
    TransitionBuffer(barriers, m_CounterBuffer, m_CounterState, ResourceState::UnorderedAccess);
    if (!barriers.empty())
        cmd.BarrierBatch(barriers);

    const std::array<DescriptorWrite, 6> writes{
        MakeStorageWrite(0u, m_ParticleBuffer),
        MakeStorageWrite(1u, m_DeadBuffer),
        MakeStorageWrite(2u, m_AliveBuffers[inIdx]),
        MakeStorageWrite(3u, m_CounterBuffer),
        MakeStorageWrite(4u, m_EmitterBuffer),
        MakeUniformWrite(5u, m_ParamsBuffer),
    };
    const DescriptorSetHandle ds =
        m_Device->GetOrCreateDescriptorSet(m_EmitPass.Set0, writes, "GpuParticles.EmitSet0");
    if (!ds.IsValid())
        return;

    cmd.SetPipeline(m_EmitPass.Pipeline);
    cmd.BindDescriptorSet(0u, ds, m_EmitPass.Pipeline);
    cmd.Dispatch(DispatchGroups(totalEmit), 1u, 1u);
    const uint64_t nextBound = static_cast<uint64_t>(m_ConservativeAliveBound) + totalEmit;
    m_ConservativeAliveBound = static_cast<uint32_t>(std::min<uint64_t>(nextBound, m_Capacity));
}

void GpuParticleSimulator::Simulate(CommandList& cmd,
                                    const GpuParticleSimParams& params,
                                    const GpuParticleCollisionResources& collision)
{
    if (!m_GpuSupported || !m_Device)
        return;

    EnsureGpuInitialized(cmd);
    const uint32_t emitterCount = params.DispatchParams[2] > 0u ? params.DispatchParams[2] : m_LastEmitterCount;
    const uint32_t totalEmit = params.DispatchParams[1] > 0u ? params.DispatchParams[1] : m_LastTotalEmitCount;
    const bool buildRibbons = params.IndirectCounts[3] != 0u || m_LastBuildRibbons;
    UploadParamsIfChanged(BuildEffectiveParams(params, emitterCount, totalEmit, buildRibbons));

    const uint32_t inIdx = m_ActiveAliveIndex;
    const uint32_t outIdx = 1u - inIdx;

    std::vector<ResourceBarrier> barriers;
    barriers.reserve(5u);
    TransitionBuffer(barriers, m_ParticleBuffer, m_ParticleState, ResourceState::UnorderedAccess);
    TransitionBuffer(barriers, m_AliveBuffers[inIdx], m_AliveState[inIdx], ResourceState::UnorderedAccess);
    TransitionBuffer(barriers, m_AliveBuffers[outIdx], m_AliveState[outIdx], ResourceState::UnorderedAccess);
    TransitionBuffer(barriers, m_DeadBuffer, m_DeadState, ResourceState::UnorderedAccess);
    TransitionBuffer(barriers, m_CounterBuffer, m_CounterState, ResourceState::UnorderedAccess);
    if (!barriers.empty())
        cmd.BarrierBatch(barriers);

    const Rendering::TextureHandle depthTex =
        collision.DepthTexture.IsValid() ? collision.DepthTexture : m_DummyDepthTexture;
    const Rendering::TextureViewHandle depthView =
        collision.DepthTexture.IsValid() ? collision.DepthTextureView : Rendering::TextureViewHandle{};
    const Rendering::SamplerHandle depthSampler =
        collision.DepthSampler.IsValid() ? collision.DepthSampler : m_DummyDepthSampler;
    const BufferHandle wdfCascades =
        collision.WdfCascadesBuffer.IsValid() ? collision.WdfCascadesBuffer : m_DummyWdfCascades;
    const BufferHandle wdfData = collision.WdfDataBuffer.IsValid() ? collision.WdfDataBuffer : m_DummyWdfData;

    const std::array<DescriptorWrite, 9> writes{
        MakeStorageWrite(0u, m_ParticleBuffer),
        MakeStorageWrite(1u, m_AliveBuffers[inIdx]),
        MakeStorageWrite(2u, m_AliveBuffers[outIdx]),
        MakeStorageWrite(3u, m_DeadBuffer),
        MakeStorageWrite(4u, m_CounterBuffer),
        MakeUniformWrite(5u, m_ParamsBuffer),
        MakeSampledTextureWrite(6u, depthTex, depthView, depthSampler),
        MakeStorageWrite(7u, wdfCascades),
        MakeStorageWrite(8u, wdfData),
    };
    const DescriptorSetHandle ds =
        m_Device->GetOrCreateDescriptorSet(m_SimulatePass.Set0, writes, "GpuParticles.SimulateSet0");
    if (!ds.IsValid() || m_ConservativeAliveBound == 0u)
        return;

    cmd.SetPipeline(m_SimulatePass.Pipeline);
    cmd.BindDescriptorSet(0u, ds, m_SimulatePass.Pipeline);
    cmd.Dispatch(DispatchGroups(m_ConservativeAliveBound), 1u, 1u);
}

void GpuParticleSimulator::BuildRibbons(CommandList& cmd, const GpuParticleSimParams& params)
{
    if (!m_GpuSupported || !m_RibbonSupported || !m_Device || m_MaxRibbonVertices < 6u)
        return;

    EnsureGpuInitialized(cmd);
    const uint32_t emitterCount = params.DispatchParams[2] > 0u ? params.DispatchParams[2] : m_LastEmitterCount;
    const uint32_t totalEmit = params.DispatchParams[1] > 0u ? params.DispatchParams[1] : m_LastTotalEmitCount;
    m_LastBuildRibbons = true;
    UploadParamsIfChanged(BuildEffectiveParams(params, emitterCount, totalEmit, true));

    const uint32_t outIdx = 1u - m_ActiveAliveIndex;
    std::vector<ResourceBarrier> barriers;
    barriers.reserve(4u);
    TransitionBuffer(barriers, m_ParticleBuffer, m_ParticleState, ResourceState::UnorderedAccess);
    TransitionBuffer(barriers, m_AliveBuffers[outIdx], m_AliveState[outIdx], ResourceState::UnorderedAccess);
    TransitionBuffer(barriers, m_CounterBuffer, m_CounterState, ResourceState::UnorderedAccess);
    TransitionBuffer(barriers, m_RibbonBuffer, m_RibbonState, ResourceState::UnorderedAccess);
    if (!barriers.empty())
        cmd.BarrierBatch(barriers);

    const std::array<DescriptorWrite, 5> writes{
        MakeStorageWrite(0u, m_ParticleBuffer),
        MakeStorageWrite(1u, m_AliveBuffers[outIdx]),
        MakeStorageWrite(2u, m_CounterBuffer),
        MakeStorageWrite(3u, m_RibbonBuffer),
        MakeUniformWrite(4u, m_ParamsBuffer),
    };
    const DescriptorSetHandle ds =
        m_Device->GetOrCreateDescriptorSet(m_RibbonPass.Set0, writes, "GpuParticles.RibbonSet0");
    if (!ds.IsValid() || m_ConservativeAliveBound == 0u)
        return;

    cmd.SetPipeline(m_RibbonPass.Pipeline);
    cmd.BindDescriptorSet(0u, ds, m_RibbonPass.Pipeline);
    cmd.Dispatch(DispatchGroups(m_ConservativeAliveBound), 1u, 1u);
}

void GpuParticleSimulator::Compact(CommandList& cmd, const GpuParticleSimParams& params)
{
    if (!m_GpuSupported || !m_Device)
        return;

    EnsureGpuInitialized(cmd);
    const uint32_t emitterCount = params.DispatchParams[2] > 0u ? params.DispatchParams[2] : m_LastEmitterCount;
    const uint32_t totalEmit = params.DispatchParams[1] > 0u ? params.DispatchParams[1] : m_LastTotalEmitCount;
    const bool buildRibbons = params.IndirectCounts[3] != 0u || m_LastBuildRibbons;
    const GpuParticleSimParams effective = BuildEffectiveParams(params, emitterCount, totalEmit, buildRibbons);
    UploadParamsIfChanged(effective);

    const uint32_t outIdx = 1u - m_ActiveAliveIndex;
    std::vector<ResourceBarrier> preBarriers;
    preBarriers.reserve(6u);
    TransitionBuffer(preBarriers, m_ParticleBuffer, m_ParticleState, ResourceState::UnorderedAccess);
    TransitionBuffer(preBarriers, m_AliveBuffers[outIdx], m_AliveState[outIdx], ResourceState::UnorderedAccess);
    TransitionBuffer(preBarriers, m_CounterBuffer, m_CounterState, ResourceState::UnorderedAccess);
    TransitionBuffer(preBarriers, m_IndirectBuffer, m_IndirectState, ResourceState::UnorderedAccess);
    TransitionBuffer(preBarriers, m_SortKeyBuffer, m_SortKeyState, ResourceState::UnorderedAccess);
    TransitionBuffer(preBarriers, m_SortValueBuffer, m_SortValueState, ResourceState::UnorderedAccess);
    if (!preBarriers.empty())
        cmd.BarrierBatch(preBarriers);

    const std::array<DescriptorWrite, 7> writes{
        MakeStorageWrite(0u, m_ParticleBuffer),
        MakeStorageWrite(1u, m_AliveBuffers[outIdx]),
        MakeStorageWrite(2u, m_CounterBuffer),
        MakeStorageWrite(3u, m_IndirectBuffer),
        MakeStorageWrite(4u, m_SortKeyBuffer),
        MakeStorageWrite(5u, m_SortValueBuffer),
        MakeUniformWrite(6u, m_ParamsBuffer),
    };
    const DescriptorSetHandle ds =
        m_Device->GetOrCreateDescriptorSet(m_CompactPass.Set0, writes, "GpuParticles.CompactSet0");
    if (ds.IsValid())
    {
        const bool sortEnabled = (effective.DispatchParams[3] & kGpuSimFlagSortEnabled) != 0u;
        const uint32_t groups =
            (sortEnabled && m_ConservativeAliveBound > 0u) ? DispatchGroups(m_ConservativeAliveBound) : 1u;

        cmd.SetPipeline(m_CompactPass.Pipeline);
        cmd.BindDescriptorSet(0u, ds, m_CompactPass.Pipeline);
        cmd.Dispatch(groups, 1u, 1u);
    }

    std::vector<ResourceBarrier> postBarriers;
    postBarriers.reserve(4u);
    TransitionBuffer(postBarriers, m_IndirectBuffer, m_IndirectState, ResourceState::IndirectArgs);
    TransitionBuffer(postBarriers, m_CounterBuffer, m_CounterState, ResourceState::UnorderedAccess);
    TransitionBuffer(postBarriers, m_SortKeyBuffer, m_SortKeyState, ResourceState::ShaderResource);
    TransitionBuffer(postBarriers, m_SortValueBuffer, m_SortValueState, ResourceState::ShaderResource);
    if (!postBarriers.empty())
        cmd.BarrierBatch(postBarriers);

    m_ActiveAliveIndex = outIdx;
}

} // namespace GameEngine::Particles
