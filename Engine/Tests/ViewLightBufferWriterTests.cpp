// The per-view light uniform buffer carries the wind clock that both the depth
// prepass and the colour vertex stage deform by (instance_io.glsl reads
// Light.uTimeParams.zw), and it is one slot of a per-frame ring. It therefore
// has exactly one writer, WriteViewLightBuffer, which runs inside an acquired
// frame. A second writer in the application update phase changed those bytes
// while a frame still in flight was reading them: the canopy collapsed for a
// frame, or one mesh drew at two wind offsets at once.
//
// BeginWorldDrawFrame is that update-phase caller. This pins that it leaves the
// buffer alone.

#include <gtest/gtest.h>

#include "Engine/Rendering/RenderServices.h"
#include "Rendering/Core/Device.h"
#include "TestDeviceHelper.h"

#include <cstddef>
#include <cstring>

using namespace GameEngine;
using GameEngine::Engine::Renderer::ForwardLightUBO;
using GameEngine::Engine::Renderer::RenderServices;

namespace
{
// A value no clock ever produces, so a surviving copy proves nobody wrote.
constexpr float kClockSentinel = -12345.0f;
} // namespace

TEST(ViewLightBufferWriter, BeginWorldDrawFrameDoesNotTouchThePerViewLightBuffer)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    RenderServices rs;
    ASSERT_TRUE(rs.Initialize(device.get()));

    const Rendering::ViewId viewId =
        rs.Views().AllocateView("LightBufferWriterTestView", Rendering::CameraId{});

    ASSERT_TRUE(device->BeginFrame());
    rs.WriteViewLightBuffer(viewId);

    const auto* perView = rs.Views().FindPerView(viewId);
    ASSERT_NE(perView, nullptr);
    const Rendering::BufferHandle lightBuffer = perView->CurrentLightBuffer();
    ASSERT_TRUE(lightBuffer.IsValid()) << "setup: the writer must have allocated this slot";

    const float sentinel[4] = {kClockSentinel, kClockSentinel, kClockSentinel, kClockSentinel};
    device->UpdateBuffer(lightBuffer, offsetof(ForwardLightUBO, uTimeParams), sizeof(sentinel),
                         sentinel);

    rs.BeginWorldDrawFrame();

    float readBack[4] = {};
    void* mapped = device->MapBuffer(lightBuffer);
    ASSERT_NE(mapped, nullptr);
    std::memcpy(readBack,
                static_cast<const char*>(mapped) + offsetof(ForwardLightUBO, uTimeParams),
                sizeof(readBack));
    device->UnmapBuffer(lightBuffer);

    for (int lane = 0; lane < 4; ++lane)
        EXPECT_FLOAT_EQ(readBack[lane], kClockSentinel)
            << "lane " << lane
            << " changed: BeginWorldDrawFrame wrote the per-view light buffer, which it reaches "
               "from the application update phase, before the frame that last bound this slot is "
               "fenced";

    rs.Shutdown();
    device->Shutdown();
}

TEST(ViewLightBufferWriter, MaterialCollectionOverrideReachesOnlyItsWorldsView)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    RenderServices services;
    ASSERT_TRUE(services.Initialize(device.get()));
    const auto wetView = services.Views().AllocateView("Wet", Rendering::CameraId{});
    const auto dryView = services.Views().AllocateView("Dry", Rendering::CameraId{});
    services.Views().SetViewWorldId(wetView, 1);
    services.Views().SetViewWorldId(dryView, 2);
    Rendering::MaterialCollectionOverrides overrides;
    const auto rain = Rendering::MaterialCollectionParameterId("Collection/Weather", "Rain", false);
    ASSERT_TRUE(overrides.Set(rain, {0.75f, 0, 0, 0}));
    services.SetWorldMaterialCollectionValues(1, overrides.GetUniforms());

    ASSERT_TRUE(device->BeginFrame());
    for (const auto view : {wetView, dryView})
    {
        services.WriteViewLightBuffer(view);
        const auto* perView = services.Views().FindPerView(view);
        ASSERT_NE(perView, nullptr);
        const auto buffer = perView->CurrentLightBuffer();
        auto* mapped = static_cast<const std::byte*>(device->MapBuffer(buffer));
        ASSERT_NE(mapped, nullptr);
        const size_t slot = rain % overrides.GetUniforms().size();
        Rendering::MaterialCollectionBucket bucket;
        std::memcpy(&bucket, mapped + offsetof(ForwardLightUBO, CollectionOverrides) + slot * sizeof(bucket),
                    sizeof(bucket));
        device->UnmapBuffer(buffer);
        EXPECT_EQ(bucket.Occupied, view == wetView ? 1u : 0u);
        EXPECT_FLOAT_EQ(bucket.Value.x, view == wetView ? 0.75f : 0.f);
    }
    services.Shutdown();
    device->Shutdown();
}

TEST(ViewLightBufferWriter, VegetationInteractionsFitUboAndIsolatePerWorld)
{
    static_assert(sizeof(ForwardLightUBO) <= 16384u);
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    RenderServices services;
    ASSERT_TRUE(services.Initialize(device.get()));
    const auto viewA = services.Views().AllocateView("VegA", Rendering::CameraId{});
    const auto viewB = services.Views().AllocateView("VegB", Rendering::CameraId{});
    services.Views().SetViewWorldId(viewA, 10);
    services.Views().SetViewWorldId(viewB, 20);

    std::vector<Rendering::VegetationInteractionVolumeGPU> volumes;
    for (uint32_t i = 0; i < Rendering::kMaxForwardVegetationInteractions + 8u; ++i)
    {
        Rendering::VegetationInteractionVolumeGPU v{};
        v.SegmentStartX = static_cast<float>(i);
        v.SegmentEndX = static_cast<float>(i);
        v.Radius = 1.25f;
        v.Strength = 0.8f;
        volumes.push_back(v);
    }
    services.SetWorldVegetationInteractions(10, volumes);

    ASSERT_TRUE(device->BeginFrame());
    for (const auto view : {viewA, viewB})
    {
        services.WriteViewLightBuffer(view);
        const auto* perView = services.Views().FindPerView(view);
        ASSERT_NE(perView, nullptr);
        const auto buffer = perView->CurrentLightBuffer();
        auto* mapped = static_cast<const std::byte*>(device->MapBuffer(buffer));
        ASSERT_NE(mapped, nullptr);
        Rendering::VegetationInteractionBlockGPU block{};
        std::memcpy(&block, mapped + offsetof(ForwardLightUBO, VegetationInteractions), sizeof(block));
        device->UnmapBuffer(buffer);

        if (view == viewA)
        {
            EXPECT_FLOAT_EQ(block.Count[0], static_cast<float>(Rendering::kMaxForwardVegetationInteractions));
            EXPECT_FLOAT_EQ(block.Volumes[0].SegmentStartX, 0.0f);
            EXPECT_FLOAT_EQ(block.Volumes[Rendering::kMaxForwardVegetationInteractions - 1u].SegmentStartX,
                            static_cast<float>(Rendering::kMaxForwardVegetationInteractions - 1u));
        }
        else
        {
            EXPECT_FLOAT_EQ(block.Count[0], 0.0f);
            EXPECT_FLOAT_EQ(block.Volumes[0].Radius, 0.0f);
        }
    }
    services.Shutdown();
    device->Shutdown();
}
