#include <gtest/gtest.h>

#include "Rendering/Materials/MaterialDocument.h"
#include "Components/Rendering/Camera.h"
#include "Components/Transform.h"
#include "Docking/FloatingWindowFullscreen.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Editor/Assets/ShaderMaterialCreation.h"
#include "Engine/Rendering/RenderServices.h"
#include "SceneView/CameraPreviewSettingsSync.h"
#include "UI/AssetField.h"
#include "UI/SharedAssetHighlight.h"
#include "UI/UIElement.h"
#include "UI/UIEvents.h"
#include "UndoRedo/UndoRedoService.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::Editor
{
namespace
{

class ScopedTempDir
{
public:
    explicit ScopedTempDir(const std::string& prefix)
    {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        m_Path = std::filesystem::temp_directory_path() / (prefix + "_" + std::to_string(stamp));
        std::filesystem::create_directories(m_Path);
    }

    ~ScopedTempDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(m_Path, ec);
    }

    const std::filesystem::path& Path() const { return m_Path; }

private:
    std::filesystem::path m_Path;
};

} // namespace

// ---------------------------------------------------------------------------
// 1. Create Material from Shader
// ---------------------------------------------------------------------------

TEST(EditorQoLBundleTests, IsShaderAssetPathRecognizesSupportedShaderExtensions)
{
    EXPECT_TRUE(IsShaderAssetPath("Assets/Shaders/Water.glsl"));
    EXPECT_TRUE(IsShaderAssetPath("Assets/Shaders/Stylized.GLSL"));
    EXPECT_TRUE(IsShaderAssetPath("Assets/Shaders/Custom.hlsl"));
    EXPECT_TRUE(IsShaderAssetPath("Assets/Shaders/Surface.shader"));
    EXPECT_TRUE(IsShaderAssetPath("Assets/Shaders/Graph.shadergraph"));

    EXPECT_FALSE(IsShaderAssetPath("Assets/Materials/Wood.material"));
    EXPECT_FALSE(IsShaderAssetPath("Assets/Textures/Brick.png"));
    EXPECT_FALSE(IsShaderAssetPath(""));
}

TEST(EditorQoLBundleTests, CreateMaterialFromShaderCreatesSiblingMaterialWithUndoRedo)
{
    ScopedTempDir tmp("lucia_shader_to_mat");
    const std::filesystem::path shaderPath = tmp.Path() / "CustomRim.glsl";
    {
        std::ofstream out(shaderPath);
        out << "// surface shader\n";
    }

    UndoRedoService undo;
    const CreateMaterialFromShaderResult first =
        CreateMaterialFromShaderFile(shaderPath, &undo, nullptr);
    ASSERT_TRUE(first.ok()) << first.error;
    EXPECT_EQ(first.materialPath.parent_path(), tmp.Path());
    EXPECT_EQ(first.materialPath.extension(), ".material");
    EXPECT_TRUE(std::filesystem::exists(first.materialPath));

    // Verify serialized material references the sibling shader file.
    {
        std::ifstream in(first.materialPath);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        EXPECT_NE(text.find("CustomRim.glsl"), std::string::npos);
    }

    // Creating a second material from the same shader chooses a distinct non-clobbering filename.
    const CreateMaterialFromShaderResult second =
        CreateMaterialFromShaderFile(shaderPath, &undo, nullptr);
    ASSERT_TRUE(second.ok()) << second.error;
    EXPECT_NE(second.materialPath, first.materialPath);
    EXPECT_TRUE(std::filesystem::exists(second.materialPath));

    // Undo removes the second created material; redo restores it.
    ASSERT_TRUE(undo.CanUndo());
    undo.Undo();
    EXPECT_FALSE(std::filesystem::exists(second.materialPath));
    EXPECT_TRUE(std::filesystem::exists(first.materialPath));

    ASSERT_TRUE(undo.CanRedo());
    undo.Redo();
    EXPECT_TRUE(std::filesystem::exists(second.materialPath));
}

// ---------------------------------------------------------------------------
// 2. Camera inspector preview matching viewport rendering settings
// ---------------------------------------------------------------------------

TEST(EditorQoLBundleTests, CameraPreviewSettingsSyncCopiesViewportRenderSettings)
{
    Engine::Renderer::RenderServices rs;
    const Rendering::CameraId mainCam = rs.Views().AllocateCamera("MainSceneCam");
    const Rendering::ViewId mainView =
        rs.Views().AllocateView("MainSceneView", mainCam, Rendering::ViewPurpose::EditorScene);
    const Rendering::CameraId previewCam = rs.Views().AllocateCamera("PreviewCam");
    const Rendering::ViewId previewView =
        rs.Views().AllocateView("PreviewView", previewCam, Rendering::ViewPurpose::EditorPreview,
                                Rendering::ViewParticipation::OnDemand);

    // Configure non-default viewport settings on the main Scene View.
    Engine::Renderer::PostProcessSettings customPp{};
    customPp.BloomIntensity = 0.85f;
    customPp.AOMultiBounce = 0.35f;
    customPp.Exposure = 2.25f;
    rs.Views().SetViewPostProcessOverride(mainView, customPp);

    std::vector<Engine::Renderer::VolumetricFogLocalVolume> fogVolumes;
    Engine::Renderer::VolumetricFogLocalVolume vol{};
    vol.density = 0.42f;
    fogVolumes.push_back(vol);
    rs.Views().SetViewVolumetricFogVolumesOverride(mainView, fogVolumes);

    rs.Views().SetViewAntiAliasing(mainView, true, Engine::Renderer::AntiAliasingMode::FXAA, 8u);
    const Rendering::RenderLayerMask viewportLayers{0b0011u};
    rs.Views().SetViewRenderLayerMask(mainView, viewportLayers);

    Rendering::ViewClearConfig clear{};
    clear.clearColor = true;
    clear.clearColorValue = ColorLinear(0.12f, 0.34f, 0.56f, 1.0f);
    clear.clearDepth = true;
    clear.clearDepthValue = Rendering::ReverseZ::kClearFar;
    rs.Views().SetViewClearConfig(mainView, clear);

    Engine::Renderer::ViewRegistry::CameraExposure exposure{};
    exposure.ManualExposureEV = 11.5f;
    exposure.Aperture = 2.8f;
    rs.Views().SetCameraExposure(mainCam, exposure);

    const ViewportPreviewRenderSettings captured =
        CaptureViewportPreviewRenderSettings(rs, mainView, mainCam, 0u);
    const Rendering::RenderLayerMask cameraLayers{0b0110u};
    ApplyViewportPreviewRenderSettings(rs, previewView, previewCam, captured, cameraLayers);

    // Verify synced post-process, volumetric fog override, AA, exposure, clear, and layer intersection.
    const auto effectivePreviewPp = rs.GetEffectivePostProcessSettings(previewView, 0u);
    EXPECT_NEAR(effectivePreviewPp.BloomIntensity, 0.85f, 1e-4f);
    EXPECT_NEAR(effectivePreviewPp.AOMultiBounce, 0.35f, 1e-4f);
    EXPECT_NEAR(effectivePreviewPp.Exposure, 2.25f, 1e-4f);

    const auto* previewFog = rs.Views().FindViewVolumetricFogVolumesOverride(previewView);
    ASSERT_NE(previewFog, nullptr);
    ASSERT_EQ(previewFog->size(), 1u);
    EXPECT_NEAR((*previewFog)[0].density, 0.42f, 1e-4f);

    const auto* previewAa = rs.Views().FindViewAntiAliasing(previewView);
    ASSERT_NE(previewAa, nullptr);
    EXPECT_TRUE(previewAa->Enabled);
    EXPECT_EQ(previewAa->Mode, Engine::Renderer::AntiAliasingMode::FXAA);

    const Rendering::ViewDesc* previewDesc = rs.Views().FindViewDesc(previewView);
    ASSERT_NE(previewDesc, nullptr);
    EXPECT_EQ(previewDesc->renderLayerMask.Bits, (viewportLayers.Bits & cameraLayers.Bits));
    EXPECT_TRUE(previewDesc->targets.clearColor);
    EXPECT_NEAR(previewDesc->targets.clearColorValue.g, 0.34f, 1e-4f);

    const auto* previewExposure = rs.Views().FindCameraExposure(previewCam);
    ASSERT_NE(previewExposure, nullptr);
    EXPECT_NEAR(previewExposure->ManualExposureEV, 11.5f, 1e-4f);
    EXPECT_NEAR(previewExposure->Aperture, 2.8f, 1e-4f);

    // Temporal AA on the main viewport must not enable jittered TAA on a one-shot preview.
    rs.Views().SetViewAntiAliasing(mainView, true, Engine::Renderer::AntiAliasingMode::TAA, 8u);
    const ViewportPreviewRenderSettings taaCaptured =
        CaptureViewportPreviewRenderSettings(rs, mainView, mainCam, 0u);
    ApplyViewportPreviewRenderSettings(rs, previewView, previewCam, taaCaptured);
    EXPECT_EQ(rs.Views().FindViewAntiAliasing(previewView), nullptr);

    rs.Views().ReleaseView(previewView);
    rs.Views().ReleaseCamera(previewCam);
    rs.Views().ReleaseView(mainView);
    rs.Views().ReleaseCamera(mainCam);
}

TEST(EditorQoLBundleTests, BuildPreviewPoseFromCameraEntityExtractsTransformAndMode)
{
    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();

    Components::Transform tf = Components::Transform::FromTRS(
        Mathematics::WorldPosition(3.0, 4.0, -5.0),
        Quaternion::Identity(), // forward +Z -> yaw 90 deg, pitch 0 deg
        Vector3(1.0f, 1.0f, 1.0f));
    world.AddComponentImmediate(entity, tf);

    Components::Camera cam{};
    cam.Perspective = false;
    cam.OrthographicSize = 7.5f;
    world.AddComponentImmediate(entity, cam);

    const auto pose = BuildPreviewPoseFromCameraEntity(world, entity);
    ASSERT_TRUE(pose.has_value());
    EXPECT_NEAR(pose->Position.X, 3.0, 1e-5);
    EXPECT_NEAR(pose->Position.Y, 4.0, 1e-5);
    EXPECT_NEAR(pose->Position.Z, -5.0, 1e-5);
    EXPECT_NEAR(pose->YawDeg, 90.0f, 1e-3f);
    EXPECT_NEAR(pose->PitchDeg, 0.0f, 1e-3f);
    EXPECT_TRUE(pose->Is2D);
    EXPECT_NEAR(pose->Distance, 15.0f, 1e-3f);
}

// ---------------------------------------------------------------------------
// 3. Inspector shared-resource highlight across AssetField pickers
// ---------------------------------------------------------------------------

TEST(EditorQoLBundleTests, SharedAssetHighlightMarksDuplicateGuidsAndPeerHover)
{
    auto scope = std::make_unique<UIElement>();
    scope->AddClass(kSharedAssetHighlightScopeClass);

    auto f1 = std::make_unique<AssetField>();
    auto f2 = std::make_unique<AssetField>();
    auto f3 = std::make_unique<AssetField>();
    auto f4 = std::make_unique<AssetField>();

    AssetField* field1 = f1.get();
    AssetField* field2 = f2.get();
    AssetField* field3 = f3.get();
    AssetField* field4 = f4.get();

    scope->AddChild(std::move(f1));
    scope->AddChild(std::move(f2));
    scope->AddChild(std::move(f3));
    scope->AddChild(std::move(f4));

    const GUID sharedGuid = GUID::Generate();
    const GUID uniqueGuid = GUID::Generate();

    field1->SetValue(sharedGuid);
    field2->SetValue(sharedGuid);
    field3->SetValue(uniqueGuid);
    field4->SetValue(GUID::Null());

    // SetValue auto-refreshes the enclosing scope; explicit refresh returns the highlighted count.
    EXPECT_EQ(RefreshSharedAssetHighlights(scope.get()), 2u);

    EXPECT_TRUE(field1->IsSharedAssetHighlighted());
    EXPECT_TRUE(field1->HasClass("asset-field-shared"));
    EXPECT_EQ(field1->GetSharedAssetCount(), 2u);

    EXPECT_TRUE(field2->IsSharedAssetHighlighted());
    EXPECT_TRUE(field2->HasClass("asset-field-shared"));
    EXPECT_EQ(field2->GetSharedAssetCount(), 2u);

    EXPECT_FALSE(field3->IsSharedAssetHighlighted());
    EXPECT_FALSE(field3->HasClass("asset-field-shared"));
    EXPECT_FALSE(field4->IsSharedAssetHighlighted());

    // Hovering field1 highlights field2 as its peer, leaving field1/field3/field4 un-peered.
    EXPECT_EQ(SetSharedAssetPeerHover(scope.get(), field1, true), 1u);
    EXPECT_FALSE(field1->IsSharedPeerHovered());
    EXPECT_TRUE(field2->IsSharedPeerHovered());
    EXPECT_TRUE(field2->HasClass("asset-field-shared-peer"));
    EXPECT_FALSE(field3->IsSharedPeerHovered());

    // Leaving hover clears peer highlights.
    EXPECT_EQ(SetSharedAssetPeerHover(scope.get(), field1, false), 0u);
    EXPECT_FALSE(field2->IsSharedPeerHovered());
    EXPECT_FALSE(field2->HasClass("asset-field-shared-peer"));

    // Changing field2 away from sharedGuid clears the highlight on both fields automatically.
    field2->SetValue(GUID::Generate());
    EXPECT_FALSE(field1->IsSharedAssetHighlighted());
    EXPECT_FALSE(field2->IsSharedAssetHighlighted());
    EXPECT_FALSE(field1->HasClass("asset-field-shared"));
}

// ---------------------------------------------------------------------------
// 4. Fullscreenable floating dock windows
// ---------------------------------------------------------------------------

TEST(EditorQoLBundleTests, FloatingWindowFullscreenPolicyTargetsFocusedWindowAndRestoresPin)
{
    const std::vector<FullscreenWindowCandidate> windows = {
        {0x1001u, false, false}, // main window (unfocused)
        {0x2002u, true,  true},  // focused floating dock window
        {0x3003u, false, true},  // other floating dock window
    };

    // Focused floating window wins when no explicit target is passed.
    EXPECT_EQ(ResolveFullscreenToggleTarget(windows), 0x2002u);

    // Explicit window target (e.g. tab context menu on unfocused floating window) wins over focus.
    EXPECT_EQ(ResolveFullscreenToggleTarget(windows, 0x3003u), 0x3003u);

    // When no window is focused, falls back to the main window.
    const std::vector<FullscreenWindowCandidate> unfocused = {
        {0x1001u, false, false},
        {0x2002u, false, true},
    };
    EXPECT_EQ(ResolveFullscreenToggleTarget(unfocused), 0x1001u);

    // Entering fullscreen on a pinned floating window clears AlwaysOnTop and restores it on exit.
    FloatingWindowFullscreenState state{};
    EXPECT_TRUE(PrepareEnterWindowFullscreen(/*isAlwaysOnTop=*/true, state));
    const auto restored = ResolveExitWindowFullscreenAlwaysOnTop(state);
    ASSERT_TRUE(restored.has_value());
    EXPECT_TRUE(*restored);

    // Second unwind (e.g. redundant OS callback after explicit exit) is a no-op.
    EXPECT_FALSE(ResolveExitWindowFullscreenAlwaysOnTop(state).has_value());

    // Unpinned floating window stays unpinned on exit.
    EXPECT_FALSE(PrepareEnterWindowFullscreen(/*isAlwaysOnTop=*/false, state));
    const auto restoredUnpinned = ResolveExitWindowFullscreenAlwaysOnTop(state);
    ASSERT_TRUE(restoredUnpinned.has_value());
    EXPECT_FALSE(*restoredUnpinned);
}

} // namespace GameEngine::Editor
