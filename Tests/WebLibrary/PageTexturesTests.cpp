// The web library's page textures on the desktop: a render target's texture exists before a frame writes it,
// and a resize the device refuses leaves no handle that names the freed texture.

#include "PageTextures.h"

#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/RenderTargetTextures.h"
#include "Rendering/Core/Device.h"
#include "SharedHeadlessDevice.h"

#include <gtest/gtest.h>
#include <string>

namespace
{
using namespace GameEngine;
using namespace GameEngine::WebLibrary;
using Engine::Renderer::RenderServices;
using Engine::Renderer::RenderTargetTextures;
using Engine::Renderer::RenderTargetTextureHandle;

// A PageTextures over the shared headless device, with its render targets.
struct PageTexturesScene
{
    std::unique_ptr<RenderServices> Services;
    std::unique_ptr<RenderTargetTextures> Targets;
    PageTextures Textures;

    bool Up(std::string& reason)
    {
        Rendering::IDevice* device = SharedHeadlessDevice();
        if (!device)
        {
            reason = "No Vulkan device available";
            return false;
        }
        Services = std::make_unique<RenderServices>();
        if (!Services->Initialize(device))
        {
            reason = "RenderServices did not initialize";
            return false;
        }
        Targets = std::make_unique<RenderTargetTextures>(*Services);
        return true;
    }

    ~PageTexturesScene()
    {
        Targets.reset();
        if (Services)
            Services->Shutdown();
        Services.reset();
    }
};

PageTextureDesc TargetDesc(uint32_t width, uint32_t height)
{
    PageTextureDesc desc{};
    desc.Width = width;
    desc.Height = height;
    desc.Usage = static_cast<uint32_t>(PageTextureUsage::Color);
    desc.Format = static_cast<uint32_t>(PageTextureFormat::Rgba8);
    return desc;
}
} // namespace

TEST(PageTexturesTests, ARefusedResizeLeavesNoDanglingHandle)
{
    PageTexturesScene scene;
    std::string reason;
    if (!scene.Up(reason))
        GTEST_SKIP() << reason;

    const uint32_t handle = scene.Textures.CreateRenderTarget(
        scene.Services.get(), scene.Targets.get(), TargetDesc(64, 64), "ge_render_target_create");
    ASSERT_NE(handle, 0u);
    ASSERT_TRUE(scene.Textures.GpuTexture(handle, "ge_render_target_get").IsValid())
        << "a render target's texture exists before a frame writes it";

    // The device refuses the size: Realize frees the old texture and makes nothing.
    const uint32_t refused = scene.Services->GetDevice()->GetCapabilities().maxTextureDimension2D + 1u;
    EXPECT_FALSE(scene.Textures.ResizeRenderTarget(
                     scene.Services.get(), scene.Targets.get(), handle, refused, 64, "ge_render_target_resize"))
        << "the refused size leaves the handle without a texture";
    EXPECT_FALSE(scene.Textures.GpuTexture(handle, "ge_render_target_get").IsValid())
        << "no handle names the freed texture";
    EXPECT_EQ(scene.Targets->Width(scene.Textures.RenderTarget(handle, "ge_render_target_get")), 0u)
        << "the render target holds no texture at the refused size";

    // A size the device accepts makes a new texture and republishes the handle.
    ASSERT_TRUE(scene.Textures.ResizeRenderTarget(
        scene.Services.get(), scene.Targets.get(), handle, 32, 32, "ge_render_target_resize"));
    EXPECT_TRUE(scene.Textures.GpuTexture(handle, "ge_render_target_get").IsValid());
}