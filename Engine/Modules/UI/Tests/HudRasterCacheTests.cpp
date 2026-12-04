// The HUD raster cache on a real device: a HUD drawn with RGLoadOp::Load over
// a scene, rendered directly and through the cache, read back and compared.
// Frames share one set of pools, so the cache texture persists between them.

#include <gtest/gtest.h>

#include "IsolatedUIFixture.h"
#include "RGPassQuery.h"

#include "Mathematics/HalfFloat.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/PassPhase.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGResourcePool.h"
#include "Rendering/Core/RenderGraph/RGTransientPool.h"
#include "Rendering/Core/RenderGraph/RGUploadRing.h"
#include "UI/Controls/Label.h"
#include "UI/UIManager.h"
#include "UI/UITargetSpace.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Rendering;
using GameEngine::UITesting::IsolatedUIFixture;
namespace RGQuery = GameEngine::Testing::RGQuery;

namespace
{

// IsolatedUIFixture's viewport at content scale 1, so layout px are target px.
constexpr uint32_t kTargetW = 800;
constexpr uint32_t kTargetH = 600;
constexpr float kFrameSeconds = 0.016f;

// A HUD of the usual kind: a translucent rounded panel and text with an
// outline and a shadow over a scene. The digits label primes every glyph a
// counter can show, so a counter change uploads no new atlas page.
constexpr char kHudXml[] = R"(<uielement id="root">
  <uielement id="panel">
    <label id="score" text="12"/>
    <label id="digits" text="0123456789"/>
  </uielement>
</uielement>)";

constexpr char kHudCss[] = R"(
#root { width: 800px; height: 600px; }
#panel { position: absolute; left: 40px; top: 30px; width: 260px; height: 90px; border-radius: 12px; background-color: rgba(10, 20, 30, 0.55); flex-direction: column; }
#score { font-family: Roboto; font-size: 32px; color: #eee1b1; text-outline: 1px #172418; text-shadow: 0px 2px 1px #000000b3; }
#digits { font-family: Roboto; font-size: 16px; color: rgba(255, 255, 255, 0.7); }
)";

struct HudFrame
{
    std::vector<uint8_t> Pixels;
    bool UiPass = false;
    bool PartialPass = false;
    bool CompositePass = false;
};

// Owns the pools for a run of frames, like a host's frame loop.
class HudFrameLoop
{
  public:
    explicit HudFrameLoop(IDevice* device)
        : m_Device(device), m_Persistent(device), m_Transient(device), m_Ring(device, 2, 262144)
    {
    }

    HudFrame Render(UIManager& ui, TextureFormat format, UI::UITargetSpace space,
                    RenderGraph::RGLoadOp loadOp = RenderGraph::RGLoadOp::Load)
    {
        HudFrame result;
        const size_t bytes = static_cast<size_t>(kTargetW) * kTargetH * BytesPerPixel(format);
        const BufferHandle readback = m_Device->CreateReadbackBuffer(bytes, "HudRasterCacheTests.Readback");
        if (!readback.IsValid())
            return result;

        ui.Update(kFrameSeconds, /*interactive=*/false);
        RenderGraph::RGFrame frame(m_Device, &m_Persistent, &m_Transient, &m_Ring);
        frame.BeginFrame(++m_FrameIndex);
        TextureDesc desc{};
        desc.width = kTargetW;
        desc.height = kTargetH;
        desc.mipLevels = 1;
        desc.arrayLayers = 1;
        desc.sampleCount = 1;
        desc.format = static_cast<uint32_t>(format);
        desc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget) |
                     static_cast<uint32_t>(TextureUsage::ShaderResource) |
                     static_cast<uint32_t>(TextureUsage::TransferSrc);
        desc.debugName = "HudRasterCacheTests.Target";
        const RenderGraph::RGTexture target = frame.CreateTexture("HudRasterCacheTests.Target", desc);

        // The scene: a colour no HUD pixel has, so a missing or extra blend shows.
        frame.AddPass(
            "HudRasterCacheTests.Scene", PassPhase::kWorldRender,
            [target](RenderGraph::RGPassBuilder& p)
            {
                RenderGraph::RGAttachmentOps ops{};
                ops.Load = RenderGraph::RGLoadOp::Clear;
                ops.Clear.Color[0] = 0.21f;
                ops.Clear.Color[1] = 0.47f;
                ops.Clear.Color[2] = 0.68f;
                ops.Clear.Color[3] = 1.0f;
                p.AttachColor(0, target, ops);
            },
            [](RenderGraph::RGContext&) {});
        if (!ui.RenderRG(frame, target, space, loadOp))
        {
            m_Device->DestroyBuffer(readback);
            return result;
        }
        frame.AddPass(
            "HudRasterCacheTests.Copy", PassPhase::kFinalize,
            [target](RenderGraph::RGPassBuilder& p)
            {
                p.Read(target, RenderGraph::RGTextureRead::CopySrc);
                p.PreventCulling();
            },
            [target, readback](RenderGraph::RGContext& ctx)
            {
                ctx.Cmd->CopyTextureSubresourceToBuffer(ctx.GetTexture(target), 0, 0, readback, kTargetW,
                                                        kTargetH);
            });

        const RenderGraph::RGGraph& graph = frame.Graph();
        result.UiPass = RGQuery::CountDeclared(graph, RGQuery::Exact{"UI Overlay"}) > 0;
        result.PartialPass = RGQuery::CountDeclared(graph, RGQuery::Exact{"UI Overlay partial"}) > 0;
        result.CompositePass = RGQuery::CountDeclared(graph, RGQuery::Exact{"UI Overlay raster composite"}) > 0;

        frame.Execute();
        m_Device->WaitForIdle();
        if (const void* mapped = m_Device->MapBuffer(readback))
        {
            const auto* begin = static_cast<const uint8_t*>(mapped);
            result.Pixels.assign(begin, begin + bytes);
            m_Device->UnmapBuffer(readback);
        }
        m_Device->DestroyBuffer(readback);
        return result;
    }

  private:
    IDevice* m_Device;
    RenderGraph::RGResourcePool m_Persistent;
    RenderGraph::RGTransientPool m_Transient;
    RenderGraph::RGUploadRing m_Ring;
    uint64_t m_FrameIndex = 0;
};

// Channel difference between two readbacks, in units of the format's 8-bit
// step: raw bytes for 8-bit formats, value * 255 for half floats.
struct PixelDiff
{
    double MaxSteps = 0.0;
    size_t DifferingPixels = 0;
};

PixelDiff Compare(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, TextureFormat format)
{
    PixelDiff diff;
    const size_t pixels = static_cast<size_t>(kTargetW) * kTargetH;
    const bool half = format == TextureFormat::R16G16B16A16_FLOAT;
    for (size_t i = 0; i < pixels; ++i)
    {
        double worst = 0.0;
        for (size_t c = 0; c < 4; ++c)
        {
            if (half)
            {
                uint16_t ha = 0;
                uint16_t hb = 0;
                std::memcpy(&ha, &a[(i * 4 + c) * 2], 2);
                std::memcpy(&hb, &b[(i * 4 + c) * 2], 2);
                worst = std::max(worst, 255.0 * std::fabs(static_cast<double>(Mathematics::HalfToFloat(ha)) -
                                                          Mathematics::HalfToFloat(hb)));
            }
            else
            {
                worst = std::max(worst, std::fabs(static_cast<double>(a[i * 4 + c]) - b[i * 4 + c]));
            }
        }
        diff.MaxSteps = std::max(diff.MaxSteps, worst);
        diff.DifferingPixels += worst > 0.0 ? 1u : 0u;
    }
    return diff;
}

bool BuildOrSkip(IsolatedUIFixture& fx, std::string& why)
{
    const bool built = fx.Build(1.0f, kHudXml, kHudCss);
    if (!fx.DeviceAvailable())
    {
        why = "No Vulkan device available";
        return false;
    }
    EXPECT_TRUE(built) << fx.Diagnostic();
    if (built && fx.ResolvedFontFamily("score").find("Roboto") == std::string::npos)
    {
        why = "Roboto is not staged";
        return false;
    }
    return built;
}

struct TargetCase
{
    TextureFormat Format;
    UI::UITargetSpace Space;
    const char* Name;
};

// Every format the cache takes, in the blend space a host declares for it.
const TargetCase kTargetCases[] = {
    {TextureFormat::R16G16B16A16_FLOAT, UI::UITargetSpace::EncodedSrgb(), "RGBA16F encoded"},
    {TextureFormat::R16G16B16A16_FLOAT, UI::UITargetSpace::LinearSdr(), "RGBA16F linear"},
    {TextureFormat::RGBA8_SRGB, UI::UITargetSpace::LinearSdr(), "RGBA8 sRGB"},
    {TextureFormat::BGRA8_SRGB, UI::UITargetSpace::LinearSdr(), "BGRA8 sRGB"},
    {TextureFormat::RGBA8_UNORM, UI::UITargetSpace::EncodedSrgb(), "RGBA8 UNORM encoded"},
    {TextureFormat::BGRA8_UNORM, UI::UITargetSpace::EncodedSrgb(), "BGRA8 UNORM encoded"},
};

// The composite rounds the cache's premultiplied colour and alpha once more
// than a direct draw does, at translucent pixels only. Pre-registered bound:
// one 8-bit step, for half floats and 8-bit formats alike.
constexpr double kMaxCompositeRoundingSteps = 1.0;

void SetScore(IsolatedUIFixture& fx, const char* text)
{
    auto* score = dynamic_cast<Label*>(fx.Element("score"));
    ASSERT_NE(score, nullptr);
    score->SetText(text);
}

} // namespace

TEST(HudRasterCache, CachedHudMatchesTheDirectDrawAndHitsDrawNoUi)
{
    IsolatedUIFixture fx;
    std::string why;
    if (!BuildOrSkip(fx, why))
    {
        if (!why.empty())
            GTEST_SKIP() << why;
        return;
    }
    UIManager& ui = fx.Manager();
    HudFrameLoop loop(ui.GetDevice());

    for (const TargetCase& target : kTargetCases)
    {
        SCOPED_TRACE(target.Name);
        ui.SetHudRasterCacheEnabled(false);
        const HudFrame direct = loop.Render(ui, target.Format, target.Space);
        ASSERT_FALSE(direct.Pixels.empty());
        EXPECT_TRUE(direct.UiPass);
        EXPECT_FALSE(direct.CompositePass);

        ui.SetHudRasterCacheEnabled(true);
        const HudFrame fill = loop.Render(ui, target.Format, target.Space);
        ASSERT_FALSE(fill.Pixels.empty());
        EXPECT_TRUE(fill.UiPass) << "the first cached frame fills the cache";
        EXPECT_TRUE(fill.CompositePass);

        const HudFrame hit = loop.Render(ui, target.Format, target.Space);
        ASSERT_FALSE(hit.Pixels.empty());
        EXPECT_FALSE(hit.UiPass) << "an unchanged HUD draws no UI";
        EXPECT_FALSE(hit.PartialPass);
        EXPECT_TRUE(hit.CompositePass);
        EXPECT_EQ(hit.Pixels, fill.Pixels) << "a hit composites the same texture";

        const PixelDiff diff = Compare(direct.Pixels, fill.Pixels, target.Format);
        // Recorded in the result XML: how far the composite's rounding moved.
        RecordProperty(std::string(target.Name) + " differing pixels", std::to_string(diff.DifferingPixels));
        RecordProperty(std::string(target.Name) + " max steps", std::to_string(diff.MaxSteps));
        EXPECT_LE(diff.MaxSteps, kMaxCompositeRoundingSteps);
    }
}

TEST(HudRasterCache, CounterChangeReRastersPartiallyAndMatchesAFullReRaster)
{
    IsolatedUIFixture fx;
    std::string why;
    if (!BuildOrSkip(fx, why))
    {
        if (!why.empty())
            GTEST_SKIP() << why;
        return;
    }
    UIManager& ui = fx.Manager();
    HudFrameLoop loop(ui.GetDevice());

    const TargetCase partialCases[] = {kTargetCases[0], kTargetCases[2]};
    for (const TargetCase& target : partialCases)
    {
        SCOPED_TRACE(target.Name);
        SetScore(fx, "12");
        ui.SetHudRasterCacheEnabled(false);
        ui.SetHudRasterCacheEnabled(true);
        ASSERT_FALSE(loop.Render(ui, target.Format, target.Space).Pixels.empty());
        ASSERT_FALSE(loop.Render(ui, target.Format, target.Space).Pixels.empty());

        SetScore(fx, "13");
        const HudFrame partial = loop.Render(ui, target.Format, target.Space);
        ASSERT_FALSE(partial.Pixels.empty());
        EXPECT_TRUE(partial.PartialPass) << "one changed digit re-rasters only its rects";
        EXPECT_FALSE(partial.UiPass);

        // A new cache starts empty and fills in full.
        ui.SetHudRasterCacheEnabled(false);
        ui.SetHudRasterCacheEnabled(true);
        const HudFrame full = loop.Render(ui, target.Format, target.Space);
        ASSERT_FALSE(full.Pixels.empty());
        EXPECT_TRUE(full.UiPass);
        EXPECT_FALSE(full.PartialPass);
        EXPECT_EQ(partial.Pixels, full.Pixels) << "a partial fill equals a full fill bit for bit";

        ui.SetHudRasterCacheEnabled(false);
        const HudFrame direct = loop.Render(ui, target.Format, target.Space);
        EXPECT_LE(Compare(direct.Pixels, partial.Pixels, target.Format).MaxSteps, kMaxCompositeRoundingSteps);
    }
}

TEST(HudRasterCache, TargetsTheCacheCannotMirrorDrawDirectly)
{
    IsolatedUIFixture fx;
    std::string why;
    if (!BuildOrSkip(fx, why))
    {
        if (!why.empty())
            GTEST_SKIP() << why;
        return;
    }
    UIManager& ui = fx.Manager();
    ui.SetHudRasterCacheEnabled(true);
    HudFrameLoop loop(ui.GetDevice());

    struct Fallback
    {
        TextureFormat Format;
        UI::UITargetSpace Space;
        RenderGraph::RGLoadOp Load;
        const char* Name;
    };
    const Fallback fallbacks[] = {
        {TextureFormat::R32G32B32A32_FLOAT, UI::UITargetSpace::LinearSdr(), RenderGraph::RGLoadOp::Load,
         "format outside the list"},
        {TextureFormat::R16G16B16A16_FLOAT, UI::UITargetSpace::HdrPq(), RenderGraph::RGLoadOp::Load,
         "HDR output"},
        {TextureFormat::R16G16B16A16_FLOAT, UI::UITargetSpace::EncodedSrgb(), RenderGraph::RGLoadOp::Clear,
         "the UI owns the target"},
    };
    for (const Fallback& fallback : fallbacks)
    {
        SCOPED_TRACE(fallback.Name);
        for (int frame = 0; frame < 2; ++frame)
        {
            const HudFrame result = loop.Render(ui, fallback.Format, fallback.Space, fallback.Load);
            EXPECT_TRUE(result.UiPass) << "frame " << frame;
            EXPECT_FALSE(result.CompositePass) << "frame " << frame;
        }
    }
}
