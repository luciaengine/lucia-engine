#include "PerformanceBudget/PerformanceBudgetModel.h"

#include "Types/StringUtils.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <format>

namespace GameEngine::Editor
{
namespace
{

constexpr double kBytesPerMiB = 1024.0 * 1024.0;
constexpr double kMiBPerGiB = 1024.0;

constexpr std::array<PlatformProfile, 35> kProfiles = {{
    {
        TargetPlatform::SteamDeck,
        "steam_deck",
        "Steam Deck",
        "800p · RDNA 2 8 CU · 16 GB Unified",
        1.8f,       // BaselineFrameMs
        2048.0f,    // TargetVramMiB (matches MaterialMipBudget::ForPlatform)
        150000.0f,  // TrianglesPerMs
        220.0f,     // DrawCallsPerMs
        0.08f,      // RenderPassMs
        0.015f,     // BarrierMs
        0.75f,      // ShadowCascadeMs
        1.15f,      // PunctualShadowLightMs
        0.35f,      // ShadowCasterPerHundredMs
        0.12f,      // ActiveLightMs
        0.85f,      // PostProcessVolumeMs
        2.20f,      // PlanarReflectionMs
        0.25f,      // ReflectionProbeMs
        2.10f,      // DdgiVolumeMs
        1.30f,      // ForestStandMs
        0.06f,      // SkinnedMeshMs
        2.40f,      // GaussianSplatMs
        0.04f,      // DecalMs
        0.40f,      // PhysicsBodyPerHundredMs
        0.35f,      // EntityPerThousandMs
        4.5f,       // VramOverrunPenaltyMsPerGiB
        1.00f,      // RelativeGpuThroughput
        false,      // SupportsRayQuery
        false,      // SupportsPathTracing
        true,       // SupportsDdgi
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::SteamMachine,
        "steam_machine",
        "Steam Machine",
        "1080p–4K · RDNA 3 28 CU · 8 GB VRAM",
        0.9f,       // BaselineFrameMs
        6144.0f,    // TargetVramMiB
        550000.0f,  // TrianglesPerMs
        550.0f,     // DrawCallsPerMs
        0.03f,      // RenderPassMs
        0.006f,     // BarrierMs
        0.25f,      // ShadowCascadeMs
        0.38f,      // PunctualShadowLightMs
        0.12f,      // ShadowCasterPerHundredMs
        0.04f,      // ActiveLightMs
        0.30f,      // PostProcessVolumeMs
        0.75f,      // PlanarReflectionMs
        0.09f,      // ReflectionProbeMs
        0.70f,      // DdgiVolumeMs
        0.45f,      // ForestStandMs
        0.025f,     // SkinnedMeshMs
        0.85f,      // GaussianSplatMs
        0.015f,     // DecalMs
        0.18f,      // PhysicsBodyPerHundredMs
        0.15f,      // EntityPerThousandMs
        2.2f,       // VramOverrunPenaltyMsPerGiB
        3.40f,      // RelativeGpuThroughput
        true,       // SupportsRayQuery
        true,       // SupportsPathTracing
        true,       // SupportsDdgi
        8,          // MaxMsaaSamples
    },
    {
        TargetPlatform::IOS,
        "ios",
        "iPhone 15 Pro (A17 Pro)",
        "720p · 6-Core Mobile TBDR · 8 GB Unified",
        2.1f,       // BaselineFrameMs
        2048.0f,    // TargetVramMiB
        130000.0f,  // TrianglesPerMs
        180.0f,     // DrawCallsPerMs
        0.11f,      // RenderPassMs
        0.020f,     // BarrierMs
        0.85f,      // ShadowCascadeMs
        1.30f,      // PunctualShadowLightMs
        0.42f,      // ShadowCasterPerHundredMs
        0.14f,      // ActiveLightMs
        0.95f,      // PostProcessVolumeMs
        2.60f,      // PlanarReflectionMs
        0.28f,      // ReflectionProbeMs
        2.80f,      // DdgiVolumeMs
        1.55f,      // ForestStandMs
        0.07f,      // SkinnedMeshMs
        2.80f,      // GaussianSplatMs
        0.05f,      // DecalMs
        0.45f,      // PhysicsBodyPerHundredMs
        0.38f,      // EntityPerThousandMs
        5.5f,       // VramOverrunPenaltyMsPerGiB
        0.82f,      // RelativeGpuThroughput
        false,      // SupportsRayQuery
        false,      // SupportsPathTracing
        false,      // SupportsDdgi
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::IOS_iPhone12,
        "ios_iphone_12",
        "iPhone 12 (A14)",
        "720p · 4-Core Mobile TBDR · 4 GB Unified",
        2.9f,       // BaselineFrameMs
        1024.0f,    // TargetVramMiB
        85000.0f,   // TrianglesPerMs
        125.0f,     // DrawCallsPerMs
        0.16f,      // RenderPassMs
        0.030f,     // BarrierMs
        1.30f,      // ShadowCascadeMs
        1.95f,      // PunctualShadowLightMs
        0.65f,      // ShadowCasterPerHundredMs
        0.21f,      // ActiveLightMs
        1.45f,      // PostProcessVolumeMs
        3.90f,      // PlanarReflectionMs
        0.42f,      // ReflectionProbeMs
        4.10f,      // DdgiVolumeMs
        2.30f,      // ForestStandMs
        0.11f,      // SkinnedMeshMs
        4.20f,      // GaussianSplatMs
        0.075f,     // DecalMs
        0.62f,      // PhysicsBodyPerHundredMs
        0.52f,      // EntityPerThousandMs
        7.0f,       // VramOverrunPenaltyMsPerGiB
        0.50f,      // RelativeGpuThroughput
        false,      // SupportsRayQuery
        false,      // SupportsPathTracing
        false,      // SupportsDdgi
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::IOS_iPhone13,
        "ios_iphone_13",
        "iPhone 13 (A15)",
        "720p · 4-Core Mobile TBDR · 4 GB Unified",
        2.6f,       // BaselineFrameMs
        1024.0f,    // TargetVramMiB
        98000.0f,   // TrianglesPerMs
        142.0f,     // DrawCallsPerMs
        0.14f,      // RenderPassMs
        0.026f,     // BarrierMs
        1.12f,      // ShadowCascadeMs
        1.70f,      // PunctualShadowLightMs
        0.55f,      // ShadowCasterPerHundredMs
        0.18f,      // ActiveLightMs
        1.25f,      // PostProcessVolumeMs
        3.40f,      // PlanarReflectionMs
        0.36f,      // ReflectionProbeMs
        3.60f,      // DdgiVolumeMs
        1.95f,      // ForestStandMs
        0.095f,     // SkinnedMeshMs
        3.60f,      // GaussianSplatMs
        0.065f,     // DecalMs
        0.55f,      // PhysicsBodyPerHundredMs
        0.46f,      // EntityPerThousandMs
        6.5f,       // VramOverrunPenaltyMsPerGiB
        0.60f,      // RelativeGpuThroughput
        false,      // SupportsRayQuery
        false,      // SupportsPathTracing
        false,      // SupportsDdgi
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::IOS_iPhone14,
        "ios_iphone_14",
        "iPhone 14 (A15 5-Core)",
        "720p · 5-Core Mobile TBDR · 6 GB Unified",
        2.35f,      // BaselineFrameMs
        1536.0f,    // TargetVramMiB
        112000.0f,  // TrianglesPerMs
        160.0f,     // DrawCallsPerMs
        0.125f,     // RenderPassMs
        0.023f,     // BarrierMs
        0.98f,      // ShadowCascadeMs
        1.50f,      // PunctualShadowLightMs
        0.48f,      // ShadowCasterPerHundredMs
        0.16f,      // ActiveLightMs
        1.10f,      // PostProcessVolumeMs
        2.95f,      // PlanarReflectionMs
        0.32f,      // ReflectionProbeMs
        3.20f,      // DdgiVolumeMs
        1.75f,      // ForestStandMs
        0.08f,      // SkinnedMeshMs
        3.20f,      // GaussianSplatMs
        0.058f,     // DecalMs
        0.50f,      // PhysicsBodyPerHundredMs
        0.42f,      // EntityPerThousandMs
        5.8f,       // VramOverrunPenaltyMsPerGiB
        0.70f,      // RelativeGpuThroughput
        false,      // SupportsRayQuery
        false,      // SupportsPathTracing
        false,      // SupportsDdgi
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::IOS_iPhone16Pro,
        "ios_iphone_16_pro",
        "iPhone 16 Pro (A18 Pro)",
        "720p · 6-Core Mobile TBDR · 8 GB Unified",
        1.85f,      // BaselineFrameMs
        2048.0f,    // TargetVramMiB
        152000.0f,  // TrianglesPerMs
        210.0f,     // DrawCallsPerMs
        0.095f,     // RenderPassMs
        0.017f,     // BarrierMs
        0.74f,      // ShadowCascadeMs
        1.12f,      // PunctualShadowLightMs
        0.36f,      // ShadowCasterPerHundredMs
        0.12f,      // ActiveLightMs
        0.82f,      // PostProcessVolumeMs
        2.20f,      // PlanarReflectionMs
        0.24f,      // ReflectionProbeMs
        2.40f,      // DdgiVolumeMs
        1.32f,      // ForestStandMs
        0.06f,      // SkinnedMeshMs
        2.40f,      // GaussianSplatMs
        0.042f,     // DecalMs
        0.39f,      // PhysicsBodyPerHundredMs
        0.33f,      // EntityPerThousandMs
        4.8f,       // VramOverrunPenaltyMsPerGiB
        0.96f,      // RelativeGpuThroughput
        false,      // SupportsRayQuery
        false,      // SupportsPathTracing
        false,      // SupportsDdgi
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::IOS_iPhone17Pro,
        "ios_iphone_17_pro",
        "iPhone 17 Pro (A19 Pro)",
        "800p · 6-Core Mobile TBDR · 12 GB Unified",
        1.60f,      // BaselineFrameMs
        2560.0f,    // TargetVramMiB
        178000.0f,  // TrianglesPerMs
        245.0f,     // DrawCallsPerMs
        0.082f,     // RenderPassMs
        0.015f,     // BarrierMs
        0.64f,      // ShadowCascadeMs
        0.96f,      // PunctualShadowLightMs
        0.31f,      // ShadowCasterPerHundredMs
        0.105f,     // ActiveLightMs
        0.72f,      // PostProcessVolumeMs
        1.90f,      // PlanarReflectionMs
        0.20f,      // ReflectionProbeMs
        2.05f,      // DdgiVolumeMs
        1.14f,      // ForestStandMs
        0.052f,     // SkinnedMeshMs
        2.05f,      // GaussianSplatMs
        0.036f,     // DecalMs
        0.34f,      // PhysicsBodyPerHundredMs
        0.29f,      // EntityPerThousandMs
        4.2f,       // VramOverrunPenaltyMsPerGiB
        1.12f,      // RelativeGpuThroughput
        false,      // SupportsRayQuery
        false,      // SupportsPathTracing
        false,      // SupportsDdgi
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::IOS_iPhone18Pro,
        "ios_iphone_18_pro",
        "iPhone 18 Pro (A20 Pro)",
        "800p · 6-Core Mobile TBDR · 12 GB Unified",
        1.40f,      // BaselineFrameMs
        3072.0f,    // TargetVramMiB
        208000.0f,  // TrianglesPerMs
        285.0f,     // DrawCallsPerMs
        0.070f,     // RenderPassMs
        0.013f,     // BarrierMs
        0.55f,      // ShadowCascadeMs
        0.82f,      // PunctualShadowLightMs
        0.27f,      // ShadowCasterPerHundredMs
        0.090f,     // ActiveLightMs
        0.62f,      // PostProcessVolumeMs
        1.65f,      // PlanarReflectionMs
        0.17f,      // ReflectionProbeMs
        1.75f,      // DdgiVolumeMs
        0.98f,      // ForestStandMs
        0.045f,     // SkinnedMeshMs
        1.75f,      // GaussianSplatMs
        0.031f,     // DecalMs
        0.30f,      // PhysicsBodyPerHundredMs
        0.25f,      // EntityPerThousandMs
        3.8f,       // VramOverrunPenaltyMsPerGiB
        1.30f,      // RelativeGpuThroughput
        false,      // SupportsRayQuery
        false,      // SupportsPathTracing
        false,      // SupportsDdgi
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::Android_AynOdin3,
        "android_ayn_odin_3",
        "AYN Odin 3 (SD 8 Elite)",
        "800p · Active-Cooled Adreno 830 · 12 GB RAM",
        1.52f,      // BaselineFrameMs
        3072.0f,    // TargetVramMiB
        190000.0f,  // TrianglesPerMs
        260.0f,     // DrawCallsPerMs
        0.077f,     // RenderPassMs
        0.0145f,    // BarrierMs
        0.60f,      // ShadowCascadeMs
        0.90f,      // PunctualShadowLightMs
        0.29f,      // ShadowCasterPerHundredMs
        0.098f,     // ActiveLightMs
        0.67f,      // PostProcessVolumeMs
        1.80f,      // PlanarReflectionMs
        0.19f,      // ReflectionProbeMs
        1.95f,      // DdgiVolumeMs
        1.08f,      // ForestStandMs
        0.049f,     // SkinnedMeshMs
        1.95f,      // GaussianSplatMs
        0.034f,     // DecalMs
        0.32f,      // PhysicsBodyPerHundredMs
        0.27f,      // EntityPerThousandMs
        4.0f,       // VramOverrunPenaltyMsPerGiB
        1.18f,      // RelativeGpuThroughput
        false,      // SupportsRayQuery
        false,      // SupportsPathTracing
        false,      // SupportsDdgi
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::Android_GalaxyS25Ultra,
        "android_galaxy_s25_ultra",
        "Galaxy S25 Ultra",
        "800p · SD 8 Elite / Adreno 830 · 12 GB RAM",
        1.68f,      // BaselineFrameMs
        2560.0f,    // TargetVramMiB
        172000.0f,  // TrianglesPerMs
        235.0f,     // DrawCallsPerMs
        0.085f,     // RenderPassMs
        0.016f,     // BarrierMs
        0.66f,      // ShadowCascadeMs
        1.00f,      // PunctualShadowLightMs
        0.32f,      // ShadowCasterPerHundredMs
        0.108f,     // ActiveLightMs
        0.74f,      // PostProcessVolumeMs
        1.98f,      // PlanarReflectionMs
        0.21f,      // ReflectionProbeMs
        2.15f,      // DdgiVolumeMs
        1.18f,      // ForestStandMs
        0.054f,     // SkinnedMeshMs
        2.15f,      // GaussianSplatMs
        0.038f,     // DecalMs
        0.35f,      // PhysicsBodyPerHundredMs
        0.30f,      // EntityPerThousandMs
        4.4f,       // VramOverrunPenaltyMsPerGiB
        1.08f,      // RelativeGpuThroughput
        false,      // SupportsRayQuery
        false,      // SupportsPathTracing
        false,      // SupportsDdgi
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::Android_GalaxyS24Ultra,
        "android_galaxy_s24_ultra",
        "Galaxy S24 Ultra",
        "720p · SD 8 Gen 3 / Adreno 750 · 12 GB RAM",
        1.98f,      // BaselineFrameMs
        2048.0f,    // TargetVramMiB
        140000.0f,  // TrianglesPerMs
        192.0f,     // DrawCallsPerMs
        0.104f,     // RenderPassMs
        0.019f,     // BarrierMs
        0.80f,      // ShadowCascadeMs
        1.24f,      // PunctualShadowLightMs
        0.39f,      // ShadowCasterPerHundredMs
        0.132f,     // ActiveLightMs
        0.90f,      // PostProcessVolumeMs
        2.40f,      // PlanarReflectionMs
        0.26f,      // ReflectionProbeMs
        2.60f,      // DdgiVolumeMs
        1.44f,      // ForestStandMs
        0.066f,     // SkinnedMeshMs
        2.60f,      // GaussianSplatMs
        0.048f,     // DecalMs
        0.42f,      // PhysicsBodyPerHundredMs
        0.36f,      // EntityPerThousandMs
        5.2f,       // VramOverrunPenaltyMsPerGiB
        0.88f,      // RelativeGpuThroughput
        false,      // SupportsRayQuery
        false,      // SupportsPathTracing
        false,      // SupportsDdgi
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::Android_AynOdin2,
        "android_ayn_odin_2",
        "AYN Odin 2 (SD 8 Gen 2)",
        "720p · Active-Cooled Adreno 740 · 12 GB RAM",
        2.10f,      // BaselineFrameMs
        2048.0f,    // TargetVramMiB
        126000.0f,  // TrianglesPerMs
        172.0f,     // DrawCallsPerMs
        0.114f,     // RenderPassMs
        0.021f,     // BarrierMs
        0.88f,      // ShadowCascadeMs
        1.36f,      // PunctualShadowLightMs
        0.43f,      // ShadowCasterPerHundredMs
        0.144f,     // ActiveLightMs
        0.98f,      // PostProcessVolumeMs
        2.62f,      // PlanarReflectionMs
        0.285f,     // ReflectionProbeMs
        2.86f,      // DdgiVolumeMs
        1.56f,      // ForestStandMs
        0.072f,     // SkinnedMeshMs
        2.82f,      // GaussianSplatMs
        0.053f,     // DecalMs
        0.45f,      // PhysicsBodyPerHundredMs
        0.38f,      // EntityPerThousandMs
        5.5f,       // VramOverrunPenaltyMsPerGiB
        0.78f,      // RelativeGpuThroughput
        false,      // SupportsRayQuery
        false,      // SupportsPathTracing
        false,      // SupportsDdgi
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::Android_AynThor,
        "android_ayn_thor",
        "AYN Thor (SD 8 Gen 2)",
        "720p · Dual-Screen Adreno 740 · 12 GB RAM",
        2.20f,      // BaselineFrameMs
        2048.0f,    // TargetVramMiB
        118000.0f,  // TrianglesPerMs
        162.0f,     // DrawCallsPerMs
        0.122f,     // RenderPassMs
        0.0225f,    // BarrierMs
        0.94f,      // ShadowCascadeMs
        1.45f,      // PunctualShadowLightMs
        0.455f,     // ShadowCasterPerHundredMs
        0.152f,     // ActiveLightMs
        1.04f,      // PostProcessVolumeMs
        2.76f,      // PlanarReflectionMs
        0.30f,      // ReflectionProbeMs
        3.02f,      // DdgiVolumeMs
        1.66f,      // ForestStandMs
        0.076f,     // SkinnedMeshMs
        2.96f,      // GaussianSplatMs
        0.056f,     // DecalMs
        0.475f,     // PhysicsBodyPerHundredMs
        0.40f,      // EntityPerThousandMs
        5.75f,      // VramOverrunPenaltyMsPerGiB
        0.74f,      // RelativeGpuThroughput
        false,      // SupportsRayQuery
        false,      // SupportsPathTracing
        false,      // SupportsDdgi
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::Android,
        "android",
        "Galaxy S23 (Adreno 740)",
        "720p · SD 8 Gen 2 / Adreno 740 · 8 GB RAM",
        2.3f,       // BaselineFrameMs
        1536.0f,    // TargetVramMiB
        110000.0f,  // TrianglesPerMs
        150.0f,     // DrawCallsPerMs
        0.13f,      // RenderPassMs
        0.024f,     // BarrierMs
        1.00f,      // ShadowCascadeMs
        1.55f,      // PunctualShadowLightMs
        0.48f,      // ShadowCasterPerHundredMs
        0.16f,      // ActiveLightMs
        1.10f,      // PostProcessVolumeMs
        2.90f,      // PlanarReflectionMs
        0.32f,      // ReflectionProbeMs
        3.20f,      // DdgiVolumeMs
        1.75f,      // ForestStandMs
        0.08f,      // SkinnedMeshMs
        3.10f,      // GaussianSplatMs
        0.06f,      // DecalMs
        0.50f,      // PhysicsBodyPerHundredMs
        0.42f,      // EntityPerThousandMs
        6.0f,       // VramOverrunPenaltyMsPerGiB
        0.68f,      // RelativeGpuThroughput
        false,      // SupportsRayQuery
        false,      // SupportsPathTracing
        false,      // SupportsDdgi
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::Android_Pixel9Pro,
        "android_pixel_9_pro",
        "Pixel 9 Pro (Tensor G4)",
        "720p · Tensor G4 / Mali-G715 · 16 GB RAM",
        2.55f,      // BaselineFrameMs
        1536.0f,    // TargetVramMiB
        96000.0f,   // TrianglesPerMs
        132.0f,     // DrawCallsPerMs
        0.148f,     // RenderPassMs
        0.027f,     // BarrierMs
        1.15f,      // ShadowCascadeMs
        1.75f,      // PunctualShadowLightMs
        0.56f,      // ShadowCasterPerHundredMs
        0.185f,     // ActiveLightMs
        1.28f,      // PostProcessVolumeMs
        3.35f,      // PlanarReflectionMs
        0.37f,      // ReflectionProbeMs
        3.65f,      // DdgiVolumeMs
        2.02f,      // ForestStandMs
        0.092f,     // SkinnedMeshMs
        3.60f,      // GaussianSplatMs
        0.068f,     // DecalMs
        0.56f,      // PhysicsBodyPerHundredMs
        0.47f,      // EntityPerThousandMs
        6.3f,       // VramOverrunPenaltyMsPerGiB
        0.58f,      // RelativeGpuThroughput
        false,      // SupportsRayQuery
        false,      // SupportsPathTracing
        false,      // SupportsDdgi
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::Android_Pixel8,
        "android_pixel_8",
        "Pixel 8 (Tensor G3)",
        "720p · Tensor G3 / Mali-G715 · 8 GB RAM",
        2.85f,      // BaselineFrameMs
        1280.0f,    // TargetVramMiB
        82000.0f,   // TrianglesPerMs
        114.0f,     // DrawCallsPerMs
        0.172f,     // RenderPassMs
        0.032f,     // BarrierMs
        1.34f,      // ShadowCascadeMs
        2.02f,      // PunctualShadowLightMs
        0.65f,      // ShadowCasterPerHundredMs
        0.215f,     // ActiveLightMs
        1.48f,      // PostProcessVolumeMs
        3.90f,      // PlanarReflectionMs
        0.43f,      // ReflectionProbeMs
        4.25f,      // DdgiVolumeMs
        2.35f,      // ForestStandMs
        0.108f,     // SkinnedMeshMs
        4.20f,      // GaussianSplatMs
        0.078f,     // DecalMs
        0.64f,      // PhysicsBodyPerHundredMs
        0.54f,      // EntityPerThousandMs
        6.8f,       // VramOverrunPenaltyMsPerGiB
        0.48f,      // RelativeGpuThroughput
        false,      // SupportsRayQuery
        false,      // SupportsPathTracing
        false,      // SupportsDdgi
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::Android_GalaxyA55,
        "android_galaxy_a55",
        "Galaxy A55 (Mid-Range)",
        "720p · Exynos 1480 / Xclipse 530 · 8 GB RAM",
        3.25f,      // BaselineFrameMs
        1024.0f,    // TargetVramMiB
        66000.0f,   // TrianglesPerMs
        94.0f,      // DrawCallsPerMs
        0.205f,     // RenderPassMs
        0.038f,     // BarrierMs
        1.60f,      // ShadowCascadeMs
        2.40f,      // PunctualShadowLightMs
        0.78f,      // ShadowCasterPerHundredMs
        0.255f,     // ActiveLightMs
        1.76f,      // PostProcessVolumeMs
        4.65f,      // PlanarReflectionMs
        0.52f,      // ReflectionProbeMs
        5.05f,      // DdgiVolumeMs
        2.80f,      // ForestStandMs
        0.128f,     // SkinnedMeshMs
        5.00f,      // GaussianSplatMs
        0.094f,     // DecalMs
        0.74f,      // PhysicsBodyPerHundredMs
        0.63f,      // EntityPerThousandMs
        7.4f,       // VramOverrunPenaltyMsPerGiB
        0.38f,      // RelativeGpuThroughput
        false,      // SupportsRayQuery
        false,      // SupportsPathTracing
        false,      // SupportsDdgi
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::Web,
        "web",
        "Web (WebGPU)",
        "720p · Browser WebGPU · Single-Thread CPU",
        2.6f,       // BaselineFrameMs
        1024.0f,    // TargetVramMiB
        95000.0f,   // TrianglesPerMs
        115.0f,     // DrawCallsPerMs
        0.15f,      // RenderPassMs
        0.028f,     // BarrierMs
        1.15f,      // ShadowCascadeMs
        1.75f,      // PunctualShadowLightMs
        0.55f,      // ShadowCasterPerHundredMs
        0.19f,      // ActiveLightMs
        1.25f,      // PostProcessVolumeMs
        3.40f,      // PlanarReflectionMs
        0.38f,      // ReflectionProbeMs
        3.60f,      // DdgiVolumeMs
        2.00f,      // ForestStandMs
        0.095f,     // SkinnedMeshMs
        3.60f,      // GaussianSplatMs
        0.07f,      // DecalMs
        0.62f,      // PhysicsBodyPerHundredMs
        0.55f,      // EntityPerThousandMs
        7.5f,       // VramOverrunPenaltyMsPerGiB
        0.56f,      // RelativeGpuThroughput
        false,      // SupportsRayQuery
        false,      // SupportsPathTracing
        false,      // SupportsDdgi
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::AppleSilicon,
        "apple_silicon",
        "Apple M3 (Mac)",
        "1080p · 10-Core GPU · 16 GB Unified",
        1.2f,       // BaselineFrameMs
        4096.0f,    // TargetVramMiB
        310000.0f,  // TrianglesPerMs
        360.0f,     // DrawCallsPerMs
        0.05f,      // RenderPassMs
        0.010f,     // BarrierMs
        0.45f,      // ShadowCascadeMs
        0.70f,      // PunctualShadowLightMs
        0.22f,      // ShadowCasterPerHundredMs
        0.07f,      // ActiveLightMs
        0.50f,      // PostProcessVolumeMs
        1.35f,      // PlanarReflectionMs
        0.15f,      // ReflectionProbeMs
        1.25f,      // DdgiVolumeMs
        0.75f,      // ForestStandMs
        0.038f,     // SkinnedMeshMs
        1.45f,      // GaussianSplatMs
        0.025f,     // DecalMs
        0.24f,      // PhysicsBodyPerHundredMs
        0.20f,      // EntityPerThousandMs
        3.0f,       // VramOverrunPenaltyMsPerGiB
        1.75f,      // RelativeGpuThroughput
        true,       // SupportsRayQuery
        false,      // SupportsPathTracing
        true,       // SupportsDdgi
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::AppleSilicon_M1,
        "apple_silicon_m1",
        "Apple M1 (Mac)",
        "1080p · 8-Core GPU · 8 GB Unified",
        1.65f,      // BaselineFrameMs
        2560.0f,    // TargetVramMiB
        185000.0f,  // TrianglesPerMs
        240.0f,     // DrawCallsPerMs
        0.075f,     // RenderPassMs
        0.015f,     // BarrierMs
        0.72f,      // ShadowCascadeMs
        1.10f,      // PunctualShadowLightMs
        0.34f,      // ShadowCasterPerHundredMs
        0.11f,      // ActiveLightMs
        0.80f,      // PostProcessVolumeMs
        2.15f,      // PlanarReflectionMs
        0.24f,      // ReflectionProbeMs
        1.95f,      // DdgiVolumeMs
        1.20f,      // ForestStandMs
        0.058f,     // SkinnedMeshMs
        2.30f,      // GaussianSplatMs
        0.038f,     // DecalMs
        0.34f,      // PhysicsBodyPerHundredMs
        0.28f,      // EntityPerThousandMs
        4.2f,       // VramOverrunPenaltyMsPerGiB
        1.10f,      // RelativeGpuThroughput
        false,      // SupportsRayQuery
        false,      // SupportsPathTracing
        true,       // SupportsDdgi
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::AppleSilicon_M2,
        "apple_silicon_m2",
        "Apple M2 (Mac)",
        "1080p · 10-Core GPU · 8–16 GB Unified",
        1.42f,      // BaselineFrameMs
        3072.0f,    // TargetVramMiB
        245000.0f,  // TrianglesPerMs
        300.0f,     // DrawCallsPerMs
        0.062f,     // RenderPassMs
        0.012f,     // BarrierMs
        0.58f,      // ShadowCascadeMs
        0.88f,      // PunctualShadowLightMs
        0.28f,      // ShadowCasterPerHundredMs
        0.088f,     // ActiveLightMs
        0.64f,      // PostProcessVolumeMs
        1.72f,      // PlanarReflectionMs
        0.19f,      // ReflectionProbeMs
        1.58f,      // DdgiVolumeMs
        0.96f,      // ForestStandMs
        0.047f,     // SkinnedMeshMs
        1.85f,      // GaussianSplatMs
        0.031f,     // DecalMs
        0.29f,      // PhysicsBodyPerHundredMs
        0.24f,      // EntityPerThousandMs
        3.6f,       // VramOverrunPenaltyMsPerGiB
        1.40f,      // RelativeGpuThroughput
        false,      // SupportsRayQuery
        false,      // SupportsPathTracing
        true,       // SupportsDdgi
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::AppleSilicon_M4,
        "apple_silicon_m4",
        "Apple M4 (Mac)",
        "1080p · 10-Core GPU · 16 GB Unified",
        1.05f,      // BaselineFrameMs
        6144.0f,    // TargetVramMiB
        385000.0f,  // TrianglesPerMs
        420.0f,     // DrawCallsPerMs
        0.042f,     // RenderPassMs
        0.0085f,    // BarrierMs
        0.37f,      // ShadowCascadeMs
        0.57f,      // PunctualShadowLightMs
        0.18f,      // ShadowCasterPerHundredMs
        0.058f,     // ActiveLightMs
        0.42f,      // PostProcessVolumeMs
        1.10f,      // PlanarReflectionMs
        0.125f,     // ReflectionProbeMs
        1.02f,      // DdgiVolumeMs
        0.62f,      // ForestStandMs
        0.031f,     // SkinnedMeshMs
        1.18f,      // GaussianSplatMs
        0.020f,     // DecalMs
        0.20f,      // PhysicsBodyPerHundredMs
        0.17f,      // EntityPerThousandMs
        2.6f,       // VramOverrunPenaltyMsPerGiB
        2.15f,      // RelativeGpuThroughput
        true,       // SupportsRayQuery
        false,      // SupportsPathTracing
        true,       // SupportsDdgi
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::AppleSilicon_M5,
        "apple_silicon_m5",
        "Apple M5 (Mac)",
        "1080p · 10-Core GPU · 16 GB Unified",
        0.96f,      // BaselineFrameMs
        6144.0f,    // TargetVramMiB
        455000.0f,  // TrianglesPerMs
        470.0f,     // DrawCallsPerMs
        0.036f,     // RenderPassMs
        0.0072f,    // BarrierMs
        0.31f,      // ShadowCascadeMs
        0.48f,      // PunctualShadowLightMs
        0.15f,      // ShadowCasterPerHundredMs
        0.049f,     // ActiveLightMs
        0.36f,      // PostProcessVolumeMs
        0.94f,      // PlanarReflectionMs
        0.105f,     // ReflectionProbeMs
        0.86f,      // DdgiVolumeMs
        0.53f,      // ForestStandMs
        0.026f,     // SkinnedMeshMs
        1.00f,      // GaussianSplatMs
        0.017f,     // DecalMs
        0.18f,      // PhysicsBodyPerHundredMs
        0.15f,      // EntityPerThousandMs
        2.4f,       // VramOverrunPenaltyMsPerGiB
        2.65f,      // RelativeGpuThroughput
        true,       // SupportsRayQuery
        false,      // SupportsPathTracing
        true,       // SupportsDdgi
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::DesktopMid,
        "desktop_mid",
        "Mid-Range Desktop",
        "1080p · RTX 3060 / RX 6600 · 8 GB VRAM",
        0.95f,      // BaselineFrameMs
        6144.0f,    // TargetVramMiB
        500000.0f,  // TrianglesPerMs
        500.0f,     // DrawCallsPerMs
        0.035f,     // RenderPassMs
        0.007f,     // BarrierMs
        0.28f,      // ShadowCascadeMs
        0.42f,      // PunctualShadowLightMs
        0.14f,      // ShadowCasterPerHundredMs
        0.045f,     // ActiveLightMs
        0.34f,      // PostProcessVolumeMs
        0.85f,      // PlanarReflectionMs
        0.10f,      // ReflectionProbeMs
        0.78f,      // DdgiVolumeMs
        0.50f,      // ForestStandMs
        0.028f,     // SkinnedMeshMs
        0.95f,      // GaussianSplatMs
        0.018f,     // DecalMs
        0.19f,      // PhysicsBodyPerHundredMs
        0.16f,      // EntityPerThousandMs
        2.4f,       // VramOverrunPenaltyMsPerGiB
        3.15f,      // RelativeGpuThroughput
        true,       // SupportsRayQuery
        false,      // SupportsPathTracing
        true,       // SupportsDdgi
        8,          // MaxMsaaSamples
    },
    {
        TargetPlatform::DesktopHigh,
        "desktop_high",
        "High-End Desktop",
        "1440p–4K · RTX 4080 / RX 7900 XT · 16 GB VRAM",
        0.64f,      // BaselineFrameMs
        12288.0f,   // TargetVramMiB
        1080000.0f, // TrianglesPerMs
        880.0f,     // DrawCallsPerMs
        0.0195f,    // RenderPassMs
        0.0041f,    // BarrierMs
        0.145f,     // ShadowCascadeMs
        0.220f,     // PunctualShadowLightMs
        0.073f,     // ShadowCasterPerHundredMs
        0.0235f,    // ActiveLightMs
        0.178f,     // PostProcessVolumeMs
        0.44f,      // PlanarReflectionMs
        0.052f,     // ReflectionProbeMs
        0.41f,      // DdgiVolumeMs
        0.26f,      // ForestStandMs
        0.015f,     // SkinnedMeshMs
        0.49f,      // GaussianSplatMs
        0.0096f,    // DecalMs
        0.145f,     // PhysicsBodyPerHundredMs
        0.125f,     // EntityPerThousandMs
        1.65f,      // VramOverrunPenaltyMsPerGiB
        6.80f,      // RelativeGpuThroughput
        true,       // SupportsRayQuery
        true,       // SupportsPathTracing
        true,       // SupportsDdgi
        8,          // MaxMsaaSamples
    },
    {
        TargetPlatform::DesktopLow,
        "desktop_low",
        "Low-End Desktop",
        "1080p · GTX 1650 / RX 6400 · 4 GB VRAM",
        1.45f,      // BaselineFrameMs
        3072.0f,    // TargetVramMiB
        240000.0f,  // TrianglesPerMs
        290.0f,     // DrawCallsPerMs
        0.062f,     // RenderPassMs
        0.012f,     // BarrierMs
        0.56f,      // ShadowCascadeMs
        0.86f,      // PunctualShadowLightMs
        0.27f,      // ShadowCasterPerHundredMs
        0.088f,     // ActiveLightMs
        0.64f,      // PostProcessVolumeMs
        1.70f,      // PlanarReflectionMs
        0.19f,      // ReflectionProbeMs
        1.55f,      // DdgiVolumeMs
        0.96f,      // ForestStandMs
        0.047f,     // SkinnedMeshMs
        1.85f,      // GaussianSplatMs
        0.031f,     // DecalMs
        0.30f,      // PhysicsBodyPerHundredMs
        0.25f,      // EntityPerThousandMs
        3.8f,       // VramOverrunPenaltyMsPerGiB
        1.55f,      // RelativeGpuThroughput
        false,      // SupportsRayQuery
        false,      // SupportsPathTracing
        true,       // SupportsDdgi
        4,          // MaxMsaaSamples
    },
    {
        TargetPlatform::Desktop_NvidiaRtx5090,
        "desktop_nvidia_rtx_5090",
        "NVIDIA RTX 5090",
        "4K · Blackwell · 32 GB VRAM",
        0.45f,      // BaselineFrameMs
        24576.0f,   // TargetVramMiB
        1950000.0f, // TrianglesPerMs
        1350.0f,    // DrawCallsPerMs
        0.012f,     // RenderPassMs
        0.0025f,    // BarrierMs
        0.085f,     // ShadowCascadeMs
        0.13f,      // PunctualShadowLightMs
        0.042f,     // ShadowCasterPerHundredMs
        0.014f,     // ActiveLightMs
        0.105f,     // PostProcessVolumeMs
        0.25f,      // PlanarReflectionMs
        0.030f,     // ReflectionProbeMs
        0.24f,      // DdgiVolumeMs
        0.15f,      // ForestStandMs
        0.009f,     // SkinnedMeshMs
        0.28f,      // GaussianSplatMs
        0.0055f,    // DecalMs
        0.12f,      // PhysicsBodyPerHundredMs
        0.10f,      // EntityPerThousandMs
        1.2f,       // VramOverrunPenaltyMsPerGiB
        12.50f,     // RelativeGpuThroughput
        true,       // SupportsRayQuery
        true,       // SupportsPathTracing
        true,       // SupportsDdgi
        8,          // MaxMsaaSamples
    },
    {
        TargetPlatform::Desktop_NvidiaRtx5070Ti,
        "desktop_nvidia_rtx_5070_ti",
        "NVIDIA RTX 5070 Ti",
        "1440p · Blackwell · 16 GB VRAM",
        0.60f,      // BaselineFrameMs
        12288.0f,   // TargetVramMiB
        1150000.0f, // TrianglesPerMs
        920.0f,     // DrawCallsPerMs
        0.018f,     // RenderPassMs
        0.0038f,    // BarrierMs
        0.135f,     // ShadowCascadeMs
        0.205f,     // PunctualShadowLightMs
        0.068f,     // ShadowCasterPerHundredMs
        0.022f,     // ActiveLightMs
        0.165f,     // PostProcessVolumeMs
        0.41f,      // PlanarReflectionMs
        0.048f,     // ReflectionProbeMs
        0.38f,      // DdgiVolumeMs
        0.24f,      // ForestStandMs
        0.014f,     // SkinnedMeshMs
        0.45f,      // GaussianSplatMs
        0.009f,     // DecalMs
        0.14f,      // PhysicsBodyPerHundredMs
        0.12f,      // EntityPerThousandMs
        1.6f,       // VramOverrunPenaltyMsPerGiB
        7.20f,      // RelativeGpuThroughput
        true,       // SupportsRayQuery
        true,       // SupportsPathTracing
        true,       // SupportsDdgi
        8,          // MaxMsaaSamples
    },
    {
        TargetPlatform::Desktop_NvidiaRtx4070,
        "desktop_nvidia_rtx_4070",
        "NVIDIA RTX 4070",
        "1440p · Ada Lovelace · 12 GB VRAM",
        0.72f,      // BaselineFrameMs
        9216.0f,    // TargetVramMiB
        860000.0f,  // TrianglesPerMs
        740.0f,     // DrawCallsPerMs
        0.023f,     // RenderPassMs
        0.0048f,    // BarrierMs
        0.175f,     // ShadowCascadeMs
        0.265f,     // PunctualShadowLightMs
        0.088f,     // ShadowCasterPerHundredMs
        0.029f,     // ActiveLightMs
        0.215f,     // PostProcessVolumeMs
        0.54f,      // PlanarReflectionMs
        0.063f,     // ReflectionProbeMs
        0.50f,      // DdgiVolumeMs
        0.32f,      // ForestStandMs
        0.018f,     // SkinnedMeshMs
        0.60f,      // GaussianSplatMs
        0.0115f,    // DecalMs
        0.16f,      // PhysicsBodyPerHundredMs
        0.135f,     // EntityPerThousandMs
        1.9f,       // VramOverrunPenaltyMsPerGiB
        5.40f,      // RelativeGpuThroughput
        true,       // SupportsRayQuery
        true,       // SupportsPathTracing
        true,       // SupportsDdgi
        8,          // MaxMsaaSamples
    },
    {
        TargetPlatform::Desktop_NvidiaRtx3060,
        "desktop_nvidia_rtx_3060",
        "NVIDIA RTX 3060",
        "1080p · Ampere · 12 GB VRAM",
        0.92f,      // BaselineFrameMs
        8192.0f,    // TargetVramMiB
        520000.0f,  // TrianglesPerMs
        520.0f,     // DrawCallsPerMs
        0.033f,     // RenderPassMs
        0.0067f,    // BarrierMs
        0.27f,      // ShadowCascadeMs
        0.405f,     // PunctualShadowLightMs
        0.135f,     // ShadowCasterPerHundredMs
        0.043f,     // ActiveLightMs
        0.325f,     // PostProcessVolumeMs
        0.82f,      // PlanarReflectionMs
        0.096f,     // ReflectionProbeMs
        0.75f,      // DdgiVolumeMs
        0.48f,      // ForestStandMs
        0.027f,     // SkinnedMeshMs
        0.92f,      // GaussianSplatMs
        0.0175f,    // DecalMs
        0.185f,     // PhysicsBodyPerHundredMs
        0.155f,     // EntityPerThousandMs
        2.3f,       // VramOverrunPenaltyMsPerGiB
        3.25f,      // RelativeGpuThroughput
        true,       // SupportsRayQuery
        false,      // SupportsPathTracing
        true,       // SupportsDdgi
        8,          // MaxMsaaSamples
    },
    {
        TargetPlatform::Desktop_AmdRx7900Xtx,
        "desktop_amd_rx_7900_xtx",
        "AMD RX 7900 XTX",
        "4K · RDNA 3 · 24 GB VRAM",
        0.58f,      // BaselineFrameMs
        18432.0f,   // TargetVramMiB
        1220000.0f, // TrianglesPerMs
        960.0f,     // DrawCallsPerMs
        0.017f,     // RenderPassMs
        0.0036f,    // BarrierMs
        0.128f,     // ShadowCascadeMs
        0.195f,     // PunctualShadowLightMs
        0.064f,     // ShadowCasterPerHundredMs
        0.021f,     // ActiveLightMs
        0.158f,     // PostProcessVolumeMs
        0.39f,      // PlanarReflectionMs
        0.046f,     // ReflectionProbeMs
        0.36f,      // DdgiVolumeMs
        0.23f,      // ForestStandMs
        0.0135f,    // SkinnedMeshMs
        0.43f,      // GaussianSplatMs
        0.0085f,    // DecalMs
        0.14f,      // PhysicsBodyPerHundredMs
        0.12f,      // EntityPerThousandMs
        1.5f,       // VramOverrunPenaltyMsPerGiB
        7.60f,      // RelativeGpuThroughput
        true,       // SupportsRayQuery
        true,       // SupportsPathTracing
        true,       // SupportsDdgi
        8,          // MaxMsaaSamples
    },
    {
        TargetPlatform::Desktop_AmdRx9070Xt,
        "desktop_amd_rx_9070_xt",
        "AMD RX 9070 XT",
        "1440p · RDNA 4 · 16 GB VRAM",
        0.63f,      // BaselineFrameMs
        12288.0f,   // TargetVramMiB
        1100000.0f, // TrianglesPerMs
        890.0f,     // DrawCallsPerMs
        0.019f,     // RenderPassMs
        0.0040f,    // BarrierMs
        0.142f,     // ShadowCascadeMs
        0.215f,     // PunctualShadowLightMs
        0.072f,     // ShadowCasterPerHundredMs
        0.023f,     // ActiveLightMs
        0.174f,     // PostProcessVolumeMs
        0.43f,      // PlanarReflectionMs
        0.051f,     // ReflectionProbeMs
        0.40f,      // DdgiVolumeMs
        0.255f,     // ForestStandMs
        0.0148f,    // SkinnedMeshMs
        0.48f,      // GaussianSplatMs
        0.0094f,    // DecalMs
        0.145f,     // PhysicsBodyPerHundredMs
        0.125f,     // EntityPerThousandMs
        1.65f,      // VramOverrunPenaltyMsPerGiB
        6.90f,      // RelativeGpuThroughput
        true,       // SupportsRayQuery
        true,       // SupportsPathTracing
        true,       // SupportsDdgi
        8,          // MaxMsaaSamples
    },
    {
        TargetPlatform::Desktop_AmdRx7800Xt,
        "desktop_amd_rx_7800_xt",
        "AMD RX 7800 XT",
        "1440p · RDNA 3 · 16 GB VRAM",
        0.75f,      // BaselineFrameMs
        12288.0f,   // TargetVramMiB
        810000.0f,  // TrianglesPerMs
        700.0f,     // DrawCallsPerMs
        0.025f,     // RenderPassMs
        0.0052f,    // BarrierMs
        0.188f,     // ShadowCascadeMs
        0.285f,     // PunctualShadowLightMs
        0.094f,     // ShadowCasterPerHundredMs
        0.031f,     // ActiveLightMs
        0.230f,     // PostProcessVolumeMs
        0.58f,      // PlanarReflectionMs
        0.068f,     // ReflectionProbeMs
        0.53f,      // DdgiVolumeMs
        0.34f,      // ForestStandMs
        0.0195f,    // SkinnedMeshMs
        0.64f,      // GaussianSplatMs
        0.0125f,    // DecalMs
        0.165f,     // PhysicsBodyPerHundredMs
        0.14f,      // EntityPerThousandMs
        1.95f,      // VramOverrunPenaltyMsPerGiB
        5.10f,      // RelativeGpuThroughput
        true,       // SupportsRayQuery
        true,       // SupportsPathTracing
        true,       // SupportsDdgi
        8,          // MaxMsaaSamples
    },
    {
        TargetPlatform::Desktop_AmdRx6600,
        "desktop_amd_rx_6600",
        "AMD RX 6600",
        "1080p · RDNA 2 · 8 GB VRAM",
        1.00f,      // BaselineFrameMs
        6144.0f,    // TargetVramMiB
        465000.0f,  // TrianglesPerMs
        470.0f,     // DrawCallsPerMs
        0.038f,     // RenderPassMs
        0.0076f,    // BarrierMs
        0.30f,      // ShadowCascadeMs
        0.45f,      // PunctualShadowLightMs
        0.15f,      // ShadowCasterPerHundredMs
        0.049f,     // ActiveLightMs
        0.365f,     // PostProcessVolumeMs
        0.91f,      // PlanarReflectionMs
        0.108f,     // ReflectionProbeMs
        0.84f,      // DdgiVolumeMs
        0.54f,      // ForestStandMs
        0.030f,     // SkinnedMeshMs
        1.02f,      // GaussianSplatMs
        0.0195f,    // DecalMs
        0.20f,      // PhysicsBodyPerHundredMs
        0.17f,      // EntityPerThousandMs
        2.55f,      // VramOverrunPenaltyMsPerGiB
        2.95f,      // RelativeGpuThroughput
        true,       // SupportsRayQuery
        false,      // SupportsPathTracing
        true,       // SupportsDdgi
        8,          // MaxMsaaSamples
    },
}};

constexpr std::array<ResolutionPreset, 6> kResolutionPresets = {{
    {TargetResolution::Native, "native", "Platform Default", 0, 0},
    {TargetResolution::P720, "720p", "720p (1280x720)", 1280, 720},
    {TargetResolution::P800, "800p", "800p (1280x800)", 1280, 800},
    {TargetResolution::P1080, "1080p", "1080p (1920x1080)", 1920, 1080},
    {TargetResolution::P1440, "1440p", "1440p (2560x1440)", 2560, 1440},
    {TargetResolution::P2160, "2160p", "4K (3840x2160)", 3840, 2160},
}};

constexpr std::array<UpscalingPreset, 5> kUpscalingPresets = {{
    {TargetUpscaling::Native, "native", "Native (100%)", 1.0f},
    {TargetUpscaling::UltraQuality, "ultra_quality", "Ultra Quality (77%)", 0.77f},
    {TargetUpscaling::Quality, "quality", "Quality (67%)", 0.67f},
    {TargetUpscaling::Balanced, "balanced", "Balanced (59%)", 0.59f},
    {TargetUpscaling::Performance, "performance", "Performance (50%)", 0.50f},
}};

bool IsIosPlatform(TargetPlatform platform)
{
    switch (platform)
    {
    case TargetPlatform::IOS:
    case TargetPlatform::IOS_iPhone12:
    case TargetPlatform::IOS_iPhone13:
    case TargetPlatform::IOS_iPhone14:
    case TargetPlatform::IOS_iPhone16Pro:
    case TargetPlatform::IOS_iPhone17Pro:
    case TargetPlatform::IOS_iPhone18Pro:
        return true;
    default:
        return false;
    }
}

bool IsAndroidPlatform(TargetPlatform platform)
{
    switch (platform)
    {
    case TargetPlatform::Android:
    case TargetPlatform::Android_GalaxyA55:
    case TargetPlatform::Android_Pixel8:
    case TargetPlatform::Android_Pixel9Pro:
    case TargetPlatform::Android_GalaxyS24Ultra:
    case TargetPlatform::Android_GalaxyS25Ultra:
    case TargetPlatform::Android_AynThor:
    case TargetPlatform::Android_AynOdin2:
    case TargetPlatform::Android_AynOdin3:
        return true;
    default:
        return false;
    }
}

BudgetSeverity CategorySeverity(float sharePercent)
{
    if (sharePercent >= 35.0f)
        return BudgetSeverity::OverBudget;
    if (sharePercent >= 20.0f)
        return BudgetSeverity::Tight;
    return BudgetSeverity::Good;
}

float ComputeLikelihoodPercent(float usageRatio)
{
    if (usageRatio <= 0.0f)
        return 100.0f;
    if (usageRatio <= 0.65f)
        return 100.0f - (usageRatio / 0.65f) * 5.0f;
    if (usageRatio <= 1.0f)
        return 95.0f - ((usageRatio - 0.65f) / 0.35f) * 40.0f;
    return std::clamp(50.0f / std::pow(usageRatio, 1.5f), 2.0f, 50.0f);
}

std::string FormatCount(std::uint64_t value)
{
    if (value >= 1000000ull)
        return std::format("{:.2f}M", static_cast<double>(value) / 1000000.0);
    if (value >= 1000ull)
        return std::format("{:.1f}K", static_cast<double>(value) / 1000.0);
    return std::format("{}", value);
}

CostCategoryBreakdown MakeCategory(std::string name,
                                   float estimatedMs,
                                   float budgetMs,
                                   std::string metricsSummary,
                                   std::string reductionTip)
{
    const float sharePercent = budgetMs > 0.0f ? (estimatedMs / budgetMs) * 100.0f : 0.0f;
    CostCategoryBreakdown breakdown;
    breakdown.Name = std::move(name);
    breakdown.EstimatedMs = estimatedMs;
    breakdown.ShareOfBudgetPercent = sharePercent;
    breakdown.MetricsSummary = std::move(metricsSummary);
    breakdown.ReductionTip = std::move(reductionTip);
    breakdown.Severity = CategorySeverity(sharePercent);
    return breakdown;
}

bool IsAsciiAlphaNum(char c)
{
    return std::isalnum(static_cast<unsigned char>(c)) != 0;
}

bool IsAsciiDigit(char c)
{
    return std::isdigit(static_cast<unsigned char>(c)) != 0;
}

bool EqualsIgnoreCaseAt(std::string_view haystack, std::size_t pos, std::string_view needle)
{
    if (pos + needle.size() > haystack.size())
        return false;
    for (std::size_t i = 0; i < needle.size(); ++i)
    {
        if (ToLowerAsciiChar(haystack[pos + i]) != ToLowerAsciiChar(needle[i]))
            return false;
    }
    return true;
}

bool ContainsTokenPrefixIgnoreCase(std::string_view haystack, std::string_view token)
{
    if (token.empty() || token.size() > haystack.size())
        return false;
    for (std::size_t i = 0; i + token.size() <= haystack.size(); ++i)
    {
        const bool boundaryBefore = (i == 0) || !IsAsciiAlphaNum(haystack[i - 1]);
        if (boundaryBefore && EqualsIgnoreCaseAt(haystack, i, token))
            return true;
    }
    return false;
}

bool TryParseUnsigned(std::string_view text, std::size_t& pos, std::uint32_t& outValue)
{
    if (pos >= text.size() || !IsAsciiDigit(text[pos]))
        return false;
    std::uint64_t value = 0;
    while (pos < text.size() && IsAsciiDigit(text[pos]))
    {
        value = value * 10u + static_cast<std::uint64_t>(text[pos] - '0');
        if (value > 0xFFFFFFFFull)
            return false;
        ++pos;
    }
    outValue = static_cast<std::uint32_t>(value);
    return true;
}

bool TryParseViewIdTag(std::string_view passName, std::uint32_t& outViewId)
{
    // Match "[#123]", "[123]", "[Scene View#2]", "[Probe.12884901981#3]", "[View#2.Face0]", and ".View2".
    for (std::size_t i = 0; i < passName.size(); ++i)
    {
        if (passName[i] == '[')
        {
            const std::size_t close = passName.find(']', i + 1);
            if (close == std::string_view::npos)
                continue;

            std::size_t pos = i + 1;
            if (pos < close && passName[pos] == '#')
                ++pos;
            std::uint32_t parsed = 0;
            if (TryParseUnsigned(passName, pos, parsed) && pos == close)
            {
                outViewId = parsed;
                return true;
            }

            for (std::size_t hashPos = i + 1; hashPos < close; ++hashPos)
            {
                if (passName[hashPos] != '#')
                    continue;
                std::size_t idPos = hashPos + 1;
                if (TryParseUnsigned(passName, idPos, parsed) &&
                    (idPos == close || passName[idPos] == '.' ||
                     std::isspace(static_cast<unsigned char>(passName[idPos])) != 0))
                {
                    outViewId = parsed;
                    return true;
                }
            }
        }
        else if (passName[i] == '.' && EqualsIgnoreCaseAt(passName, i, ".View"))
        {
            std::size_t pos = i + 5;
            std::uint32_t parsed = 0;
            if (TryParseUnsigned(passName, pos, parsed) && (pos == passName.size() || !IsAsciiDigit(passName[pos])))
            {
                outViewId = parsed;
                return true;
            }
        }
    }
    return false;
}

float ProjectLiveBucketMs(float hostMs,
                          std::uint32_t passCount,
                          float bucketScale,
                          float resFactor,
                          bool isEncoderSpan,
                          bool sameAppleArch)
{
    const float perPassFloorMs = isEncoderSpan ? 0.06f : 0.015f;
    const float fixedMs =
        (passCount > 0u) ? std::min(hostMs, static_cast<float>(passCount) * perPassFloorMs) : 0.0f;
    const float scalableMs = std::max(0.0f, hostMs - fixedMs);
    const float overlapDiscount =
        (isEncoderSpan && !sameAppleArch) ? 0.72f : (isEncoderSpan ? 0.88f : 1.0f);
    return fixedMs * std::min(bucketScale, 1.0f) +
           scalableMs * overlapDiscount * bucketScale * resFactor;
}

} // namespace

const PlatformProfile* FindPlatformProfile(TargetPlatform platform)
{
    for (const PlatformProfile& profile : kProfiles)
    {
        if (profile.Platform == platform)
            return &profile;
    }
    return nullptr;
}

std::optional<Settings::DeviceTier> DeviceTierForTargetPlatform(TargetPlatform platform)
{
    switch (platform)
    {
    case TargetPlatform::None:
        return std::nullopt;
    case TargetPlatform::IOS:
    case TargetPlatform::IOS_iPhone12:
    case TargetPlatform::IOS_iPhone13:
    case TargetPlatform::IOS_iPhone14:
    case TargetPlatform::IOS_iPhone16Pro:
    case TargetPlatform::IOS_iPhone17Pro:
    case TargetPlatform::IOS_iPhone18Pro:
    case TargetPlatform::Android:
    case TargetPlatform::Android_GalaxyA55:
    case TargetPlatform::Android_Pixel8:
    case TargetPlatform::Android_Pixel9Pro:
    case TargetPlatform::Android_GalaxyS24Ultra:
    case TargetPlatform::Android_GalaxyS25Ultra:
    case TargetPlatform::Web:
        return Settings::DeviceTier::Mobile;
    case TargetPlatform::Android_AynThor:
    case TargetPlatform::Android_AynOdin2:
    case TargetPlatform::Android_AynOdin3:
        return Settings::DeviceTier::HandheldLow;
    case TargetPlatform::SteamDeck:
        return Settings::DeviceTier::Handheld;
    case TargetPlatform::SteamMachine:
    case TargetPlatform::DesktopLow:
    case TargetPlatform::AppleSilicon_M1:
        return Settings::DeviceTier::CompactDesktop;
    case TargetPlatform::AppleSilicon:
    case TargetPlatform::AppleSilicon_M2:
    case TargetPlatform::AppleSilicon_M4:
    case TargetPlatform::AppleSilicon_M5:
    case TargetPlatform::DesktopMid:
    case TargetPlatform::DesktopHigh:
    case TargetPlatform::Desktop_NvidiaRtx3060:
    case TargetPlatform::Desktop_NvidiaRtx4070:
    case TargetPlatform::Desktop_NvidiaRtx5070Ti:
    case TargetPlatform::Desktop_NvidiaRtx5090:
    case TargetPlatform::Desktop_AmdRx6600:
    case TargetPlatform::Desktop_AmdRx7800Xt:
    case TargetPlatform::Desktop_AmdRx9070Xt:
    case TargetPlatform::Desktop_AmdRx7900Xtx:
        return Settings::DeviceTier::Desktop;
    }
    return std::nullopt;
}

std::string_view PlatformId(TargetPlatform platform)
{
    if (const PlatformProfile* profile = FindPlatformProfile(platform))
        return profile->Id;
    return "none";
}

TargetPlatform ParsePlatformId(std::string_view id)
{
    for (const PlatformProfile& profile : kProfiles)
    {
        if (profile.Id == id)
            return profile.Platform;
    }
    return TargetPlatform::None;
}

const ResolutionPreset* FindResolutionPreset(TargetResolution resolution)
{
    for (const ResolutionPreset& preset : kResolutionPresets)
    {
        if (preset.Resolution == resolution)
            return &preset;
    }
    return nullptr;
}

TargetResolution DefaultResolutionForPlatform(TargetPlatform platform)
{
    switch (platform)
    {
    case TargetPlatform::SteamDeck:
    case TargetPlatform::IOS_iPhone17Pro:
    case TargetPlatform::IOS_iPhone18Pro:
    case TargetPlatform::Android_AynOdin3:
    case TargetPlatform::Android_GalaxyS25Ultra:
        return TargetResolution::P800;
    case TargetPlatform::IOS:
    case TargetPlatform::IOS_iPhone12:
    case TargetPlatform::IOS_iPhone13:
    case TargetPlatform::IOS_iPhone14:
    case TargetPlatform::IOS_iPhone16Pro:
    case TargetPlatform::Android:
    case TargetPlatform::Android_GalaxyA55:
    case TargetPlatform::Android_Pixel8:
    case TargetPlatform::Android_Pixel9Pro:
    case TargetPlatform::Android_GalaxyS24Ultra:
    case TargetPlatform::Android_AynThor:
    case TargetPlatform::Android_AynOdin2:
    case TargetPlatform::Web:
        return TargetResolution::P720;
    case TargetPlatform::SteamMachine:
    case TargetPlatform::AppleSilicon:
    case TargetPlatform::AppleSilicon_M1:
    case TargetPlatform::AppleSilicon_M2:
    case TargetPlatform::AppleSilicon_M4:
    case TargetPlatform::AppleSilicon_M5:
    case TargetPlatform::DesktopMid:
    case TargetPlatform::DesktopLow:
    case TargetPlatform::Desktop_NvidiaRtx3060:
    case TargetPlatform::Desktop_AmdRx6600:
    case TargetPlatform::None:
    default:
        return TargetResolution::P1080;
    case TargetPlatform::DesktopHigh:
    case TargetPlatform::Desktop_NvidiaRtx5070Ti:
    case TargetPlatform::Desktop_NvidiaRtx4070:
    case TargetPlatform::Desktop_AmdRx9070Xt:
    case TargetPlatform::Desktop_AmdRx7800Xt:
        return TargetResolution::P1440;
    case TargetPlatform::Desktop_NvidiaRtx5090:
    case TargetPlatform::Desktop_AmdRx7900Xtx:
        return TargetResolution::P2160;
    }
}

TargetResolution ResolveEffectiveResolution(TargetPlatform platform, TargetResolution requested)
{
    if (requested == TargetResolution::Native)
        return DefaultResolutionForPlatform(platform);
    return FindResolutionPreset(requested) ? requested : DefaultResolutionForPlatform(platform);
}

std::string_view ResolutionId(TargetResolution resolution)
{
    if (const ResolutionPreset* preset = FindResolutionPreset(resolution))
        return preset->Id;
    return "native";
}

TargetResolution ParseResolutionId(std::string_view id)
{
    for (const ResolutionPreset& preset : kResolutionPresets)
    {
        if (preset.Id == id)
            return preset.Resolution;
    }
    return TargetResolution::Native;
}

const UpscalingPreset* FindUpscalingPreset(TargetUpscaling upscaling)
{
    for (const UpscalingPreset& preset : kUpscalingPresets)
    {
        if (preset.Upscaling == upscaling)
            return &preset;
    }
    return nullptr;
}

Settings::PerformancePreference PerformancePreferenceForUpscaling(TargetUpscaling upscaling)
{
    switch (upscaling)
    {
    case TargetUpscaling::Native:
        return Settings::PerformancePreference::Auto;
    case TargetUpscaling::UltraQuality:
    case TargetUpscaling::Quality:
        return Settings::PerformancePreference::Quality;
    case TargetUpscaling::Balanced:
        return Settings::PerformancePreference::Balanced;
    case TargetUpscaling::Performance:
        return Settings::PerformancePreference::Performance;
    }
    return Settings::PerformancePreference::Auto;
}

std::string_view UpscalingId(TargetUpscaling upscaling)
{
    if (const UpscalingPreset* preset = FindUpscalingPreset(upscaling))
        return preset->Id;
    return "native";
}

TargetUpscaling ParseUpscalingId(std::string_view id)
{
    for (const UpscalingPreset& preset : kUpscalingPresets)
    {
        if (preset.Id == id)
            return preset.Upscaling;
    }
    return TargetUpscaling::Native;
}

std::string_view BudgetScopeId(BudgetScope scope)
{
    return scope == BudgetScope::GameView ? "game_view" : "whole_scene";
}

BudgetScope ParseBudgetScopeId(std::string_view id)
{
    return id == "game_view" ? BudgetScope::GameView : BudgetScope::WholeScene;
}

int SnapTargetFps(int fps)
{
    const int clamped = std::clamp(fps, kMinTargetFps, kMaxTargetFps);
    int best = kTargetFpsStops.front();
    int bestDistance = std::abs(clamped - best);
    for (const int stop : kTargetFpsStops)
    {
        const int distance = std::abs(clamped - stop);
        if (distance < bestDistance || (distance == bestDistance && stop > best))
        {
            best = stop;
            bestDistance = distance;
        }
    }
    return best;
}

int TargetFpsStopIndex(int fps)
{
    const int snapped = SnapTargetFps(fps);
    for (std::size_t i = 0; i < kTargetFpsStops.size(); ++i)
    {
        if (kTargetFpsStops[i] == snapped)
            return static_cast<int>(i);
    }
    return 0;
}

int TargetFpsForStopIndex(int index)
{
    const int clamped = std::clamp(index, 0, static_cast<int>(kTargetFpsStops.size()) - 1);
    return kTargetFpsStops[static_cast<std::size_t>(clamped)];
}

int ClampTargetFps(int fps)
{
    return SnapTargetFps(fps);
}

bool IsEditorOverheadRenderPass(std::string_view passName)
{
    if (passName.empty())
        return false;

    static constexpr std::array<std::string_view, 25> kExcludedSubstrings = {{
        "EditorUI",
        "Editor.",
        "ImGui",
        "Gizmo",
        "SceneGrid",
        "EditorGrid",
        "Thumbnail",
        "Preview",
        "FinalComposite",
        "FinalSRGBEncode",
        "UI Overlay",
        ".Finalized",
        "Picking",
        "Selection",
        "Outline",
        "DebugOverlay",
        "SwapchainBlit",
        "Markup",
        "NoCameraClear",
        "VideoPlayer",
        "GraphPreview",
        "MaterialPreview",
        "AssetPreview",
        "IconAtlas",
        "FontAtlas",
    }};
    for (std::string_view pattern : kExcludedSubstrings)
    {
        if (ContainsIgnoreCase(passName, pattern))
            return true;
    }

    if (ContainsIgnoreCase(passName, "ViewPresentationSnapshot"))
        return true;

    return ContainsTokenPrefixIgnoreCase(passName, "UI.") ||
           ContainsTokenPrefixIgnoreCase(passName, "SV.");
}

bool IsPassForTargetWorldView(std::string_view passName,
                              std::uint32_t targetViewId,
                              bool targetIsGameView)
{
    if (IsEditorOverheadRenderPass(passName))
        return false;

    std::uint32_t parsedViewId = 0;
    if (targetViewId != 0 && TryParseViewIdTag(passName, parsedViewId) && parsedViewId != targetViewId)
        return false;

    const bool hasSceneView = ContainsIgnoreCase(passName, "Scene View");
    const bool hasGameView = ContainsIgnoreCase(passName, "Game View");
    if (targetIsGameView && hasSceneView && !hasGameView)
        return false;
    if (!targetIsGameView && hasGameView && !hasSceneView)
        return false;

    return true;
}

GpuArchitectureClass PlatformGpuArchitecture(TargetPlatform platform)
{
    if (platform == TargetPlatform::SteamDeck)
        return GpuArchitectureClass::HandheldImmediate;
    if (platform == TargetPlatform::Web)
        return GpuArchitectureClass::WebGpu;
    if (IsIosPlatform(platform) || IsAndroidPlatform(platform))
        return GpuArchitectureClass::MobileTbdr;
    switch (platform)
    {
    case TargetPlatform::AppleSilicon:
    case TargetPlatform::AppleSilicon_M1:
    case TargetPlatform::AppleSilicon_M2:
    case TargetPlatform::AppleSilicon_M4:
    case TargetPlatform::AppleSilicon_M5:
        return GpuArchitectureClass::AppleTbdr;
    default:
        return GpuArchitectureClass::DesktopImmediate;
    }
}

ResolutionScalingSlopes ResolutionSlopesForArchitecture(GpuArchitectureClass architecture)
{
    switch (architecture)
    {
    case GpuArchitectureClass::AppleTbdr:
        return {0.70f, 0.45f};
    case GpuArchitectureClass::HandheldImmediate:
        return {0.84f, 0.54f};
    case GpuArchitectureClass::MobileTbdr:
        return {0.74f, 0.48f};
    case GpuArchitectureClass::WebGpu:
        return {0.72f, 0.46f};
    case GpuArchitectureClass::DesktopImmediate:
    default:
        return {0.80f, 0.50f};
    }
}

GpuBucketThroughputs TargetPlatformBucketThroughputs(TargetPlatform platform)
{
    const PlatformProfile* profile = FindPlatformProfile(platform);
    if (!profile)
        return {};
    const PlatformProfile& deck = kProfiles[0];
    const auto clampBucket = [](float v) { return std::clamp(v, 0.25f, 20.0f); };
    const float geom = profile->TrianglesPerMs / deck.TrianglesPerMs;
    const float shadows =
        0.5f * (deck.ShadowCascadeMs / profile->ShadowCascadeMs) +
        0.5f * (deck.ActiveLightMs / profile->ActiveLightMs);
    const float draws =
        0.5f * (profile->DrawCallsPerMs / deck.DrawCallsPerMs) +
        0.5f * (deck.RenderPassMs / profile->RenderPassMs);
    const float postRefl =
        0.5f * (deck.PostProcessVolumeMs / profile->PostProcessVolumeMs) +
        0.5f * (deck.PlanarReflectionMs / profile->PlanarReflectionMs);
    return {
        clampBucket(geom),
        clampBucket(shadows),
        clampBucket(draws),
        clampBucket(postRefl),
    };
}

GpuArchitectureClass EstimateHostGpuArchitecture(std::string_view hardwareDescription)
{
    if (hardwareDescription.empty())
        return GpuArchitectureClass::DesktopImmediate;
    if (ContainsIgnoreCase(hardwareDescription, "VanGogh") ||
        ContainsIgnoreCase(hardwareDescription, "Van Gogh") ||
        ContainsIgnoreCase(hardwareDescription, "Steam Deck") ||
        ContainsIgnoreCase(hardwareDescription, "Custom GPU 0405") ||
        ContainsIgnoreCase(hardwareDescription, "Custom GPU 0932") ||
        ContainsIgnoreCase(hardwareDescription, "Sephiroth"))
    {
        return GpuArchitectureClass::HandheldImmediate;
    }
    if (ContainsIgnoreCase(hardwareDescription, "Adreno") ||
        ContainsIgnoreCase(hardwareDescription, "Mali") ||
        ContainsIgnoreCase(hardwareDescription, "Xclipse") ||
        ContainsIgnoreCase(hardwareDescription, "Apple A1") ||
        ContainsIgnoreCase(hardwareDescription, "Apple A2"))
    {
        return GpuArchitectureClass::MobileTbdr;
    }
    if (ContainsIgnoreCase(hardwareDescription, "Apple") ||
        ContainsTokenPrefixIgnoreCase(hardwareDescription, "M1") ||
        ContainsTokenPrefixIgnoreCase(hardwareDescription, "M2") ||
        ContainsTokenPrefixIgnoreCase(hardwareDescription, "M3") ||
        ContainsTokenPrefixIgnoreCase(hardwareDescription, "M4") ||
        ContainsTokenPrefixIgnoreCase(hardwareDescription, "M5"))
    {
        return GpuArchitectureClass::AppleTbdr;
    }
    if (ContainsIgnoreCase(hardwareDescription, "WebGPU"))
        return GpuArchitectureClass::WebGpu;
    return GpuArchitectureClass::DesktopImmediate;
}

float EstimateHostRelativeGpuThroughput(std::string_view hardwareDescription)
{
    if (hardwareDescription.empty())
        return 1.0f;

    // NVIDIA GeForce / RTX / GTX
    if (ContainsIgnoreCase(hardwareDescription, "5090")) return 12.50f;
    if (ContainsIgnoreCase(hardwareDescription, "5080")) return 9.50f;
    if (ContainsIgnoreCase(hardwareDescription, "5070 Ti") ||
        ContainsIgnoreCase(hardwareDescription, "5070Ti")) return 7.20f;
    if (ContainsIgnoreCase(hardwareDescription, "5070")) return 5.80f;
    if (ContainsIgnoreCase(hardwareDescription, "4090")) return 10.00f;
    if (ContainsIgnoreCase(hardwareDescription, "4080")) return 7.80f;
    if (ContainsIgnoreCase(hardwareDescription, "4070 Ti") ||
        ContainsIgnoreCase(hardwareDescription, "4070Ti")) return 6.40f;
    if (ContainsIgnoreCase(hardwareDescription, "4070")) return 5.40f;
    if (ContainsIgnoreCase(hardwareDescription, "4060 Ti") ||
        ContainsIgnoreCase(hardwareDescription, "4060Ti")) return 3.80f;
    if (ContainsIgnoreCase(hardwareDescription, "4060")) return 3.00f;
    if (ContainsIgnoreCase(hardwareDescription, "3090")) return 5.80f;
    if (ContainsIgnoreCase(hardwareDescription, "3080")) return 5.00f;
    if (ContainsIgnoreCase(hardwareDescription, "3070")) return 3.80f;
    if (ContainsIgnoreCase(hardwareDescription, "3060")) return 2.95f;
    if (ContainsIgnoreCase(hardwareDescription, "RTX")) return 4.00f;
    if (ContainsIgnoreCase(hardwareDescription, "GTX")) return 1.50f;

    // AMD Steam Deck / Radeon RX
    if (ContainsIgnoreCase(hardwareDescription, "VanGogh") ||
        ContainsIgnoreCase(hardwareDescription, "Van Gogh") ||
        ContainsIgnoreCase(hardwareDescription, "Steam Deck") ||
        ContainsIgnoreCase(hardwareDescription, "Custom GPU 0405") ||
        ContainsIgnoreCase(hardwareDescription, "Custom GPU 0932") ||
        ContainsIgnoreCase(hardwareDescription, "Sephiroth"))
    {
        return 1.00f;
    }
    if (ContainsIgnoreCase(hardwareDescription, "9070 XT") ||
        ContainsIgnoreCase(hardwareDescription, "9070XT")) return 6.90f;
    if (ContainsIgnoreCase(hardwareDescription, "9070")) return 5.60f;
    if (ContainsIgnoreCase(hardwareDescription, "7900 XTX") ||
        ContainsIgnoreCase(hardwareDescription, "7900XTX")) return 7.60f;
    if (ContainsIgnoreCase(hardwareDescription, "7900 XT") ||
        ContainsIgnoreCase(hardwareDescription, "7900XT")) return 6.50f;
    if (ContainsIgnoreCase(hardwareDescription, "7800 XT") ||
        ContainsIgnoreCase(hardwareDescription, "7800XT")) return 5.10f;
    if (ContainsIgnoreCase(hardwareDescription, "7700 XT") ||
        ContainsIgnoreCase(hardwareDescription, "7700XT")) return 4.20f;
    if (ContainsIgnoreCase(hardwareDescription, "7600")) return 3.20f;
    if (ContainsIgnoreCase(hardwareDescription, "6900")) return 5.00f;
    if (ContainsIgnoreCase(hardwareDescription, "6800")) return 4.30f;
    if (ContainsIgnoreCase(hardwareDescription, "6700")) return 3.60f;
    if (ContainsIgnoreCase(hardwareDescription, "6600")) return 2.95f;
    if (ContainsIgnoreCase(hardwareDescription, "RX ")) return 3.50f;
    if (ContainsIgnoreCase(hardwareDescription, "Radeon")) return 1.50f;

    // Apple Silicon M1–M5
    const bool isUltra = ContainsIgnoreCase(hardwareDescription, "Ultra");
    const bool isMax = ContainsIgnoreCase(hardwareDescription, "Max");
    const bool isPro = ContainsIgnoreCase(hardwareDescription, "Pro");
    if (ContainsTokenPrefixIgnoreCase(hardwareDescription, "M5"))
        return isUltra ? 8.50f : (isMax ? 6.00f : (isPro ? 4.20f : 2.80f));
    if (ContainsTokenPrefixIgnoreCase(hardwareDescription, "M4"))
        return isUltra ? 7.20f : (isMax ? 5.20f : (isPro ? 3.60f : 2.30f));
    if (ContainsTokenPrefixIgnoreCase(hardwareDescription, "M3"))
        return isUltra ? 6.20f : (isMax ? 4.50f : (isPro ? 3.10f : 1.90f));
    if (ContainsTokenPrefixIgnoreCase(hardwareDescription, "M2"))
        return isUltra ? 5.00f : (isMax ? 3.60f : (isPro ? 2.40f : 1.50f));
    if (ContainsTokenPrefixIgnoreCase(hardwareDescription, "M1"))
        return isUltra ? 4.00f : (isMax ? 2.90f : (isPro ? 1.90f : 1.20f));
    if (ContainsIgnoreCase(hardwareDescription, "Apple"))
        return 2.00f;

    // Intel Arc / integrated
    if (ContainsIgnoreCase(hardwareDescription, "B580")) return 3.60f;
    if (ContainsIgnoreCase(hardwareDescription, "A770")) return 3.20f;
    if (ContainsIgnoreCase(hardwareDescription, "A750")) return 2.80f;
    if (ContainsTokenPrefixIgnoreCase(hardwareDescription, "Arc")) return 2.00f;
    if (ContainsIgnoreCase(hardwareDescription, "Iris") ||
        ContainsIgnoreCase(hardwareDescription, "UHD"))
    {
        return 0.80f;
    }

    return 1.00f;
}

GpuBucketThroughputs EstimateHostGpuThroughputs(std::string_view hardwareDescription)
{
    if (hardwareDescription.empty())
        return {};

    const float base = std::clamp(EstimateHostRelativeGpuThroughput(hardwareDescription), 0.25f, 16.0f);
    const GpuArchitectureClass arch = EstimateHostGpuArchitecture(hardwareDescription);
    const auto clampBucket = [](float v) { return std::clamp(v, 0.25f, 20.0f); };

    if (arch == GpuArchitectureClass::HandheldImmediate)
        return {1.0f, 1.0f, 1.0f, 1.0f};

    if (arch == GpuArchitectureClass::AppleTbdr)
    {
        return {
            clampBucket(base * 1.20f),
            clampBucket(base * 1.30f),
            clampBucket(std::pow(base, 0.72f)),
            clampBucket(base * 1.12f),
        };
    }

    if (arch == GpuArchitectureClass::DesktopImmediate)
    {
        const bool wideBus =
            ContainsIgnoreCase(hardwareDescription, "5090") ||
            ContainsIgnoreCase(hardwareDescription, "5080") ||
            ContainsIgnoreCase(hardwareDescription, "5070 Ti") ||
            ContainsIgnoreCase(hardwareDescription, "5070Ti") ||
            ContainsIgnoreCase(hardwareDescription, "4090") ||
            ContainsIgnoreCase(hardwareDescription, "4080") ||
            ContainsIgnoreCase(hardwareDescription, "7900 XTX") ||
            ContainsIgnoreCase(hardwareDescription, "7900XTX") ||
            ContainsIgnoreCase(hardwareDescription, "7900 XT") ||
            ContainsIgnoreCase(hardwareDescription, "7900XT") ||
            ContainsIgnoreCase(hardwareDescription, "9070 XT") ||
            ContainsIgnoreCase(hardwareDescription, "9070XT") ||
            ContainsIgnoreCase(hardwareDescription, "7800 XT") ||
            ContainsIgnoreCase(hardwareDescription, "7800XT");

        const bool isNvidia =
            ContainsIgnoreCase(hardwareDescription, "NVIDIA") ||
            ContainsIgnoreCase(hardwareDescription, "GeForce") ||
            ContainsIgnoreCase(hardwareDescription, "RTX") ||
            ContainsIgnoreCase(hardwareDescription, "GTX");
        const bool isAmd =
            ContainsIgnoreCase(hardwareDescription, "AMD") ||
            ContainsIgnoreCase(hardwareDescription, "Radeon") ||
            ContainsIgnoreCase(hardwareDescription, "RX ");

        if (isNvidia)
        {
            return {
                clampBucket(base * 1.06f),
                clampBucket(base * 1.05f),
                clampBucket(std::pow(base, 0.75f)),
                clampBucket(base * (wideBus ? 1.02f : 0.92f)),
            };
        }
        if (isAmd)
        {
            return {
                clampBucket(base * 1.08f),
                clampBucket(base * 0.96f),
                clampBucket(std::pow(base, 0.75f)),
                clampBucket(base * (wideBus ? 1.06f : 0.92f)),
            };
        }
        return {
            clampBucket(base),
            clampBucket(base * 0.95f),
            clampBucket(std::pow(base, 0.75f)),
            clampBucket(base * 0.95f),
        };
    }

    return {
        clampBucket(base),
        clampBucket(base * 0.95f),
        clampBucket(std::pow(base, 0.78f)),
        clampBucket(base),
    };
}

float ComputeLiveGpuBlendWeight(GpuArchitectureClass hostArch,
                                float hostThroughput,
                                GpuArchitectureClass targetArch,
                                float targetThroughput)
{
    const float h = std::clamp(hostThroughput > 0.0f ? hostThroughput : 1.0f, 0.25f, 16.0f);
    const float t = std::clamp(targetThroughput > 0.0f ? targetThroughput : 1.0f, 0.25f, 16.0f);
    const float ratio = std::max(h / t, t / h);
    const float archPenalty = (hostArch == targetArch) ? 0.0f : 0.10f;
    return std::clamp(0.65f - 0.14f * std::log2(ratio) - archPenalty, 0.20f, 0.65f);
}

float TargetPlatformRelativeCpuThroughput(TargetPlatform platform)
{
    const PlatformProfile* profile = FindPlatformProfile(platform);
    if (!profile)
        return 1.0f;
    const PlatformProfile& deck = kProfiles[0];
    const float physRatio = profile->PhysicsBodyPerHundredMs > 0.0f
        ? (deck.PhysicsBodyPerHundredMs / profile->PhysicsBodyPerHundredMs)
        : 1.0f;
    const float entRatio = profile->EntityPerThousandMs > 0.0f
        ? (deck.EntityPerThousandMs / profile->EntityPerThousandMs)
        : 1.0f;
    return std::clamp(0.5f * physRatio + 0.5f * entRatio, 0.35f, 4.0f);
}

float EstimateHostRelativeCpuThroughput(std::string_view cpuBrand)
{
    if (cpuBrand.empty())
        return 1.0f;

    // Handheld APUs (Steam Deck LCD/OLED anchor = 1.00)
    if (ContainsIgnoreCase(cpuBrand, "VanGogh") ||
        ContainsIgnoreCase(cpuBrand, "Van Gogh") ||
        ContainsIgnoreCase(cpuBrand, "Custom APU 0405") ||
        ContainsIgnoreCase(cpuBrand, "Custom APU 0932") ||
        ContainsIgnoreCase(cpuBrand, "Sephiroth") ||
        ContainsIgnoreCase(cpuBrand, "Aerith") ||
        ContainsIgnoreCase(cpuBrand, "Steam Deck"))
    {
        return 1.00f;
    }

    // Steam Machine (AMD Zen 4 custom APU)
    if (ContainsIgnoreCase(cpuBrand, "Custom CPU 1772"))
        return 2.25f;

    // Apple Silicon M1–M5
    const bool isUltra = ContainsIgnoreCase(cpuBrand, "Ultra");
    const bool isMax = ContainsIgnoreCase(cpuBrand, "Max");
    const bool isPro = ContainsIgnoreCase(cpuBrand, "Pro");
    if (ContainsTokenPrefixIgnoreCase(cpuBrand, "M5"))
        return isUltra ? 3.30f : (isMax ? 3.10f : (isPro ? 2.95f : 2.85f));
    if (ContainsTokenPrefixIgnoreCase(cpuBrand, "M4"))
        return isUltra ? 2.95f : (isMax ? 2.75f : (isPro ? 2.65f : 2.55f));
    if (ContainsTokenPrefixIgnoreCase(cpuBrand, "M3"))
        return isUltra ? 2.55f : (isMax ? 2.45f : (isPro ? 2.30f : 2.20f));
    if (ContainsTokenPrefixIgnoreCase(cpuBrand, "M2"))
        return isUltra ? 2.15f : (isMax ? 2.05f : (isPro ? 1.95f : 1.85f));
    if (ContainsTokenPrefixIgnoreCase(cpuBrand, "M1"))
        return isUltra ? 1.90f : (isMax ? 1.80f : (isPro ? 1.70f : 1.60f));
    if (ContainsIgnoreCase(cpuBrand, "Apple"))
        return 2.00f;

    // AMD Ryzen 9000 / 7000 / 5000
    if (ContainsIgnoreCase(cpuBrand, "9950")) return 3.00f;
    if (ContainsIgnoreCase(cpuBrand, "9900")) return 2.85f;
    if (ContainsIgnoreCase(cpuBrand, "9800")) return 2.85f;
    if (ContainsIgnoreCase(cpuBrand, "9700")) return 2.75f;
    if (ContainsIgnoreCase(cpuBrand, "9600")) return 2.65f;
    if (ContainsIgnoreCase(cpuBrand, "7950")) return 2.65f;
    if (ContainsIgnoreCase(cpuBrand, "7900")) return 2.55f;
    if (ContainsIgnoreCase(cpuBrand, "7800")) return 2.50f;
    if (ContainsIgnoreCase(cpuBrand, "7700")) return 2.40f;
    if (ContainsIgnoreCase(cpuBrand, "7600")) return 2.30f;
    if (ContainsIgnoreCase(cpuBrand, "5950")) return 2.05f;
    if (ContainsIgnoreCase(cpuBrand, "5900")) return 2.00f;
    if (ContainsIgnoreCase(cpuBrand, "5800")) return 1.95f;
    if (ContainsIgnoreCase(cpuBrand, "5700")) return 1.90f;
    if (ContainsIgnoreCase(cpuBrand, "5600")) return 1.85f;
    if (ContainsIgnoreCase(cpuBrand, "Ryzen")) return 1.80f;

    // Intel Core Ultra / 12th–14th gen / Xeon
    if (ContainsIgnoreCase(cpuBrand, "Ultra 9")) return 2.55f;
    if (ContainsIgnoreCase(cpuBrand, "Ultra 7")) return 2.30f;
    if (ContainsIgnoreCase(cpuBrand, "Ultra 5")) return 1.95f;
    if (ContainsIgnoreCase(cpuBrand, "14900")) return 2.70f;
    if (ContainsIgnoreCase(cpuBrand, "14700")) return 2.55f;
    if (ContainsIgnoreCase(cpuBrand, "14600")) return 2.40f;
    if (ContainsIgnoreCase(cpuBrand, "13900")) return 2.60f;
    if (ContainsIgnoreCase(cpuBrand, "13700")) return 2.45f;
    if (ContainsIgnoreCase(cpuBrand, "13600")) return 2.30f;
    if (ContainsIgnoreCase(cpuBrand, "12900")) return 2.30f;
    if (ContainsIgnoreCase(cpuBrand, "12700")) return 2.20f;
    if (ContainsIgnoreCase(cpuBrand, "12600")) return 2.05f;
    if (ContainsIgnoreCase(cpuBrand, "i9")) return 2.10f;
    if (ContainsIgnoreCase(cpuBrand, "i7")) return 1.85f;
    if (ContainsIgnoreCase(cpuBrand, "i5")) return 1.55f;
    if (ContainsIgnoreCase(cpuBrand, "Xeon")) return 2.00f;

    return 1.00f;
}

std::uint64_t EstimateGaussianSplatGpuBufferBytes(std::size_t splatCount, std::uint32_t shDegree)
{
    if (splatCount == 0)
        return 0;
    // Matches GaussianSplattingNode.cpp: GaussianRawGPU (64 B) + ProjectedSplatGPU (48 B)
    // + radix sort keys/values ping-pong (16 B) = 128 B base per splat.
    constexpr std::uint64_t kBaseBytesPerSplat = 128ull;
    std::uint64_t shRestBytes = 0ull;
    if (shDegree >= 3u)
        shRestBytes = 180ull; // 15 coeffs * 3 RGB * 4 B
    else if (shDegree == 2u)
        shRestBytes = 96ull;  // 8 coeffs * 3 RGB * 4 B
    else if (shDegree == 1u)
        shRestBytes = 36ull;  // 3 coeffs * 3 RGB * 4 B
    return static_cast<std::uint64_t>(splatCount) * (kBaseBytesPerSplat + shRestBytes);
}

std::uint64_t EstimatePlayerRenderTargetVramBytes(const PerformanceBudgetSample& sample)
{
    constexpr std::uint64_t kMiB = 1024ull * 1024ull;
    const bool isEmptyScene =
        sample.MeshRendererCount == 0 && sample.SkinnedMeshCount == 0 && sample.PostProcessVolumeCount == 0;
    std::uint64_t mib = isEmptyScene ? 32ull : 64ull;
    if (sample.PostProcessVolumeCount > 0)
        mib += 16ull;
    mib += 12ull * static_cast<std::uint64_t>(sample.DirectionalShadowCascades);
    mib += 6ull * static_cast<std::uint64_t>(sample.PunctualShadowLightCount);
    mib += 32ull * static_cast<std::uint64_t>(sample.DdgiVolumeCount);
    mib += 16ull * static_cast<std::uint64_t>(sample.PlanarReflectionCount);
    mib += 8ull * static_cast<std::uint64_t>(sample.ReflectionProbeCount);
    return mib * kMiB;
}

PerformanceBudgetReport EvaluatePerformanceBudget(TargetPlatform platform,
                                                  int targetFps,
                                                  const PerformanceBudgetSample& sample,
                                                  TargetResolution resolution,
                                                  TargetUpscaling upscaling,
                                                  BudgetScope scope)
{
    PerformanceBudgetReport report;
    report.Platform = platform;
    report.Scope = scope;
    report.UsedGameCamera = (scope == BudgetScope::GameView && sample.HasActiveGameCamera);
    report.GameCameraName = sample.GameCameraName;
    report.RequestedResolution = resolution;
    report.EffectiveResolution = ResolveEffectiveResolution(platform, resolution);
    if (const ResolutionPreset* effectivePreset = FindResolutionPreset(report.EffectiveResolution))
    {
        report.ResolutionWidth = effectivePreset->Width;
        report.ResolutionHeight = effectivePreset->Height;
    }
    const UpscalingPreset* upscalingPreset = FindUpscalingPreset(upscaling);
    if (!upscalingPreset)
        upscalingPreset = &kUpscalingPresets[0];
    report.Upscaling = upscalingPreset->Upscaling;
    report.RenderScale = upscalingPreset->RenderScale;
    if (report.UsedGameCamera && sample.GameCameraRenderScale > 0.0f)
        report.RenderScale = std::clamp(report.RenderScale * sample.GameCameraRenderScale, 0.25f, 2.0f);
    report.InternalWidth = std::max<std::uint32_t>(
        1u, static_cast<std::uint32_t>(std::lround(static_cast<double>(report.ResolutionWidth) * report.RenderScale)));
    report.InternalHeight = std::max<std::uint32_t>(
        1u, static_cast<std::uint32_t>(std::lround(static_cast<double>(report.ResolutionHeight) * report.RenderScale)));

    report.TargetFps = ClampTargetFps(targetFps);
    report.BudgetMs = 1000.0f / static_cast<float>(report.TargetFps);
    report.TopHeavyMeshes = sample.TopHeavyMeshes;

    const PlatformProfile* profile = FindPlatformProfile(platform);
    if (!profile)
        return report;

    const ResolutionPreset* nativePreset = FindResolutionPreset(DefaultResolutionForPlatform(platform));
    const double nativePixels = (nativePreset && nativePreset->Width > 0 && nativePreset->Height > 0)
        ? static_cast<double>(nativePreset->Width) * static_cast<double>(nativePreset->Height)
        : 1920.0 * 1080.0;
    const double internalPixels = (report.InternalWidth > 0 && report.InternalHeight > 0)
        ? static_cast<double>(report.InternalWidth) * static_cast<double>(report.InternalHeight)
        : nativePixels;
    const float pixelScale = std::clamp(static_cast<float>(internalPixels / nativePixels), 0.15f, 10.0f);
    const GpuArchitectureClass targetArch = PlatformGpuArchitecture(platform);
    const ResolutionScalingSlopes targetSlopes = ResolutionSlopesForArchitecture(targetArch);
    const float pixelBoundFactor =
        (1.0f - targetSlopes.PixelBoundSlope) + targetSlopes.PixelBoundSlope * pixelScale;
    const float shadingFactor =
        (1.0f - targetSlopes.ShadingSlope) + targetSlopes.ShadingSlope * pixelScale;

    // 1. Geometry & Meshes
    float geometryMs =
        (static_cast<float>(sample.EstimatedSceneTriangles) / profile->TrianglesPerMs +
         static_cast<float>(sample.SkinnedMeshCount) * profile->SkinnedMeshMs) *
            shadingFactor +
        static_cast<float>(sample.GaussianSplatCount) * profile->GaussianSplatMs * pixelBoundFactor;
    std::string geometryTip;
    if (sample.HighPolyMeshesWithoutLodCount > 0)
    {
        geometryTip = std::format(
            "Enable Auto-LOD or import lower LODs on {} high-poly mesh(es) without LODs, and simplify dense geometry.",
            sample.HighPolyMeshesWithoutLodCount);
    }
    else if (sample.GaussianSplatCount > 0)
    {
        geometryTip = "Reduce Gaussian splat count or max SH degree, and enable mesh LODs on dense assets.";
    }
    else
    {
        geometryTip = "Merge static background meshes, tighten LOD transition distances, or lower submesh triangle density.";
    }
    const std::string geometryMetrics = std::format(
        "{} tris · {} meshes · {} skinned",
        FormatCount(sample.EstimatedSceneTriangles),
        sample.MeshRendererCount,
        sample.SkinnedMeshCount);

    // 2. Shadows & Lighting
    const float shadowCasterScale = sample.ShadowCastingMeshCount == 0u
        ? 0.12f
        : std::clamp(0.30f + 0.70f * (static_cast<float>(sample.ShadowCastingMeshCount) / 20.0f), 0.30f, 1.0f);
    const float shadowMapMs =
        (static_cast<float>(sample.DirectionalShadowCascades) * profile->ShadowCascadeMs +
         static_cast<float>(sample.PunctualShadowLightCount) * profile->PunctualShadowLightMs) *
            shadowCasterScale +
        (static_cast<float>(sample.ShadowCastingMeshCount) / 100.0f) * profile->ShadowCasterPerHundredMs;
    const float screenLightingMs =
        (static_cast<float>(sample.ActiveLightCount) * profile->ActiveLightMs +
         static_cast<float>(sample.DdgiVolumeCount) * profile->DdgiVolumeMs) *
        shadingFactor;
    // Shadow map rasterization uses fixed atlas resolution; only the screen-space shadow resolve (~15%) scales with viewport pixels.
    float shadowsLightingMs = shadowMapMs * (0.85f + 0.15f * shadingFactor) + screenLightingMs;
    std::string shadowsTip;
    if (sample.PunctualShadowLightCount > 0)
    {
        shadowsTip = std::format(
            "Disable CastsShadows on {} punctual light(s) or drop their ShadowResolutionTier to Low (256).",
            sample.PunctualShadowLightCount);
    }
    else if (sample.DirectionalShadowCascades > 2)
    {
        shadowsTip = std::format(
            "Reduce directional CascadeCount from {} to 2–3 and set small props' ShadowCasting to Off.",
            sample.DirectionalShadowCascades);
    }
    else if (sample.DdgiVolumeCount > 0)
    {
        shadowsTip = "Use Half/Quarter DDGI glossy resolve scale or fewer dynamic probe updates, and disable shadows on small meshes.";
    }
    else
    {
        shadowsTip = "Disable ShadowCasting on small props and reduce active overlapping lights.";
    }
    const std::string shadowsMetrics = std::format(
        "{} lights · {} dir cascades · {} punctual shadow · {} casters",
        sample.ActiveLightCount,
        sample.DirectionalShadowCascades,
        sample.PunctualShadowLightCount,
        sample.ShadowCastingMeshCount);

    // 3. Draw Calls & Passes
    const std::uint32_t effectiveDrawCalls = std::max(sample.DrawCalls, sample.MeshRendererCount);
    // Deduct the baseline empty-frame pass/barrier skeleton already folded into BaselineFrameMs.
    constexpr std::uint32_t kBaselineEmptyPasses = 42u;
    constexpr std::uint32_t kBaselineEmptyBarriers = 104u;
    const std::uint32_t incrementalPasses =
        sample.RenderPasses > kBaselineEmptyPasses ? (sample.RenderPasses - kBaselineEmptyPasses) : 0u;
    const std::uint32_t incrementalBarriers =
        sample.RenderBarriers > kBaselineEmptyBarriers ? (sample.RenderBarriers - kBaselineEmptyBarriers) : 0u;
    float drawPassesMs =
        profile->BaselineFrameMs * pixelBoundFactor +
        static_cast<float>(effectiveDrawCalls) / profile->DrawCallsPerMs +
        static_cast<float>(incrementalPasses) * profile->RenderPassMs +
        static_cast<float>(incrementalBarriers) * profile->BarrierMs +
        static_cast<float>(sample.DecalCount) * profile->DecalMs * pixelBoundFactor;
    const std::string drawMetrics = std::format(
        "{} draws · {} passes · {} decals",
        effectiveDrawCalls,
        sample.RenderPasses,
        sample.DecalCount);
    const std::string drawTip = sample.DecalCount > 8
        ? "Consolidate materials to increase instancing, merge static geometry, and limit overlapping decals."
        : "Batch meshes sharing materials, enable GPU instancing, and trim optional render passes.";

    // 4. Post-Process & Reflections
    const float upscalePassMs =
        report.RenderScale < 0.999f ? (0.40f / std::max(0.25f, profile->RelativeGpuThroughput)) : 0.0f;
    float postReflMs =
        (static_cast<float>(sample.PostProcessVolumeCount) * profile->PostProcessVolumeMs +
         static_cast<float>(sample.PlanarReflectionCount) * profile->PlanarReflectionMs +
         static_cast<float>(sample.ReflectionProbeCount) * profile->ReflectionProbeMs +
         static_cast<float>(sample.ForestStandCount) * profile->ForestStandMs) *
            pixelBoundFactor +
        upscalePassMs;
    std::string postReflTip;
    if (sample.PlanarReflectionCount > 0)
    {
        postReflTip = std::format(
            "Lower ResolutionScale on {} planar reflection(s) or replace them with baked reflection probes.",
            sample.PlanarReflectionCount);
    }
    else if (pixelScale > 1.15f)
    {
        postReflTip = std::format(
            "Lower render resolution from {}x{} or choose Quality/Balanced upscaling to cut pixel fillrate.",
            report.ResolutionWidth,
            report.ResolutionHeight);
    }
    else if (sample.ForestStandCount > 0)
    {
        postReflTip = "Lower ForestStand NearMeshBudget or DetailDistance so distant trees stay on impostor cards.";
    }
    else
    {
        postReflTip = "Merge overlapping PostProcessVolumes and keep expensive screen-space effects disabled when unneeded.";
    }
    const std::string postReflMetrics = std::format(
        "{} post volumes · {} planar · {} probes · {} forest stands",
        sample.PostProcessVolumeCount,
        sample.PlanarReflectionCount,
        sample.ReflectionProbeCount,
        sample.ForestStandCount);

    // Blend live GPU pass timings using architecture-aware slopes, per-bucket scaling, and adaptive weight
    if (sample.LiveGpu.HasValidTimings)
    {
        const float hostThroughput = std::clamp(
            sample.LiveGpu.HostRelativeGpuThroughput > 0.0f ? sample.LiveGpu.HostRelativeGpuThroughput : 1.0f,
            0.25f, 16.0f);
        const float targetThroughput = std::clamp(profile->RelativeGpuThroughput, 0.25f, 16.0f);
        const float throughputScale = hostThroughput / targetThroughput;

        float geomScale = throughputScale;
        float shadowScale = throughputScale;
        float drawScale = throughputScale;
        float postReflScale = throughputScale;
        float liveWeight = 0.50f;
        if (sample.LiveGpu.HasHostHardwareProfile)
        {
            const GpuBucketThroughputs targetBuckets = TargetPlatformBucketThroughputs(platform);
            const GpuBucketThroughputs& hostBuckets = sample.LiveGpu.HostBucketThroughputs;
            geomScale = std::clamp(hostBuckets.Geometry / targetBuckets.Geometry, 0.04f, 40.0f);
            shadowScale = std::clamp(hostBuckets.ShadowsLighting / targetBuckets.ShadowsLighting, 0.04f, 40.0f);
            drawScale = std::clamp(hostBuckets.DrawPasses / targetBuckets.DrawPasses, 0.04f, 40.0f);
            postReflScale = std::clamp(hostBuckets.PostReflections / targetBuckets.PostReflections, 0.04f, 40.0f);
            liveWeight = ComputeLiveGpuBlendWeight(
                sample.LiveGpu.HostArchitecture, hostThroughput, targetArch, targetThroughput);
        }
        if (sample.LiveGpu.IsDebugBuild)
            liveWeight = std::max(0.10f, liveWeight * 0.5f);
        const float staticWeight = 1.0f - liveWeight;

        float livePixelBoundFactor = pixelBoundFactor;
        float liveShadingFactor = shadingFactor;
        if (sample.LiveGpu.HostViewportWidth > 0 && sample.LiveGpu.HostViewportHeight > 0)
        {
            const double hostPixels = static_cast<double>(sample.LiveGpu.HostViewportWidth) *
                                      static_cast<double>(sample.LiveGpu.HostViewportHeight);
            const double effectiveHostPixels =
                (hostThroughput > 1.5f && internalPixels > hostPixels)
                    ? std::max(hostPixels, 1280.0 * 720.0)
                    : hostPixels;
            const float hostToTargetPixelScale =
                std::clamp(static_cast<float>(internalPixels / effectiveHostPixels), 0.10f, 10.0f);
            livePixelBoundFactor =
                (1.0f - targetSlopes.PixelBoundSlope) + targetSlopes.PixelBoundSlope * hostToTargetPixelScale;
            liveShadingFactor =
                (1.0f - targetSlopes.ShadingSlope) + targetSlopes.ShadingSlope * hostToTargetPixelScale;
        }

        const bool sameAppleArch =
            (sample.LiveGpu.HostArchitecture == GpuArchitectureClass::AppleTbdr) &&
            (targetArch == GpuArchitectureClass::AppleTbdr);
        const bool hasGeometryWork =
            sample.MeshRendererCount > 0 || sample.SkinnedMeshCount > 0 || sample.GaussianSplatCount > 0 ||
            sample.EstimatedSceneTriangles > 0 || sample.DrawCalls > 0;
        const bool hasLightingWork =
            sample.ActiveLightCount > 0 || sample.ShadowCastingLightCount > 0 ||
            sample.DirectionalShadowCascades > 0 || sample.PunctualShadowLightCount > 0 ||
            sample.DdgiVolumeCount > 0;
        const bool hasPostReflWork =
            sample.PostProcessVolumeCount > 0 || sample.PlanarReflectionCount > 0 ||
            sample.ReflectionProbeCount > 0 || sample.ForestStandCount > 0;
        const bool isEmptyScene =
            !hasGeometryWork && !hasLightingWork && !hasPostReflWork && sample.DecalCount == 0;

        const float bucketSum = sample.LiveGpu.GeometryMs + sample.LiveGpu.ShadowsLightingMs +
                                sample.LiveGpu.DrawPassesMs + sample.LiveGpu.PostReflectionsMs;
        if (bucketSum > 0.01f)
        {
            report.UsedLiveGpuTimings = true;
            report.LiveGpuBlendWeight = liveWeight;
            report.HostLiveGpuMs = sample.LiveGpu.TotalGpuMs > 0.0f ? sample.LiveGpu.TotalGpuMs : bucketSum;
            if (sample.LiveGpu.GeometryMs > 0.0f && hasGeometryWork)
            {
                const float projected = ProjectLiveBucketMs(
                    sample.LiveGpu.GeometryMs, sample.LiveGpu.GeometryPassCount, geomScale,
                    liveShadingFactor, sample.LiveGpu.IsEncoderSpan, sameAppleArch);
                geometryMs = staticWeight * geometryMs + liveWeight * projected;
            }
            if (sample.LiveGpu.ShadowsLightingMs > 0.0f && hasLightingWork)
            {
                const float projected = ProjectLiveBucketMs(
                    sample.LiveGpu.ShadowsLightingMs, sample.LiveGpu.ShadowsLightingPassCount, shadowScale,
                    liveShadingFactor, sample.LiveGpu.IsEncoderSpan, sameAppleArch);
                shadowsLightingMs = staticWeight * shadowsLightingMs + liveWeight * projected;
            }
            if (sample.LiveGpu.DrawPassesMs > 0.0f)
            {
                float projected = ProjectLiveBucketMs(
                    sample.LiveGpu.DrawPassesMs, sample.LiveGpu.DrawPassesPassCount, drawScale,
                    livePixelBoundFactor, sample.LiveGpu.IsEncoderSpan, sameAppleArch);
                if (isEmptyScene)
                    projected = std::min(projected, drawPassesMs * 2.0f);
                drawPassesMs = staticWeight * drawPassesMs + liveWeight * projected;
            }
            if (sample.LiveGpu.PostReflectionsMs > 0.0f && !isEmptyScene)
            {
                float projected = ProjectLiveBucketMs(
                    sample.LiveGpu.PostReflectionsMs, sample.LiveGpu.PostReflectionsPassCount, postReflScale,
                    livePixelBoundFactor, sample.LiveGpu.IsEncoderSpan, sameAppleArch);
                if (!hasPostReflWork)
                    projected = std::min(projected, profile->BaselineFrameMs * pixelBoundFactor * 0.65f);
                postReflMs = staticWeight * postReflMs + liveWeight * projected;
            }
        }
        else if (sample.LiveGpu.TotalGpuMs > 0.01f)
        {
            report.UsedLiveGpuTimings = true;
            report.LiveGpuBlendWeight = liveWeight;
            report.HostLiveGpuMs = sample.LiveGpu.TotalGpuMs;
            const float gpuStaticSum = std::max(0.01f, geometryMs + shadowsLightingMs + drawPassesMs + postReflMs);
            const float scaledTotal = sample.LiveGpu.TotalGpuMs * livePixelBoundFactor;
            const auto blendFallback = [&](float staticBucket, float scale) -> float {
                float liveBucket = scaledTotal * scale * (staticBucket / gpuStaticSum);
                if (isEmptyScene)
                    liveBucket = std::min(liveBucket, staticBucket * 2.0f);
                return staticWeight * staticBucket + liveWeight * liveBucket;
            };
            geometryMs = blendFallback(geometryMs, geomScale);
            shadowsLightingMs = blendFallback(shadowsLightingMs, shadowScale);
            drawPassesMs = blendFallback(drawPassesMs, drawScale);
            postReflMs = blendFallback(postReflMs, postReflScale);
        }
    }

    // 5. VRAM & Textures
    const float vramMiB = static_cast<float>(static_cast<double>(sample.VramTotalBytes) / kBytesPerMiB);
    const float extraRtMiB = std::max(0.0f, (pixelScale - 1.0f) * 64.0f);
    const float effectiveVramMiB = vramMiB + extraRtMiB;
    const float vramUsageRatio = profile->TargetVramMiB > 0.0f ? (effectiveVramMiB / profile->TargetVramMiB) : 0.0f;
    const float vramOverMiB = std::max(0.0f, effectiveVramMiB - profile->TargetVramMiB);
    const float vramMs =
        std::min(vramUsageRatio, 1.0f) * 0.45f +
        (vramOverMiB / static_cast<float>(kMiBPerGiB)) * profile->VramOverrunPenaltyMsPerGiB;
    const std::string vramMetrics = std::format(
        "{:.0f} / {:.0f} MiB VRAM",
        effectiveVramMiB,
        profile->TargetVramMiB);
    const std::string vramTip = vramOverMiB > 0.0f
        ? std::format("VRAM exceeds {:.0f} MiB target by {:.0f} MiB: cap max texture resolution and compress/stream large textures.",
                      profile->TargetVramMiB, vramOverMiB)
        : "Keep material textures compressed and enable mip streaming on large environment assets.";

    // 6. Simulation & Physics
    const float hostCpu = std::clamp(
        sample.HostRelativeCpuThroughput > 0.0f ? sample.HostRelativeCpuThroughput : 1.0f,
        0.35f, 4.0f);
    const float targetCpu = TargetPlatformRelativeCpuThroughput(platform);
    const float cpuScale = std::clamp(hostCpu / targetCpu, 0.25f, 6.0f);
    // HostRenderCpuMs ("Time/Render") includes the whole Editor render loop (UI, gizmos,
    // previews, multi-viewport) and is intentionally excluded; scene CPU submission cost
    // is modeled from scene-scoped effectiveDrawCalls and EntityCount.
    const float physicsBlend = sample.LiveGpu.IsDebugBuild ? 0.25f : 0.5f;
    const float simulationMs =
        (static_cast<float>(sample.PhysicsBodyCount) / 100.0f) * profile->PhysicsBodyPerHundredMs +
        (static_cast<float>(sample.EntityCount) / 1000.0f) * profile->EntityPerThousandMs +
        sample.HostPhysicsMs * physicsBlend * cpuScale;
    const std::string simMetrics = std::format(
        "{} entities · {} physics bodies",
        sample.EntityCount,
        sample.PhysicsBodyCount);
    const std::string simTip = sample.PhysicsBodyCount > 100
        ? "Replace complex mesh colliders with primitive shapes and put distant static bodies to sleep."
        : "Keep update scripts lightweight and avoid per-frame allocations on scene entities.";

    report.UsedGameViewGpuTimings = (report.UsedLiveGpuTimings && sample.LiveGpu.FilteredToGameView);
    if (report.UsedGameCamera && sample.GameCameraStereo)
    {
        constexpr float kStereoMultiplier = 1.75f;
        geometryMs *= kStereoMultiplier;
        shadowsLightingMs *= kStereoMultiplier;
        drawPassesMs *= kStereoMultiplier;
        postReflMs *= kStereoMultiplier;
    }

    report.Categories.push_back(MakeCategory(
        "Geometry & Meshes", geometryMs, report.BudgetMs, geometryMetrics, geometryTip));
    report.Categories.push_back(MakeCategory(
        "Shadows & Lighting", shadowsLightingMs, report.BudgetMs, shadowsMetrics, shadowsTip));
    report.Categories.push_back(MakeCategory(
        "Draw Calls & Passes", drawPassesMs, report.BudgetMs, drawMetrics, drawTip));
    report.Categories.push_back(MakeCategory(
        "Post-Process & Reflections", postReflMs, report.BudgetMs, postReflMetrics, postReflTip));
    report.Categories.push_back(MakeCategory(
        "VRAM & Textures", vramMs, report.BudgetMs, vramMetrics, vramTip));
    report.Categories.push_back(MakeCategory(
        "Simulation & Physics", simulationMs, report.BudgetMs, simMetrics, simTip));

    float totalEstimatedMs = 0.0f;
    for (const CostCategoryBreakdown& category : report.Categories)
        totalEstimatedMs += category.EstimatedMs;

    std::sort(report.Categories.begin(), report.Categories.end(),
              [](const CostCategoryBreakdown& a, const CostCategoryBreakdown& b) {
                  if (a.EstimatedMs != b.EstimatedMs)
                      return a.EstimatedMs > b.EstimatedMs;
                  return a.Name < b.Name;
              });

    report.EstimatedFrameMs = totalEstimatedMs;
    report.IsOverBudget = totalEstimatedMs > report.BudgetMs;
    report.OverBudgetMs = std::max(0.0f, totalEstimatedMs - report.BudgetMs);
    const float usageRatio = report.BudgetMs > 0.0f ? (totalEstimatedMs / report.BudgetMs) : 0.0f;
    report.LikelihoodPercent = ComputeLikelihoodPercent(usageRatio);

    if (report.IsOverBudget)
        report.OverallSeverity = BudgetSeverity::OverBudget;
    else if (report.LikelihoodPercent < 75.0f || !report.UnsupportedFeatures.empty())
        report.OverallSeverity = BudgetSeverity::Tight;
    else
        report.OverallSeverity = BudgetSeverity::Good;

    if (sample.UsesPathTracing && !profile->SupportsPathTracing)
    {
        report.UnsupportedFeatures.push_back({
            "Path Tracing",
            std::format("Hardware path tracing is unavailable on {}.", profile->DisplayName),
            "Disable PathTracingEffect on the PostProcessVolume or keep it desktop-only.",
            sample.PathTracingEntity,
            UnsupportedFeatureFixKind::DisablePathTracing,
            0,
        });
    }
    if (sample.UsesRayTracedShadows && !profile->SupportsRayQuery)
    {
        report.UnsupportedFeatures.push_back({
            "Ray-Traced Directional Shadows",
            std::format("Ray-query shadow masks are unavailable on {}; falls back to raster Cascades.",
                        profile->DisplayName),
            "Set ShadowSettingsEffect::Mode to Cascades for consistent results.",
            sample.RayTracedShadowsEntity,
            UnsupportedFeatureFixKind::SwitchShadowsToCascades,
            0,
        });
    }
    if (sample.UsesRayTracedReflections && !profile->SupportsRayQuery)
    {
        report.UnsupportedFeatures.push_back({
            "Ray-Traced Reflections",
            std::format("Ray-query reflections are unavailable on {}; falls back to ScreenSpace.",
                        profile->DisplayName),
            "Set ScreenSpaceReflectionsEffect::ReflectionMode to ScreenSpace (0).",
            sample.RayTracedReflectionsEntity,
            UnsupportedFeatureFixKind::SwitchSsrToScreenSpace,
            0,
        });
    }
    if (sample.UsesRayTracedAO && !profile->SupportsRayQuery)
    {
        report.UnsupportedFeatures.push_back({
            "Ray-Traced Ambient Occlusion",
            std::format("Ray-traced AO is unavailable on {}; falls back to GTAO.",
                        profile->DisplayName),
            "Set AmbientOcclusionEffect::Mode to GTAO.",
            sample.RayTracedAoEntity,
            UnsupportedFeatureFixKind::SwitchAoToGtao,
            0,
        });
    }
    if (sample.DdgiVolumeCount > 0 && !profile->SupportsDdgi)
    {
        report.UnsupportedFeatures.push_back({
            "DDGI Global Illumination",
            std::format("Hardware-accelerated DDGI probes exceed mobile/WebGPU compute limits on {}.",
                        profile->DisplayName),
            "Bake lightmaps / reflection probes or remove active DDGIVolume components for this target.",
            sample.DdgiEntity,
            UnsupportedFeatureFixKind::None,
            0,
        });
    }
    if (sample.ProjectMsaaSamples > profile->MaxMsaaSamples)
    {
        report.UnsupportedFeatures.push_back({
            std::format("{}x MSAA", sample.ProjectMsaaSamples),
            std::format("{} caps MSAA at {}x.", profile->DisplayName, profile->MaxMsaaSamples),
            std::format("Lower Project Settings MSAA to {}x or switch anti-aliasing to TAA/FXAA.",
                        profile->MaxMsaaSamples),
            ECS::EntityHandle{},
            UnsupportedFeatureFixKind::ClampProjectMsaa,
            profile->MaxMsaaSamples,
        });
    }

    if (!report.IsOverBudget && !report.UnsupportedFeatures.empty())
        report.OverallSeverity = BudgetSeverity::Tight;

    return report;
}

std::string BuildPerformanceFixPrompt(const PerformanceBudgetReport& report,
                                      const PerformanceBudgetSample& sample)
{
    const PlatformProfile* profile = FindPlatformProfile(report.Platform);
    if (!profile)
        return "Analyze the active scene and suggest performance optimizations.";

    const std::string upscalingText = report.RenderScale < 0.999f
        ? std::format(" ({}x{} internal at {:.0f}% render scale)",
                      report.InternalWidth,
                      report.InternalHeight,
                      report.RenderScale * 100.0f)
        : std::string();

    std::string scopeText;
    if (report.UsedGameCamera)
    {
        scopeText = std::format(" for Game View (camera '{}'{})",
                                report.GameCameraName,
                                sample.GameCameraStereo ? ", stereo" : "");
    }
    else if (report.Scope == BudgetScope::GameView)
    {
        scopeText = " for Game View (no active ECS Camera; using whole-scene fallback)";
    }

    std::string prompt = std::format(
        "Optimize the currently open scene to hit {} FPS ({:.2f} ms frame budget) at {}x{}{} on {} ({}){}.\n"
        "Estimated frame time is {:.2f} ms ({:.0f}% likelihood to hit {} FPS",
        report.TargetFps,
        report.BudgetMs,
        report.ResolutionWidth,
        report.ResolutionHeight,
        upscalingText,
        profile->DisplayName,
        profile->SpecsSummary,
        scopeText,
        report.EstimatedFrameMs,
        report.LikelihoodPercent,
        report.TargetFps);

    if (report.IsOverBudget)
        prompt += std::format(", +{:.2f} ms over budget).\n\n", report.OverBudgetMs);
    else
        prompt += ").\n\n";

    prompt += "Top estimated cost drivers:\n";
    const std::size_t categoryCount = std::min<std::size_t>(report.Categories.size(), 4);
    for (std::size_t i = 0; i < categoryCount; ++i)
    {
        const CostCategoryBreakdown& cat = report.Categories[i];
        prompt += std::format("- {}: {:.2f} ms ({:.0f}% of budget) [{}] — {}\n",
                              cat.Name,
                              cat.EstimatedMs,
                              cat.ShareOfBudgetPercent,
                              cat.MetricsSummary,
                              cat.ReductionTip);
    }

    if (!sample.TopHeavyMeshes.empty())
    {
        prompt += "\nHeaviest mesh entities:\n";
        for (const HeavyMeshEntry& mesh : sample.TopHeavyMeshes)
        {
            prompt += std::format("- {} ({} tris, {})\n",
                                  mesh.Name,
                                  mesh.Triangles,
                                  mesh.HasLod ? "has LODs" : "no LODs");
        }
    }

    if (!report.UnsupportedFeatures.empty())
    {
        prompt += std::format("\nUnsupported features on {}:\n", profile->DisplayName);
        for (const UnsupportedFeatureWarning& warning : report.UnsupportedFeatures)
        {
            prompt += std::format("- {}: {} ({})\n",
                                  warning.FeatureName,
                                  warning.Reason,
                                  warning.FixHint);
        }
    }

    prompt += "\nInspect the scene entities and render settings, explain the biggest bottlenecks, disable or switch any features unavailable on the target platform to supported alternatives, and apply safe optimizations (such as LODs, shadow casting flags, cascade count, light shadow tiers, or reflection scale) without altering the scene's look unnecessarily.";
    return prompt;
}

} // namespace GameEngine::Editor
