// The shared depth shader needs buffer device addresses. A device without them loads no shared depth
// variant, so its depth passes take the per-material variants and nothing warns about a missing shader.

#include <gtest/gtest.h>

#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/PipelineVariantCache.h"
#include "Engine/Rendering/RenderServices.h"
#include "Rendering/Core/Device.h"

#include "ScopedEnvVar.h"
#include "ScopedShaderProfile.h"
#include "TestDeviceHelper.h"

using namespace GameEngine;
using namespace GameEngine::Engine::Renderer;

TEST(SharedDepthCapability, ADeviceWithoutBufferDeviceAddressesLoadsNoSharedDepthShader)
{
    const TestSupport::ScopedEnvVar forceCompat("GE_FORCE_COMPAT", "1");
    // RenderServices::Initialize sets the process-wide shader profile from its device.
    const TestSupport::ScopedShaderProfile restoreProfile(TestSupport::ShaderProfile::Compat);
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No GPU device available";
    ASSERT_FALSE(device->GetCapabilities().supportsBufferDeviceAddress)
        << "GE_FORCE_COMPAT=1 did not clear buffer device addresses";
    RenderServices rs;
    ASSERT_TRUE(rs.Initialize(device.get()));

    rs.Materials().Variants().PreloadSharedDepthShaders();

    EXPECT_EQ(rs.Materials().Variants().SharedDepthCount(), 0u);
}
