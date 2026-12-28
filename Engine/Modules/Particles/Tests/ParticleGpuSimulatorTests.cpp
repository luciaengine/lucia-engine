#include "Particles/GpuParticleSimulator.h"

#include "Rendering/Common/Utils.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <memory>
#include <vector>

namespace GameEngine::Particles
{
namespace
{

void SetHeadlessEnv()
{
#if defined(_WIN32)
    _putenv_s("GE_HEADLESS_TEST", "1");
#else
    setenv("GE_HEADLESS_TEST", "1", 1);
#endif
}

std::filesystem::path ResolveParticleTestShaderPath(const std::filesystem::path& relativePath)
{
    namespace fs = std::filesystem;
    std::error_code ec;

#ifdef RENDERING_SHADER_OUTPUT_DIR
    const fs::path builtDirect = fs::path(RENDERING_SHADER_OUTPUT_DIR) / relativePath.filename();
    if (fs::exists(builtDirect, ec))
        return builtDirect;
    const fs::path builtRel = fs::path(RENDERING_SHADER_OUTPUT_DIR) / relativePath;
    if (fs::exists(builtRel, ec))
        return builtRel;
#endif

    const fs::path cwdPath = fs::current_path(ec) / relativePath;
    if (!ec && fs::exists(cwdPath, ec))
        return cwdPath;

#ifdef RENDERING_SOURCE_DIR
    const fs::path srcPath = fs::path(RENDERING_SOURCE_DIR) / relativePath;
    if (fs::exists(srcPath, ec))
        return srcPath;
#endif

    return {};
}

class ScopedShaderResolver
{
  public:
    ScopedShaderResolver()
    {
        Rendering::Utils::SetShaderPathResolver(&ResolveParticleTestShaderPath);
    }

    ~ScopedShaderResolver()
    {
        Rendering::Utils::SetShaderPathResolver(nullptr);
    }
};

std::unique_ptr<Rendering::IDevice> CreateHeadlessDevice()
{
    SetHeadlessEnv();
    Rendering::DeviceDesc desc{};
    desc.applicationName = "ParticleGpuSimulatorTests";
    desc.preferredAPI = Rendering::GraphicsAPI::Vulkan;
    desc.enableDynamicRendering = true;
    auto device = Rendering::DeviceFactory::CreateDevice(desc);
    if (!device || !device->Initialize(desc))
        return nullptr;
    return device;
}

template <typename T>
bool ReadBackStruct(Rendering::IDevice& device,
                    Rendering::BufferHandle srcBuffer,
                    Rendering::ResourceState srcState,
                    T& outValue)
{
    Rendering::BufferDesc rbDesc{};
    rbDesc.size = sizeof(T);
    rbDesc.usage = static_cast<uint32_t>(Rendering::BufferUsage::TransferDst);
    rbDesc.memoryUsage = Rendering::BufferMemoryUsage::Readback;
    rbDesc.debugName = "ParticleGpuTest.Readback";
    const Rendering::BufferHandle rb = device.CreateBuffer(rbDesc);
    if (!rb.IsValid())
        return false;

    auto cmd = device.CreateCommandList(Rendering::IDevice::QueueType::Graphics);
    if (!cmd)
    {
        device.DestroyBuffer(rb);
        return false;
    }

    cmd->Begin();
    cmd->Barrier(Rendering::ResourceBarrier::CreateBufferBarrier(srcBuffer, srcState, Rendering::ResourceState::CopySource));
    cmd->CopyBuffer(srcBuffer, rb, sizeof(T));
    cmd->Barrier(Rendering::ResourceBarrier::CreateBufferBarrier(srcBuffer, Rendering::ResourceState::CopySource, srcState));
    cmd->End();

    const bool submitted = device.QueueSubmit(Rendering::IDevice::QueueType::Graphics, {cmd.get()}, {}, {});
    device.WaitForIdle();

    bool ok = false;
    if (submitted)
    {
        if (void* mapped = device.MapBuffer(rb))
        {
            std::memcpy(&outValue, mapped, sizeof(T));
            device.UnmapBuffer(rb);
            ok = true;
        }
    }
    device.DestroyBuffer(rb);
    return ok;
}

TEST(ParticleGpuSimulatorTests, GpuStructsMatchStd430AndStd140AbiLayout)
{
    EXPECT_EQ(sizeof(GpuParticle), 128u);
    EXPECT_EQ(alignof(GpuParticle), 16u);
    EXPECT_EQ(offsetof(GpuParticle, PositionAge), 0u);
    EXPECT_EQ(offsetof(GpuParticle, VelocityLife), 16u);
    EXPECT_EQ(offsetof(GpuParticle, Color), 32u);
    EXPECT_EQ(offsetof(GpuParticle, StartColor), 48u);
    EXPECT_EQ(offsetof(GpuParticle, EndColor), 64u);
    EXPECT_EQ(offsetof(GpuParticle, SizeRotSeedRibbon), 80u);
    EXPECT_EQ(offsetof(GpuParticle, StartEndSizeDragFlags), 96u);
    EXPECT_EQ(offsetof(GpuParticle, PrevPosAndRestitution), 112u);

    EXPECT_EQ(sizeof(GpuParticleCounters), 32u);
    EXPECT_EQ(alignof(GpuParticleCounters), 16u);
    EXPECT_EQ(offsetof(GpuParticleCounters, DeadCount), 0u);
    EXPECT_EQ(offsetof(GpuParticleCounters, PrevAliveCount), 4u);
    EXPECT_EQ(offsetof(GpuParticleCounters, AliveCount), 8u);
    EXPECT_EQ(offsetof(GpuParticleCounters, EmittedThisFrame), 12u);
    EXPECT_EQ(offsetof(GpuParticleCounters, KilledThisFrame), 16u);
    EXPECT_EQ(offsetof(GpuParticleCounters, SortCount), 20u);
    EXPECT_EQ(offsetof(GpuParticleCounters, RibbonVertexCount), 24u);
    EXPECT_EQ(offsetof(GpuParticleCounters, Reserved), 28u);

    EXPECT_EQ(sizeof(GpuParticleDrawIndirect), 64u);
    EXPECT_EQ(alignof(GpuParticleDrawIndirect), 16u);
    EXPECT_EQ(offsetof(GpuParticleDrawIndirect, VertexCount), 0u);
    EXPECT_EQ(offsetof(GpuParticleDrawIndirect, InstanceCount), 4u);
    EXPECT_EQ(offsetof(GpuParticleDrawIndirect, IndexCount), 16u);
    EXPECT_EQ(offsetof(GpuParticleDrawIndirect, IndexedInstanceCount), 20u);
    EXPECT_EQ(offsetof(GpuParticleDrawIndirect, RibbonVertexCount), 48u);
    EXPECT_EQ(offsetof(GpuParticleDrawIndirect, RibbonInstanceCount), 52u);

    EXPECT_EQ(sizeof(GpuParticleEmitterDesc), 128u);
    EXPECT_EQ(alignof(GpuParticleEmitterDesc), 16u);
    EXPECT_EQ(offsetof(GpuParticleEmitterDesc, PositionShape), 0u);
    EXPECT_EQ(offsetof(GpuParticleEmitterDesc, DirectionSpeed), 16u);
    EXPECT_EQ(offsetof(GpuParticleEmitterDesc, ShapeParams), 32u);
    EXPECT_EQ(offsetof(GpuParticleEmitterDesc, StartColor), 48u);
    EXPECT_EQ(offsetof(GpuParticleEmitterDesc, EndColor), 64u);
    EXPECT_EQ(offsetof(GpuParticleEmitterDesc, LifetimeSize), 80u);
    EXPECT_EQ(offsetof(GpuParticleEmitterDesc, PhysicsParams), 96u);
    EXPECT_EQ(offsetof(GpuParticleEmitterDesc, EmitControl), 112u);

    EXPECT_EQ(sizeof(GpuParticleSimParams), 320u);
    EXPECT_EQ(alignof(GpuParticleSimParams), 16u);
    EXPECT_EQ(offsetof(GpuParticleSimParams, ViewProj), 0u);
    EXPECT_EQ(offsetof(GpuParticleSimParams, InvViewProj), 64u);
    EXPECT_EQ(offsetof(GpuParticleSimParams, GravityDt), 128u);
    EXPECT_EQ(offsetof(GpuParticleSimParams, CurlParams), 144u);
    EXPECT_EQ(offsetof(GpuParticleSimParams, GroundPlane), 160u);
    EXPECT_EQ(offsetof(GpuParticleSimParams, CollisionParams), 176u);
    EXPECT_EQ(offsetof(GpuParticleSimParams, CameraPosWS), 192u);
    EXPECT_EQ(offsetof(GpuParticleSimParams, RibbonAndViewport), 208u);
    EXPECT_EQ(offsetof(GpuParticleSimParams, DispatchParams), 224u);
    EXPECT_EQ(offsetof(GpuParticleSimParams, ExtraParams), 240u);
    EXPECT_EQ(offsetof(GpuParticleSimParams, CameraRightAndSdf), 256u);
    EXPECT_EQ(offsetof(GpuParticleSimParams, DepthViewportAndMisc), 272u);
    EXPECT_EQ(offsetof(GpuParticleSimParams, WindAndSeed), 288u);
    EXPECT_EQ(offsetof(GpuParticleSimParams, IndirectCounts), 304u);

    EXPECT_EQ(sizeof(GpuRibbonVertex), 48u);
    EXPECT_EQ(alignof(GpuRibbonVertex), 16u);
    EXPECT_EQ(offsetof(GpuRibbonVertex, PositionWidth), 0u);
    EXPECT_EQ(offsetof(GpuRibbonVertex, Color), 16u);
    EXPECT_EQ(offsetof(GpuRibbonVertex, UvRibbonAge), 32u);

    EXPECT_EQ(DecodeGpuParticleShape(EncodeGpuParticleShape(GpuParticleSpawnShape::Point)),
              GpuParticleSpawnShape::Point);
    EXPECT_EQ(DecodeGpuParticleShape(EncodeGpuParticleShape(GpuParticleSpawnShape::Sphere)),
              GpuParticleSpawnShape::Sphere);
    EXPECT_EQ(DecodeGpuParticleShape(EncodeGpuParticleShape(GpuParticleSpawnShape::Cone)),
              GpuParticleSpawnShape::Cone);
    EXPECT_EQ(DecodeGpuParticleShape(EncodeGpuParticleShape(GpuParticleSpawnShape::Box)),
              GpuParticleSpawnShape::Box);
}

TEST(ParticleGpuSimulatorTests, ValidatesEmitterAndSimulationParameters)
{
    GpuParticleEmitterDesc emitter{};
    emitter.PositionShape.w = EncodeGpuParticleShape(GpuParticleSpawnShape::Cone);
    EXPECT_TRUE(ValidateEmitterDesc(emitter).Ok);

    GpuParticleEmitterDesc badShape = emitter;
    badShape.PositionShape.w = EncodeGpuParticleShape(static_cast<GpuParticleSpawnShape>(99u));
    EXPECT_FALSE(ValidateEmitterDesc(badShape).Ok);

    GpuParticleEmitterDesc badNan = emitter;
    badNan.PositionShape.x = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(ValidateEmitterDesc(badNan).Ok);

    GpuParticleEmitterDesc badSpeed = emitter;
    badSpeed.DirectionSpeed.w = -1.0f;
    EXPECT_FALSE(ValidateEmitterDesc(badSpeed).Ok);

    GpuParticleEmitterDesc badJitter = emitter;
    badJitter.ShapeParams.w = 1.5f;
    EXPECT_FALSE(ValidateEmitterDesc(badJitter).Ok);

    GpuParticleEmitterDesc badLife = emitter;
    badLife.LifetimeSize.x = 2.0f;
    badLife.LifetimeSize.y = 1.0f;
    EXPECT_FALSE(ValidateEmitterDesc(badLife).Ok);

    GpuParticleEmitterDesc badRestitution = emitter;
    badRestitution.PhysicsParams.y = 1.2f;
    EXPECT_FALSE(ValidateEmitterDesc(badRestitution).Ok);

    GpuParticleEmitterDesc badFlags = emitter;
    badFlags.EmitControl[3] = 1u << 30u;
    EXPECT_FALSE(ValidateEmitterDesc(badFlags).Ok);

    GpuParticleSimParams params{};
    EXPECT_TRUE(ValidateSimParams(params).Ok);

    GpuParticleSimParams badDt = params;
    badDt.GravityDt.w = -0.01f;
    EXPECT_FALSE(ValidateSimParams(badDt).Ok);

    GpuParticleSimParams badCurl = params;
    badCurl.CurlParams.y = 0.0f;
    EXPECT_FALSE(ValidateSimParams(badCurl).Ok);

    GpuParticleSimParams badPlane = params;
    badPlane.GroundPlane = {0.0f, 0.0f, 0.0f, 0.0f};
    badPlane.DispatchParams[3] = kGpuSimFlagGroundBounce;
    EXPECT_FALSE(ValidateSimParams(badPlane).Ok);

    GpuParticleSimParams badRibbon = params;
    badRibbon.RibbonAndViewport.w = 1.0f;
    EXPECT_FALSE(ValidateSimParams(badRibbon).Ok);

    GpuParticleSimParams badSimFlags = params;
    badSimFlags.DispatchParams[3] = 1u << 29u;
    EXPECT_FALSE(ValidateSimParams(badSimFlags).Ok);
}

TEST(ParticleGpuSimulatorTests, FreeListAccountingPreservesCapacityWithoutUnderflow)
{
    GpuFreeListAccounting state{};
    state.Reset(100u);
    ASSERT_TRUE(state.IsInvariantValid());
    EXPECT_EQ(state.DeadCount, 100u);
    EXPECT_EQ(state.PrevAliveCount, 0u);

    uint32_t emitted = 0u;
    uint32_t survivors = 0u;
    ASSERT_TRUE(StepFreeListAccounting(state, 60u, 15u, emitted, survivors));
    EXPECT_EQ(emitted, 60u);
    EXPECT_EQ(survivors, 45u);
    EXPECT_EQ(state.DeadCount, 55u);
    EXPECT_TRUE(state.IsInvariantValid());

    // Requesting more than DeadCount clamps safely without underflowing uint32_t.
    ASSERT_TRUE(StepFreeListAccounting(state, 80u, 20u, emitted, survivors));
    EXPECT_EQ(emitted, 55u);
    EXPECT_EQ(survivors, 80u);
    EXPECT_EQ(state.DeadCount, 20u);
    EXPECT_TRUE(state.IsInvariantValid());

    // Killing every live particle returns the entire pool to the dead free-list.
    ASSERT_TRUE(StepFreeListAccounting(state, 0u, 80u, emitted, survivors));
    EXPECT_EQ(emitted, 0u);
    EXPECT_EQ(survivors, 0u);
    EXPECT_EQ(state.DeadCount, 100u);
    EXPECT_TRUE(state.IsInvariantValid());

    // Killing more than alive + emitted fails without mutating accounting state.
    const GpuFreeListAccounting snapshot = state;
    EXPECT_FALSE(StepFreeListAccounting(state, 10u, 11u, emitted, survivors));
    EXPECT_EQ(state.DeadCount, snapshot.DeadCount);
    EXPECT_EQ(state.PrevAliveCount, snapshot.PrevAliveCount);
}

TEST(ParticleGpuSimulatorTests, NullDeviceFallsBackSafely)
{
    GpuParticleSimulator simulator;
    EXPECT_FALSE(simulator.IsGpuSupported());
    EXPECT_FALSE(simulator.Initialize(nullptr));
    EXPECT_FALSE(simulator.IsGpuSupported());
    simulator.Shutdown();
    EXPECT_FALSE(simulator.IsGpuSupported());
}

TEST(ParticleGpuSimulatorTests, EmitSimulateRibbonCompactAndGroundKillReadback)
{
    ScopedShaderResolver resolver;
    auto device = CreateHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No headless Vulkan GPU device available in this environment.";

    constexpr uint32_t kCapacity = 256u;
    constexpr uint32_t kEmitCount = 64u;

    GpuParticleSimulatorDesc simDesc{};
    simDesc.Capacity = kCapacity;
    simDesc.MaxEmitters = 4u;
    simDesc.EnableRibbons = true;
    simDesc.EnableSortBuffers = true;

    GpuParticleSimulator simulator;
    if (!simulator.Initialize(device.get(), simDesc))
        GTEST_SKIP() << "Compiled particle_gpu_*.shaderpkg packages are not staged yet.";

    ASSERT_TRUE(simulator.IsGpuSupported());

    GpuParticleEmitterDesc emitter{};
    emitter.PositionShape = {0.0f, 3.0f, 0.0f, EncodeGpuParticleShape(GpuParticleSpawnShape::Sphere)};
    emitter.DirectionSpeed = {0.0f, 1.0f, 0.0f, 2.0f};
    emitter.ShapeParams = {0.5f, 0.0f, 0.0f, 0.25f};
    emitter.StartColor = {1.0f, 0.5f, 0.2f, 1.0f};
    emitter.EndColor = {0.2f, 0.4f, 1.0f, 0.0f};
    emitter.LifetimeSize = {2.0f, 3.0f, 0.4f, 0.1f};
    emitter.PhysicsParams = {0.1f, 0.6f, 0.5f, 0.0f};
    emitter.EmitControl = {kEmitCount, 1337u, 1u, kGpuEmitterFlagRibbon};

    GpuParticleSimParams params{};
    params.GravityDt = {0.0f, -9.81f, 0.0f, 1.0f / 60.0f};
    params.CurlParams = {1.5f, 0.75f, 0.0f, 1.0f};
    params.GroundPlane = {0.0f, 1.0f, 0.0f, 0.0f};
    params.CameraPosWS = {0.0f, 3.0f, -8.0f, 0.01f};
    params.DispatchParams[3] = kGpuSimFlagGroundBounce | kGpuSimFlagSortEnabled;

    auto cmd = device->CreateCommandList(Rendering::IDevice::QueueType::Graphics);
    ASSERT_NE(cmd, nullptr);

    // Frame 0: emit 64 particles and simulate one step.
    cmd->Begin();
    simulator.RecordFrame(*cmd, {std::span{&emitter, 1u}, params, {}, true});
    cmd->End();
    ASSERT_TRUE(device->QueueSubmit(Rendering::IDevice::QueueType::Graphics, {cmd.get()}, {}, {}));
    device->WaitForIdle();

    GpuParticleCounters counters{};
    GpuParticleDrawIndirect indirect{};
    ASSERT_TRUE(ReadBackStruct(*device, simulator.CounterBuffer(), Rendering::ResourceState::UnorderedAccess, counters));
    ASSERT_TRUE(ReadBackStruct(*device, simulator.IndirectBuffer(), Rendering::ResourceState::IndirectArgs, indirect));

    EXPECT_EQ(counters.EmittedThisFrame, kEmitCount);
    EXPECT_EQ(counters.KilledThisFrame, 0u);
    EXPECT_EQ(counters.AliveCount, kEmitCount);
    EXPECT_EQ(counters.DeadCount, kCapacity - kEmitCount);
    EXPECT_EQ(counters.AliveCount + counters.DeadCount, kCapacity);
    EXPECT_EQ(counters.SortCount, kEmitCount);
    EXPECT_EQ(indirect.InstanceCount, kEmitCount);
    EXPECT_EQ(indirect.IndexedInstanceCount, kEmitCount);
    if (simulator.IsRibbonSupported())
    {
        EXPECT_EQ(counters.RibbonVertexCount, kEmitCount * 6u);
        EXPECT_EQ(indirect.RibbonVertexCount, kEmitCount * 6u);
        EXPECT_EQ(indirect.RibbonInstanceCount, 1u);
    }

    // Frame 1: kill all particles via an elevated ground-kill plane.
    params.GroundPlane = {0.0f, -1.0f, 0.0f, -100.0f};
    params.DispatchParams[3] = kGpuSimFlagGroundKill | kGpuSimFlagSortEnabled;
    cmd->Begin();
    simulator.RecordFrame(*cmd, {{}, params, {}, true});
    cmd->End();
    ASSERT_TRUE(device->QueueSubmit(Rendering::IDevice::QueueType::Graphics, {cmd.get()}, {}, {}));
    device->WaitForIdle();

    ASSERT_TRUE(ReadBackStruct(*device, simulator.CounterBuffer(), Rendering::ResourceState::UnorderedAccess, counters));
    ASSERT_TRUE(ReadBackStruct(*device, simulator.IndirectBuffer(), Rendering::ResourceState::IndirectArgs, indirect));

    EXPECT_EQ(counters.EmittedThisFrame, 0u);
    EXPECT_EQ(counters.KilledThisFrame, kEmitCount);
    EXPECT_EQ(counters.AliveCount, 0u);
    EXPECT_EQ(counters.DeadCount, kCapacity);
    EXPECT_EQ(indirect.InstanceCount, 0u);
    EXPECT_EQ(indirect.IndexedInstanceCount, 0u);

    simulator.Shutdown();
}

} // namespace
} // namespace GameEngine::Particles
