#include <gtest/gtest.h>

#include "Rendering/Core/Device.h"
#include "Rendering/Core/DeviceFormatting.h"

#if RENDERING_HAS_VULKAN
#include "Source/Vulkan/VulkanDevice/VulkanSwapchainFormat.h"
#endif

#if defined(HAVE_GLFW)
#include <GLFW/glfw3.h>
#endif

using namespace GameEngine::Rendering;

// Window-target ownership of the HDR request.
//
// Creating a window target clears only HdrOutputState::activeMode, so the new
// target is born holding the enabled/requestedMode/bitDepth/staticMetadata of
// whichever target was active at the time. Multi-window hosts must therefore
// evaluate a new window's own display at birth (the editor does this from
// HdrOutputController::OnWindowCreated) — nothing in the device does it for
// them. These tests pin both halves of that contract: the inheritance that
// makes the birth-time evaluation necessary, and the per-target scoping that
// makes it safe to run on one window without disturbing its neighbours.
//
// The two request tests read the *request* rather than activeMode or the
// swapchain format: the request is recorded unconditionally, so they are
// meaningful on an agent whose surface exposes no HDR colour space.
//
// PerTargetSwapchainFormatSurvivesActivationSwitches is the exception and reads
// the format itself, because the format is what the rest of the frame consumes:
// the terminal encode sizes its dither and deband to
// EncodeDitherLsbForFormat(GetSwapchainTextureFormat()), which reads the ACTIVE
// target's format off the device. Two live windows on one device really do hold
// different formats — measured here as R16G16B16A16_FLOAT for the scRGB window
// against RGB10A2_UNORM for its SDR neighbour — because ChooseSwapSurfaceFormat
// picks from m_HdrState, and m_HdrState is per-target state that
// Capture/ApplyWindowTargetState swap in and out on every activation. Those two
// formats want a zero step and a 1/1023 step, so a format that does not follow
// the active target is the wrong quantizer for one of the two windows.

namespace
{
#if defined(HAVE_GLFW)
constexpr float kTargetAPaperWhiteNits = 240.0f;
constexpr float kTargetAMaxMasteringNits = 1200.0f;
constexpr float kTargetBPaperWhiteNits = 120.0f;
constexpr float kTargetBMaxMasteringNits = 600.0f;

HdrStaticMetadata MakeMetadata(float paperWhiteNits, float maxMasteringNits)
{
    HdrStaticMetadata metadata{};
    metadata.paperWhiteNits = paperWhiteNits;
    metadata.maxMasteringLuminance = maxMasteringNits;
    metadata.maxContentLightLevel = maxMasteringNits;
    return metadata;
}
#endif
} // namespace

TEST(WindowTargetHdrRequest, NewTargetInheritsRequestOfActiveTargetAndKeepsItsOwnAfterApply)
{
#if !defined(HAVE_GLFW)
    GTEST_SKIP() << "GLFW not available on this build agent";
#else
    if (glfwInit() != GLFW_TRUE)
        GTEST_SKIP() << "GLFW cannot start: this session has no display";
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    GLFWwindow* windowA = glfwCreateWindow(320, 200, "HdrRequestTargetA", nullptr, nullptr);
    GLFWwindow* windowB = glfwCreateWindow(256, 160, "HdrRequestTargetB", nullptr, nullptr);
    ASSERT_NE(windowA, nullptr);
    ASSERT_NE(windowB, nullptr);

    DeviceDesc desc{};
    desc.preferredAPI = GraphicsAPI::Vulkan;
    auto dev = DeviceFactory::CreateDevice(desc);
    if (!dev || !dev->Initialize(desc))
    {
        glfwDestroyWindow(windowB);
        glfwDestroyWindow(windowA);
        glfwTerminate();
        GTEST_SKIP() << "No Vulkan device available on this agent";
    }

    WindowTargetHandle targetA{};
    ASSERT_TRUE(dev->CreateAndActivateWindowTarget(windowA, 320, 200, &targetA));

    const HdrStaticMetadata metadataA = MakeMetadata(kTargetAPaperWhiteNits, kTargetAMaxMasteringNits);
    ASSERT_TRUE(dev->SetHdrOutputMode(HdrOutputMode::HDR10_PQ, &metadataA, HdrSwapchainBitDepth::Bit10));

    dev->SetHdrDisplayPeakNits(600.0f);
    EXPECT_FLOAT_EQ(GetHdrOutputPeakLuminanceNits(dev->GetHdrOutputState()), 600.0f);

    // Target B is created while A is active and is never told what to display.
    WindowTargetHandle targetB{};
    ASSERT_TRUE(dev->CreateAndActivateWindowTarget(windowB, 256, 160, &targetB));

    const HdrOutputState bornState = dev->GetHdrOutputState();
    EXPECT_TRUE(bornState.enabled);
    EXPECT_FLOAT_EQ(bornState.display.maxLuminance, 0.0f);
    dev->SetHdrDisplayPeakNits(450.0f);
    EXPECT_EQ(bornState.requestedMode, HdrOutputMode::HDR10_PQ);
    EXPECT_FLOAT_EQ(bornState.staticMetadata.paperWhiteNits, kTargetAPaperWhiteNits);
    EXPECT_FLOAT_EQ(bornState.staticMetadata.maxMasteringLuminance, kTargetAMaxMasteringNits);

    // B evaluates its own display and applies the result: B changes, A does not.
    const HdrStaticMetadata metadataB = MakeMetadata(kTargetBPaperWhiteNits, kTargetBMaxMasteringNits);
    ASSERT_TRUE(dev->SetHdrOutputMode(HdrOutputMode::HDR10_PQ, &metadataB, HdrSwapchainBitDepth::Bit10));

    const HdrOutputState appliedB = dev->GetHdrOutputState();
    EXPECT_FLOAT_EQ(appliedB.display.maxLuminance, 450.0f);
    EXPECT_FLOAT_EQ(appliedB.staticMetadata.paperWhiteNits, kTargetBPaperWhiteNits);
    EXPECT_FLOAT_EQ(appliedB.staticMetadata.maxMasteringLuminance, kTargetBMaxMasteringNits);

    ASSERT_TRUE(dev->SetActiveWindowTarget(targetA));
    const HdrOutputState stateA = dev->GetHdrOutputState();
    EXPECT_TRUE(stateA.enabled);
    EXPECT_FLOAT_EQ(stateA.display.maxLuminance, 600.0f);
    EXPECT_FLOAT_EQ(stateA.staticMetadata.paperWhiteNits, kTargetAPaperWhiteNits);
    EXPECT_FLOAT_EQ(stateA.staticMetadata.maxMasteringLuminance, kTargetAMaxMasteringNits);

    ASSERT_TRUE(dev->SetActiveWindowTarget(targetB));
    const HdrOutputState stateBAgain = dev->GetHdrOutputState();
    EXPECT_FLOAT_EQ(stateBAgain.display.maxLuminance, 450.0f);
    dev->SetHdrDisplayPeakNits(0.0f);
    EXPECT_FLOAT_EQ(GetHdrOutputPeakLuminanceNits(dev->GetHdrOutputState()), kTargetBMaxMasteringNits);
    EXPECT_FLOAT_EQ(stateBAgain.staticMetadata.paperWhiteNits, kTargetBPaperWhiteNits);
    EXPECT_FLOAT_EQ(stateBAgain.staticMetadata.maxMasteringLuminance, kTargetBMaxMasteringNits);

    EXPECT_TRUE(dev->DestroyWindowTarget(targetB));
    EXPECT_TRUE(dev->DestroyWindowTarget(targetA));
    dev.reset();

    glfwDestroyWindow(windowB);
    glfwDestroyWindow(windowA);
    glfwTerminate();
#endif
}

// The swapchain FORMAT is per-target state and must ride the same save/restore
// as the HDR request. Two windows are driven to different formats (A takes
// scRGB/Float16, B is put back to SDR) and then activated back and forth; each
// must report its own format every time it becomes active.
//
// Both halves of the mechanism are gated, and each was confirmed by deleting the
// line it guards and observing this test go red:
//   - CaptureWindowTargetState's `state.swapchainImageFormat = ...` — without it
//     a saved target restores VK_FORMAT_UNDEFINED, so B is born reporting
//     Unknown and A comes back Unknown. Caught with or without divergence.
//   - ApplyWindowTargetState's `m_SwapchainImageFormat = ...` — without it the
//     device keeps whichever format was created last, so switching back to A
//     reports B's. Caught only WITH divergence, which is why the test insists on
//     it rather than settling for equal formats.
//
// The lever this test uses to force divergence is the HDR request, which is the
// only per-window input to ChooseSwapSurfaceFormat a caller can move (the 10-bit
// and UNORM-SDR preferences are fixed for the device lifetime), so it needs a
// surface advertising an HDR colour space. Where that is absent the restore half
// cannot be exercised at all and the run reports SKIPPED rather than passing on
// assertions that could not discriminate — the capture-half assertions above the
// skip still run and still count.
TEST(WindowTargetHdrRequest, PerTargetSwapchainFormatSurvivesActivationSwitches)
{
#if !defined(HAVE_GLFW)
    GTEST_SKIP() << "GLFW not available on this build agent";
#else
    if (glfwInit() != GLFW_TRUE)
        GTEST_SKIP() << "GLFW cannot start: this session has no display";
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    GLFWwindow* windowA = glfwCreateWindow(320, 200, "SwapFormatTargetA", nullptr, nullptr);
    GLFWwindow* windowB = glfwCreateWindow(256, 160, "SwapFormatTargetB", nullptr, nullptr);
    ASSERT_NE(windowA, nullptr);
    ASSERT_NE(windowB, nullptr);

    DeviceDesc desc{};
    desc.preferredAPI = GraphicsAPI::Vulkan;
    auto dev = DeviceFactory::CreateDevice(desc);
    if (!dev || !dev->Initialize(desc))
    {
        glfwDestroyWindow(windowB);
        glfwDestroyWindow(windowA);
        glfwTerminate();
        GTEST_SKIP() << "No Vulkan device available on this agent";
    }

    WindowTargetHandle targetA{};
    ASSERT_TRUE(dev->CreateAndActivateWindowTarget(windowA, 320, 200, &targetA));

    // A real swapchain must describe itself: Unknown here would mean the whole
    // test is reading a null instrument, and every comparison below would hold
    // trivially.
    ASSERT_NE(dev->GetSwapchainTextureFormat(), TextureFormat::Unknown)
        << "window target A reports no swapchain format; nothing below can discriminate";

    // Drive A somewhere the SDR default does not go. Failure to apply is not a
    // test failure — it is an agent without the colour space — so it is folded
    // into the divergence check rather than asserted.
    dev->SetHdrOutputMode(HdrOutputMode::ScRGB, nullptr, HdrSwapchainBitDepth::Float16);
    const TextureFormat formatA = dev->GetSwapchainTextureFormat();

    // B is created while A is active, so it is born holding A's request and A's
    // format; putting it back to SDR gives it a format of its own.
    WindowTargetHandle targetB{};
    ASSERT_TRUE(dev->CreateAndActivateWindowTarget(windowB, 256, 160, &targetB));
    EXPECT_NE(dev->GetSwapchainTextureFormat(), TextureFormat::Unknown)
        << "target B reports no format at birth — the format was not carried through "
           "the capture/restore that CreateWindowTarget performs";

    ASSERT_TRUE(dev->SetHdrOutputMode(HdrOutputMode::Off, nullptr, HdrSwapchainBitDepth::Bit10));
    const TextureFormat formatB = dev->GetSwapchainTextureFormat();
    ASSERT_NE(formatB, TextureFormat::Unknown);

    const bool diverged = formatA != formatB;

    // Back to A. This is where a device that keeps one global format is caught:
    // the last swapchain built belongs to B.
    ASSERT_TRUE(dev->SetActiveWindowTarget(targetA));
    EXPECT_EQ(dev->GetSwapchainTextureFormat(), formatA)
        << "activating target A reported " << ToString(dev->GetSwapchainTextureFormat())
        << ", expected its own " << ToString(formatA);

    ASSERT_TRUE(dev->SetActiveWindowTarget(targetB));
    EXPECT_EQ(dev->GetSwapchainTextureFormat(), formatB)
        << "activating target B reported " << ToString(dev->GetSwapchainTextureFormat())
        << ", expected its own " << ToString(formatB);

    // A second round trip: the first switch away from a target is also the first
    // time its state is re-captured, so a capture that drops the format shows up
    // here even if the initial store happened to be correct.
    ASSERT_TRUE(dev->SetActiveWindowTarget(targetA));
    EXPECT_EQ(dev->GetSwapchainTextureFormat(), formatA);

    EXPECT_TRUE(dev->DestroyWindowTarget(targetB));
    EXPECT_TRUE(dev->DestroyWindowTarget(targetA));
    dev.reset();

    glfwDestroyWindow(windowB);
    glfwDestroyWindow(windowA);
    glfwTerminate();

    if (!diverged)
    {
        GTEST_SKIP() << "both window targets resolved to " << ToString(formatA)
                     << "; this agent cannot produce two different swapchain formats, so the "
                        "restore-side half of the contract went unexercised";
    }
#endif
}

TEST(WindowTargetHdrRequest, TargetBornWhileHdrOffStaysOff)
{
#if !defined(HAVE_GLFW)
    GTEST_SKIP() << "GLFW not available on this build agent";
#else
    if (glfwInit() != GLFW_TRUE)
        GTEST_SKIP() << "GLFW cannot start: this session has no display";
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    GLFWwindow* windowA = glfwCreateWindow(320, 200, "HdrOffTargetA", nullptr, nullptr);
    GLFWwindow* windowB = glfwCreateWindow(256, 160, "HdrOffTargetB", nullptr, nullptr);
    ASSERT_NE(windowA, nullptr);
    ASSERT_NE(windowB, nullptr);

    DeviceDesc desc{};
    desc.preferredAPI = GraphicsAPI::Vulkan;
    auto dev = DeviceFactory::CreateDevice(desc);
    if (!dev || !dev->Initialize(desc))
    {
        glfwDestroyWindow(windowB);
        glfwDestroyWindow(windowA);
        glfwTerminate();
        GTEST_SKIP() << "No Vulkan device available on this agent";
    }

    WindowTargetHandle targetA{};
    ASSERT_TRUE(dev->CreateAndActivateWindowTarget(windowA, 320, 200, &targetA));
    ASSERT_TRUE(dev->SetHdrOutputMode(HdrOutputMode::Off, nullptr, HdrSwapchainBitDepth::Bit10));

    WindowTargetHandle targetB{};
    ASSERT_TRUE(dev->CreateAndActivateWindowTarget(windowB, 256, 160, &targetB));

    // The single-display case the editor's birth-time evaluation must leave
    // alone: same request in, same request out, no swapchain churn earned.
    const HdrOutputState bornState = dev->GetHdrOutputState();
    EXPECT_FALSE(bornState.enabled);
    EXPECT_EQ(bornState.activeMode, HdrOutputMode::Off);

    EXPECT_TRUE(dev->DestroyWindowTarget(targetB));
    EXPECT_TRUE(dev->DestroyWindowTarget(targetA));
    dev.reset();

    glfwDestroyWindow(windowB);
    glfwDestroyWindow(windowA);
    glfwTerminate();
#endif
}

#if RENDERING_HAS_VULKAN
namespace
{

constexpr VkSurfaceFormatKHR kPq10{VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_COLOR_SPACE_HDR10_ST2084_EXT};
constexpr VkSurfaceFormatKHR kHlg16{VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_HDR10_HLG_EXT};
constexpr VkSurfaceFormatKHR kScRgb16{VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT};
constexpr VkSurfaceFormatKHR kSdr8{VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};

TEST(VulkanSwapchainFormat, AutoChoosesByPreferenceAndReportsTheNegotiatedDepth)
{
    HdrOutputState state{};
    state.enabled = true;
    state.requestedMode = HdrOutputMode::Auto;
    const VkSurfaceFormatKHR all[] = {kScRgb16, kHlg16, kPq10, kSdr8};
    EXPECT_EQ(SelectVulkanSurfaceFormat(all, state, false, false, false).colorSpace, kPq10.colorSpace);
    state.swapchainBitDepth = HdrSwapchainBitDepth::Float16;
    EXPECT_EQ(SelectVulkanSurfaceFormat(all, state, false, false, false).colorSpace, kScRgb16.colorSpace);
    const VkSurfaceFormatKHR limited[] = {kPq10, kSdr8};
    EXPECT_EQ(SelectVulkanSurfaceFormat(limited, state, false, false, false).format, kPq10.format);
    EXPECT_EQ(state.display.swapchainBitDepth, HdrSwapchainBitDepth::Bit10);
    EXPECT_EQ(state.swapchainBitDepth, HdrSwapchainBitDepth::Float16);
    EXPECT_FALSE(state.display.supportsScRGB);
    state.requestedMode = HdrOutputMode::HLG;
    state.swapchainBitDepth = HdrSwapchainBitDepth::Bit10;
    EXPECT_EQ(SelectVulkanSurfaceFormat(all, state, false, false, false).colorSpace, kHlg16.colorSpace);
    EXPECT_EQ(state.display.swapchainBitDepth, HdrSwapchainBitDepth::Float16);
    EXPECT_EQ(state.swapchainBitDepth, HdrSwapchainBitDepth::Bit10);
}

TEST(VulkanSwapchainFormat, OnlyUsablePairsParticipateInHdrFallback)
{
    HdrOutputState state{};
    state.enabled = true;
    state.requestedMode = HdrOutputMode::HDR10_PQ;
    const VkSurfaceFormatKHR badPq[] = {{kSdr8.format, kPq10.colorSpace}, kScRgb16, kSdr8};
    EXPECT_EQ(SelectVulkanSurfaceFormat(badPq, state, false, false, false).colorSpace, kScRgb16.colorSpace);
    EXPECT_FALSE(state.display.supportsHDR10_PQ);
    const VkSurfaceFormatKHR unsupported[] = {{VK_FORMAT_A2R10G10B10_UNORM_PACK32, kPq10.colorSpace},
                                              {kSdr8.format, kScRgb16.colorSpace}, kSdr8};
    EXPECT_EQ(SelectVulkanSurfaceFormat(unsupported, state, false, true, false).colorSpace, kSdr8.colorSpace);
    EXPECT_FALSE(state.display.hdrAvailable);
    const VkSurfaceFormatKHR portable[] = {kPq10, kHlg16, kScRgb16, kSdr8};
    EXPECT_EQ(SelectVulkanSurfaceFormat(portable, state, true, false, false).colorSpace, kScRgb16.colorSpace);
    EXPECT_FALSE(state.display.supportsHDR10_PQ);
    EXPECT_FALSE(state.display.supportsHLG);
    state.enabled = false;
    EXPECT_EQ(SelectVulkanSurfaceFormat(portable, state, false, false, false).colorSpace, kSdr8.colorSpace);
}

TEST(VulkanSwapchainFormat, UnavailableSavedEncodingUsesRemainingHdrPairsWithoutEditingTheRequest)
{
    HdrOutputState state{};
    state.enabled = true;
    state.requestedMode = HdrOutputMode::ScRGB;
    const VkSurfaceFormatKHR pqOnly[] = {kSdr8, kPq10};
    EXPECT_EQ(SelectVulkanSurfaceFormat(pqOnly, state, false, false, false).colorSpace, kPq10.colorSpace);
    EXPECT_EQ(state.requestedMode, HdrOutputMode::ScRGB);
    state.requestedMode = HdrOutputMode::HDR10_PQ;
    const VkSurfaceFormatKHR hlgOnly[] = {kSdr8, kHlg16};
    EXPECT_EQ(SelectVulkanSurfaceFormat(hlgOnly, state, false, false, false).colorSpace, kHlg16.colorSpace);
    EXPECT_EQ(state.requestedMode, HdrOutputMode::HDR10_PQ);
}

TEST(VulkanSwapchainFormat, SdrRetainsTheHostDepthAndEncodePreferences)
{
    HdrOutputState state{};
    const VkSurfaceFormatKHR formats[] = {kPq10, kSdr8, {VK_FORMAT_B8G8R8A8_SRGB, kSdr8.colorSpace},
                                          {kPq10.format, kSdr8.colorSpace}};
    EXPECT_EQ(SelectVulkanSurfaceFormat(formats, state, false, false, false).format, VK_FORMAT_B8G8R8A8_SRGB);
    EXPECT_EQ(SelectVulkanSurfaceFormat(formats, state, false, false, true).format, kSdr8.format);
    EXPECT_EQ(SelectVulkanSurfaceFormat(formats, state, false, true, true).format, kPq10.format);
    const VkSurfaceFormatKHR unorm[] = {{VK_FORMAT_R8G8B8A8_UNORM, kSdr8.colorSpace}, kSdr8};
    EXPECT_EQ(SelectVulkanSurfaceFormat(unorm, state, false, false, false).format, unorm[0].format);
}

TEST(VulkanSwapchainFormat, SavedDynamicRequestUsesOnlyStaticPq)
{
    HdrOutputState state{};
    state.enabled = true;
    state.requestedMode = HdrOutputMode::HDR10Plus;
    const VkSurfaceFormatKHR formats[] = {kPq10, kSdr8};
    EXPECT_EQ(SelectVulkanSurfaceFormat(formats, state, false, false, false).colorSpace, kPq10.colorSpace);
    EXPECT_FALSE(state.display.supportsHDR10Plus);
    EXPECT_EQ(state.requestedMode, HdrOutputMode::HDR10Plus);
}

} // namespace
#endif

#if defined(PLATFORM_MACOS) && defined(HAVE_GLFW)
TEST(WindowTargetHdrRequest, MetalEachLayerKeepsItsOwnRequestAndEncoder)
{
    if (!DeviceFactory::IsAPISupported(GraphicsAPI::Metal) || glfwInit() != GLFW_TRUE)
        GTEST_SKIP() << "A desktop session with Metal and GLFW is required";
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    GLFWwindow* windowA = glfwCreateWindow(320, 200, "First", nullptr, nullptr);
    GLFWwindow* windowB = glfwCreateWindow(320, 200, "Second", nullptr, nullptr);
    ASSERT_NE(windowA, nullptr);
    ASSERT_NE(windowB, nullptr);

    DeviceDesc desc{};
    desc.preferredAPI = GraphicsAPI::Metal;
    desc.hdrEnabled = true;
    desc.hdrMode = HdrOutputMode::Auto;
    desc.hdrStaticMetadata.paperWhiteNits = 240.0f;
    auto device = DeviceFactory::CreateDevice(desc);
    ASSERT_TRUE(device && device->Initialize(desc));
    WindowTargetHandle first{}, second{};
    ASSERT_TRUE(device->CreateAndActivateWindowTarget(windowA, 320, 200, &first));
    const auto firstMode = device->GetActiveHdrOutputMode();
    const auto firstFormat = device->GetSwapchainTextureFormat();
    ASSERT_TRUE(device->CreateAndActivateWindowTarget(windowB, 320, 200, &second));
    HdrStaticMetadata metadata{};
    metadata.paperWhiteNits = 120.0f;
    ASSERT_TRUE(device->SetHdrOutputMode(HdrOutputMode::Off, &metadata, HdrSwapchainBitDepth::Bit10));

    ASSERT_TRUE(device->SetActiveWindowTarget(first));
    ASSERT_TRUE(device->RecreateWindowTargetSwapchain(first, 320, 200));
    const auto restored = device->GetHdrOutputState();
    EXPECT_TRUE(restored.enabled);
    EXPECT_EQ(restored.requestedMode, HdrOutputMode::Auto);
    EXPECT_EQ(restored.staticMetadata.paperWhiteNits, 240.0f);
    EXPECT_EQ(device->GetActiveHdrOutputMode(), firstMode);
    EXPECT_EQ(restored.display.swapchainFormat, firstFormat);
    ASSERT_TRUE(device->SetActiveWindowTarget(second));
    EXPECT_FALSE(device->GetHdrOutputState().enabled);
    EXPECT_EQ(device->GetHdrOutputState().staticMetadata.paperWhiteNits, 120.0f);
    EXPECT_EQ(device->GetActiveHdrOutputMode(), HdrOutputMode::Off);
    EXPECT_EQ(device->GetSwapchainTextureFormat(), TextureFormat::BGRA8_UNORM);

    EXPECT_TRUE(device->DestroyWindowTarget(second));
    EXPECT_TRUE(device->DestroyWindowTarget(first));
    device.reset();
    glfwDestroyWindow(windowB);
    glfwDestroyWindow(windowA);
    glfwTerminate();
}
#endif
