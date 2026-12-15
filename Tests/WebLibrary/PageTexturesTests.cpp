// The web library's page textures on the desktop: a render target's texture exists before a frame writes it,
// and a resize the device refuses leaves no handle that names the freed texture.

#include "Engine/PageResources/PageTextures.h"

#include "Engine/PageResources/PageRenderResources.h"
#include "Engine/Rendering/TextureService.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/RenderTargetTextures.h"
#include "Rendering/Core/Device.h"
#include "SharedHeadlessDevice.h"

#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace
{
using namespace GameEngine;
using namespace GameEngine::PageResources;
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

// The revision a handle's GUID has published, 0 when nothing published one.
uint64 PublishedRevision(PageTexturesScene& scene, uint32_t handle)
{
    const std::optional<Engine::Renderer::TextureService::ExternalTextureState> state =
        scene.Services->Textures().FindExternalTexture(PageResourceGuid(PageHandleSpace::Texture, handle));
    return state ? state->Revision : 0u;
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

// A mip-less texture written in place by ge_texture_update publishes again: its GUID takes the next revision, so a
// Skybox that names it rebakes. A texture with mips is replaced; the in-place path is the one that must republish.
TEST(PageTexturesTests, AnInPlaceUpdateRepublishesTheTexture)
{
    PageTexturesScene scene;
    std::string reason;
    if (!scene.Up(reason))
        GTEST_SKIP() << reason;
    PageTextureDesc desc = TargetDesc(8, 8);
    desc.Mips = 0;
    const std::vector<uint8_t> pixels(8 * 8 * 4, 0);
    const uint32_t handle = scene.Textures.Create(scene.Services.get(), desc, pixels.data(),
                                                  static_cast<uint32_t>(pixels.size()), "ge_texture_create");
    ASSERT_NE(handle, 0u);
    const uint64 before = PublishedRevision(scene, handle);
    ASSERT_GT(before, 0u) << "ge_texture_create did not publish the texture";
    bool replaced = true;
    ASSERT_TRUE(scene.Textures.Update(scene.Services.get(), handle, pixels.data(),
                                      static_cast<uint32_t>(pixels.size()), "ge_texture_update", replaced));
    EXPECT_FALSE(replaced) << "a mip-less texture is written in place, not replaced";
    EXPECT_EQ(PublishedRevision(scene, handle), before + 1u) << "the in-place update republished the texture";
}
