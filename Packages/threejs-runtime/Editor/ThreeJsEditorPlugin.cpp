#include "ThreeJsDemoModal.h"
#include "ThreeJsEditorPlugin.h"

#include "Components/Name.h"
#include "Components/Rendering/PostProcessEffects/MotionBlurEffect.h"
#include "Components/Rendering/PostProcessVolume.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "Core/NativePathTracer.h"
#include "Core/NativeWebGLRenderer.h"
#include "Core/ThreeJsSceneComponent.h"
#include "Core/ThreeJsSceneSchema.h"
#include "Core/ThreeJsSession.h"
#include "FileWatcher/FileWatcher.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "Editor/DragDropPayloads.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/AssetOpenerRegistry.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorColorSwatchRow.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Picking/EditorPickProviders.h"
#include "Input/InputSystem.h"
#include "Logger/Logger.h"
#include "Engine/Rendering/RenderServices.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/FloatField.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/TextField.h"
#include "UI/Controls/Toggle.h"
#include "UI/EditorIcons.h"
#include "UI/Interaction/DropTarget.h"
#include "UI/UIManager.h"
#include "UI/UIManagerRef.h"
#include "UI/UITextureSpace.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>

namespace GameEngine::ThreeJsRuntime
{

namespace
{

nlohmann::json StatusJson(const ThreeJsSessionStatus& status, bool paused, bool usingSceneViewCamera)
{
    return nlohmann::json{
        {"running", status.Running},
        {"paused", paused},
        {"usingSceneViewCamera", usingSceneViewCamera},
        {"entry", status.EntryScript},
        {"frameCount", status.FrameCount},
        {"abiTickCount", status.AbiTickCount},
        {"entities", status.EntityCount},
        {"meshes", status.MeshCount},
        {"materials", status.MaterialCount},
        {"textures", status.TextureCount},
        {"webglActive", status.WebGLActive},
        {"webgl2Active", status.WebGL2Active},
        {"webgpuActive", status.WebGpuActive},
        {"webgpuShaderModules", status.WebGpuShaderModules},
        {"webgpuZeroCopyActive", status.WebGpuZeroCopyActive},
        {"webgpuZeroCopyFrames", status.WebGpuZeroCopyFrames},
        {"webgpuCpuReadbackFrames", status.WebGpuCpuReadbackFrames},
        {"pathTracingSupported", status.PathTracingSupported},
        {"pathTracingEnabled", status.PathTracingEnabled},
        {"nativePathTracingActive", status.NativePathTracingActive},
        {"sharedSceneActive", status.SharedSceneActive},
        {"pathTracingDenoise", status.PathTracingDenoise},
        {"pathTracingSamples", status.PathTracingSamples},
        {"clockPaused", status.ClockPaused},
        {"outputWidth", status.OutputWidth},
        {"outputHeight", status.OutputHeight},
        {"audioRunning", status.AudioRunning},
        {"audioRms", status.AudioRms},
        {"audioActiveNodes", status.AudioActiveNodes},
        {"lastJsStepMs", status.LastJsStepMs},
        {"lastGpuRecordMs", status.LastGpuRecordMs},
        {"lastFrameMs", status.LastFrameMs},
        {"smoothedFps", status.SmoothedFps},
        {"lastError", status.LastError},
    };
}

bool CameraSnapshotChanged(const Editor::EditorSceneViewCameraSnapshot& a,
                           const Editor::EditorSceneViewCameraSnapshot& b)
{
    constexpr double kEps = 1.0e-5;
    if (std::abs(a.Eye.X - b.Eye.X) > kEps || std::abs(a.Eye.Y - b.Eye.Y) > kEps ||
        std::abs(a.Eye.Z - b.Eye.Z) > kEps || std::abs(a.Forward.X - b.Forward.X) > kEps ||
        std::abs(a.Forward.Y - b.Forward.Y) > kEps || std::abs(a.Forward.Z - b.Forward.Z) > kEps ||
        std::abs(a.Up.X - b.Up.X) > kEps || std::abs(a.Up.Y - b.Up.Y) > kEps ||
        std::abs(a.Up.Z - b.Up.Z) > kEps)
        return true;
    return std::abs(a.FovYDeg - b.FovYDeg) > 1.0e-4f ||
           std::abs(a.OrthoHalfHeight - b.OrthoHalfHeight) > 1.0e-4f || a.Orthographic != b.Orthographic ||
           a.ViewportWidth != b.ViewportWidth || a.ViewportHeight != b.ViewportHeight;
}

constexpr ECS::ComponentTypeId kThreeJsProxyPickTypeId = 0x544A5350524F5859ull;
constexpr uint64_t kThreeJsProxyPickMeshGpuId = 0x7FFFFFFEu;
constexpr float kPiF = 3.14159265358979323846f;

float Dot3(const float a[3], const float b[3])
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

void Cross3(const float a[3], const float b[3], float out[3])
{
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

bool Normalize3(float v[3])
{
    const float lenSq = Dot3(v, v);
    if (lenSq < 1.0e-12f)
        return false;
    const float invLen = 1.0f / std::sqrt(lenSq);
    v[0] *= invLen;
    v[1] *= invLen;
    v[2] *= invLen;
    return true;
}

EditCameraOverride BuildEditCameraOverride(const Editor::EditorSceneViewCameraSnapshot& snap,
                                         const AppCameraSnapshot& appCam, uint32_t targetWidth,
                                         uint32_t targetHeight)
{
    EditCameraOverride ov{};
    ov.Enabled = true;
    ov.Orthographic = snap.Orthographic;

    // Reflect Z (S = diag(1, 1, -1)) from Lucia LH to Three.js RH camera space.
    const float eyeT[3] = {
        static_cast<float>(snap.Eye.X),
        static_cast<float>(snap.Eye.Y),
        static_cast<float>(-snap.Eye.Z),
    };
    float backT[3] = {
        static_cast<float>(-snap.Forward.X),
        static_cast<float>(-snap.Forward.Y),
        static_cast<float>(snap.Forward.Z),
    };
    if (!Normalize3(backT))
    {
        backT[0] = 0.0f;
        backT[1] = 0.0f;
        backT[2] = 1.0f;
    }

    float upRefT[3] = {
        static_cast<float>(snap.Up.X),
        static_cast<float>(snap.Up.Y),
        static_cast<float>(-snap.Up.Z),
    };
    if (!Normalize3(upRefT))
    {
        upRefT[0] = 0.0f;
        upRefT[1] = 1.0f;
        upRefT[2] = 0.0f;
    }

    float rightT[3]{};
    Cross3(upRefT, backT, rightT);
    if (!Normalize3(rightT))
    {
        const float fallbackUp[3] = {0.0f, 1.0f, 0.0f};
        Cross3(fallbackUp, backT, rightT);
        if (!Normalize3(rightT))
        {
            const float fallbackZUp[3] = {0.0f, 0.0f, 1.0f};
            Cross3(fallbackZUp, backT, rightT);
            Normalize3(rightT);
        }
    }
    float upT[3]{};
    Cross3(backT, rightT, upT);
    Normalize3(upT);

    // Column-major world->camera view matrix (rotation transpose + -dot(axis, eye)).
    ov.ViewMatrix[0] = rightT[0];
    ov.ViewMatrix[4] = rightT[1];
    ov.ViewMatrix[8] = rightT[2];
    ov.ViewMatrix[12] = -Dot3(rightT, eyeT);

    ov.ViewMatrix[1] = upT[0];
    ov.ViewMatrix[5] = upT[1];
    ov.ViewMatrix[9] = upT[2];
    ov.ViewMatrix[13] = -Dot3(upT, eyeT);

    ov.ViewMatrix[2] = backT[0];
    ov.ViewMatrix[6] = backT[1];
    ov.ViewMatrix[10] = backT[2];
    ov.ViewMatrix[14] = -Dot3(backT, eyeT);

    ov.ViewMatrix[3] = 0.0f;
    ov.ViewMatrix[7] = 0.0f;
    ov.ViewMatrix[11] = 0.0f;
    ov.ViewMatrix[15] = 1.0f;

    ov.CameraPosition[0] = eyeT[0];
    ov.CameraPosition[1] = eyeT[1];
    ov.CameraPosition[2] = eyeT[2];
    ov.CameraPosition[3] = 1.0f;

    // Standard OpenGL RH [-1, 1] clip Z projection matrix (GlslTranspiler maps [-1, 1] -> [0, 1]).
    std::fill(std::begin(ov.ProjectionMatrix), std::end(ov.ProjectionMatrix), 0.0f);
    // Match the Three.js output texture aspect whenever available so square-texel cover display and
    // Lucia overlay gizmos (which both project against outW/outH) never squeeze or stretch meshes.
    const float w = (targetWidth >= 2u && targetHeight >= 2u)
                        ? static_cast<float>(targetWidth)
                        : static_cast<float>(std::max(snap.ViewportWidth, 2u));
    const float h = (targetWidth >= 2u && targetHeight >= 2u)
                        ? static_cast<float>(targetHeight)
                        : static_cast<float>(std::max(snap.ViewportHeight, 2u));
    const float aspect = w / h;
    // Reversed-Z [1, 0] preserves full float32 depth separation across the entire range,
    // so keep the tight near clip without inflating it based on camera distance.
    const float appNear = (appCam.Valid && appCam.NearClip > 0.01f) ? appCam.NearClip : 0.11f;
    const float nearClip = std::max({snap.NearClip, appNear, 0.11f});
    const float appFar = (appCam.Valid && appCam.FarClip > nearClip + 1.0f) ? appCam.FarClip : 1900.0f;
    const float farClip = std::max({snap.FarClip, appFar, nearClip + 100.0f});
    if (snap.Orthographic)
    {
        const float top = std::max(0.05f, snap.OrthoHalfHeight);
        const float right = std::max(0.05f, top * aspect);
        ov.ProjectionMatrix[0] = 1.0f / right;
        ov.ProjectionMatrix[5] = 1.0f / top;
        ov.ProjectionMatrix[10] = -2.0f / (farClip - nearClip);
        ov.ProjectionMatrix[14] = -(farClip + nearClip) / (farClip - nearClip);
        ov.ProjectionMatrix[15] = 1.0f;
    }
    else
    {
        const float fovRad = std::clamp(snap.FovYDeg, 5.0f, 170.0f) * (kPiF / 180.0f);
        const float tanHalf = std::tan(fovRad * 0.5f);
        ov.ProjectionMatrix[0] = 1.0f / (aspect * tanHalf);
        ov.ProjectionMatrix[5] = 1.0f / tanHalf;
        ov.ProjectionMatrix[10] = -(farClip + nearClip) / (farClip - nearClip);
        ov.ProjectionMatrix[11] = -1.0f;
        ov.ProjectionMatrix[14] = -(2.0f * farClip * nearClip) / (farClip - nearClip);
    }

    return ov;
}

std::filesystem::path StripFileSchemePath(std::string_view raw)
{
    if (raw.rfind("file://", 0) == 0)
        raw.remove_prefix(7);
    const size_t q = raw.find_first_of("?#");
    if (q != std::string_view::npos)
        raw = raw.substr(0, q);
    return std::filesystem::path(raw);
}

std::string LowerCaseExtension(const std::filesystem::path& path)
{
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return ext;
}

bool IsSupportedHtmlExtension(std::string_view lowerExt)
{
    return lowerExt == ".html" || lowerExt == ".htm";
}

bool IsSupportedThreeJsScriptExtension(std::string_view lowerExt)
{
    return lowerExt == ".js" || lowerExt == ".mjs" || IsSupportedHtmlExtension(lowerExt);
}

class ThreeJsScriptDropField final : public TextField, public UI::Interaction::IDropTarget
{
public:
    ThreeJsScriptDropField()
    {
        AddClass("drop-text-field");
        AddClass("inspector-text-field");
    }

    bool AcceptsPayload(UI::Interaction::PayloadTypeId typeId) const override
    {
        return typeId == UI::Interaction::GetPayloadTypeId<Editor::AssetPathsDragPayload>();
    }

    bool HitTestDropTarget(float x, float y, UI::Interaction::DropHit& out) const override
    {
        if (!ContainsPoint(x, y))
            return false;
        out.TargetId = 0;
        out.Location = UI::Interaction::DropLocation::OnItem;
        out.IndentDepth = 0;
        return true;
    }

    UI::Interaction::DropFeedback CanDrop(const UI::Interaction::DropRequest& request) const override
    {
        UI::Interaction::DropFeedback fb{};
        if (!FindSupportedPath(request).has_value())
        {
            fb.Allowed = false;
            fb.Reason = "Drop a .html, .htm, .js, or .mjs Three.js entry script";
            return fb;
        }
        fb.Allowed = true;
        return fb;
    }

    void PerformDrop(const UI::Interaction::DropRequest& request) override
    {
        const std::optional<std::filesystem::path> picked = FindSupportedPath(request);
        if (!picked.has_value())
            return;
        const std::filesystem::path projectRoot = EngineCore::GetInstance().GetWorkspaceRoot();
        std::string stored = picked->lexically_normal().generic_string();
        if (!projectRoot.empty())
        {
            std::error_code ec;
            const std::filesystem::path rel = std::filesystem::relative(picked->lexically_normal(), projectRoot, ec);
            if (!ec && !rel.empty() && rel != "." && !rel.generic_string().starts_with(".."))
                stored = rel.generic_string();
        }
        SetValue(stored);
        NotifyValueChanged();
    }

    void SetDropPreview(const UI::Interaction::DropPreviewState& state) override
    {
        if (!state.Visible)
        {
            RemoveClass("drop-preview-ok");
            RemoveClass("drop-preview-bad");
            return;
        }
        if (state.Allowed)
        {
            AddClass("drop-preview-ok");
            RemoveClass("drop-preview-bad");
        }
        else
        {
            AddClass("drop-preview-bad");
            RemoveClass("drop-preview-ok");
        }
    }

private:
    static std::optional<std::filesystem::path> FindSupportedPath(const UI::Interaction::DropRequest& request)
    {
        const auto* payload = request.payload.TryGet<Editor::AssetPathsDragPayload>();
        if (!payload)
            return std::nullopt;
        for (const std::filesystem::path& p : payload->paths)
        {
            const std::string ext = LowerCaseExtension(p);
            if (IsSupportedThreeJsScriptExtension(ext))
                return p;
        }
        return std::nullopt;
    }
};

std::filesystem::path ResolvePathParam(const nlohmann::json& params, const char* key,
                                       const std::filesystem::path& projectRoot)
{
    if (const auto it = params.find(key); it != params.end() && it->is_string())
    {
        const std::filesystem::path p(it->get<std::string>());
        if (p.is_relative() && !projectRoot.empty())
            return (projectRoot / p).lexically_normal();
        return p.lexically_normal();
    }
    return {};
}

std::filesystem::path FirstExistingDir(std::initializer_list<std::filesystem::path> candidates)
{
    std::error_code ec;
    std::filesystem::path firstNonEmpty;
    for (const auto& candidate : candidates)
    {
        if (candidate.empty())
            continue;
        if (firstNonEmpty.empty())
            firstNonEmpty = candidate;
        if (std::filesystem::is_directory(candidate, ec))
            return candidate.lexically_normal();
    }
    return firstNonEmpty.lexically_normal();
}

void ResolveModuleRoots(const std::filesystem::path& entryScript, const std::filesystem::path& projectRoot,
                        const std::filesystem::path& explicitThree, const std::filesystem::path& explicitWeb,
                        std::filesystem::path& outThreeRoot, std::filesystem::path& outWebLibraryRoot)
{
    const std::filesystem::path entryDir = entryScript.parent_path();
    std::filesystem::path sourceThree;
    std::filesystem::path sourceWeb;
#ifdef GE_THREEJS_SOURCE_ROOT
    const std::filesystem::path repoRoot(GE_THREEJS_SOURCE_ROOT);
    sourceThree = repoRoot / "Apps" / "WebLibrary" / "ts" / "node_modules" / "three";
    sourceWeb = repoRoot / "Apps" / "WebLibrary" / "ts" / "dist" / "src";
#endif

    outThreeRoot = FirstExistingDir({
        explicitThree,
        projectRoot.empty() ? std::filesystem::path{} : (projectRoot / "node_modules" / "three"),
        entryDir.empty() ? std::filesystem::path{} : (entryDir / "node_modules" / "three"),
        sourceThree,
    });
    outWebLibraryRoot = FirstExistingDir({
        explicitWeb,
        projectRoot.empty() ? std::filesystem::path{} : (projectRoot / "node_modules" / "@lucia" / "web" / "dist" / "src"),
        entryDir.empty() ? std::filesystem::path{} : (entryDir / "node_modules" / "@lucia" / "web" / "dist" / "src"),
        projectRoot.empty() ? std::filesystem::path{} : (projectRoot / "node_modules" / "@openengine" / "web" / "dist" / "src"),
        entryDir.empty() ? std::filesystem::path{} : (entryDir / "node_modules" / "@openengine" / "web" / "dist" / "src"),
        sourceWeb,
    });
}

ECS::EntityHandle FindThreeJsSceneEntity(ECS::World& world)
{
    ECS::EntityHandle firstEnabled{};
    ECS::EntityHandle firstFallback{};
    world.Query<ECS::Read<Components::ThreeJsScene>>().IncludeDisabled().Each(
        [&world, &firstEnabled, &firstFallback](ECS::EntityHandle e, const Components::ThreeJsScene& comp) {
            const bool hasScript = !GetEntryScript(comp).empty();
            if (ECS::Entity(&world, e).IsEnabled())
            {
                if (!firstEnabled.IsValid() || (hasScript && firstEnabled.IsValid()))
                {
                    if (!firstEnabled.IsValid())
                        firstEnabled = e;
                    else if (hasScript)
                    {
                        const auto* prev = world.GetComponent<Components::ThreeJsScene>(firstEnabled);
                        if (!prev || GetEntryScript(*prev).empty())
                            firstEnabled = e;
                    }
                }
            }
            if (!firstFallback.IsValid())
                firstFallback = e;
        });
    return firstEnabled.IsValid() ? firstEnabled : firstFallback;
}

std::string MakeStoredPath(const std::filesystem::path& path, const std::filesystem::path& projectRoot)
{
    if (path.empty())
        return {};
    const std::filesystem::path norm = path.lexically_normal();
    if (!projectRoot.empty())
    {
        std::error_code ec;
        const std::filesystem::path rel = std::filesystem::relative(norm, projectRoot, ec);
        if (!ec && !rel.empty() && rel != "." && !rel.generic_string().starts_with(".."))
            return rel.generic_string();
    }
    return norm.generic_string();
}

std::filesystem::path ResolveStoredPath(std::string_view stored, const std::filesystem::path& projectRoot)
{
    if (stored.empty())
        return {};
    const std::filesystem::path p = StripFileSchemePath(stored);
    if (p.is_relative() && !projectRoot.empty())
        return (projectRoot / p).lexically_normal();
    return p.lexically_normal();
}

std::string AutoStartKey(ECS::EntityHandle entity, const std::filesystem::path& entry)
{
    return std::to_string(entity.Bits()) + "|" + entry.lexically_normal().string();
}

WebGLMotionBlurSettings ResolveThreeJsMotionBlur(ECS::World* world, bool allowMotion)
{
    WebGLMotionBlurSettings out{};
    if (!world || !allowMotion)
        return out;

    int32_t bestPriority = std::numeric_limits<int32_t>::min();
    float weightSum = 0.0f;
    float accumIntensity = 0.0f;
    float accumMaxVel = 0.0f;
    float accumThresh = 0.0f;
    float accumDepthWeight = 0.0f;
    int32_t sampleCount = 12;

    world->Query<ECS::Read<Components::PostProcessVolume>, ECS::Read<Components::MotionBlurEffect>>().Each(
        [&](ECS::EntityHandle e, const Components::PostProcessVolume& vol,
            const Components::MotionBlurEffect& mb) {
            if (!ECS::Entity(world, e).IsEnabled() || !mb.Enabled)
                return;
            const float w = std::clamp(vol.Weight, 0.0f, 1.0f);
            if (w <= 0.0f || mb.Intensity <= 1e-4f)
                return;
            accumIntensity += mb.Intensity * w;
            accumMaxVel += mb.MaxVelocityPixels * w;
            accumThresh += mb.VelocityThreshold * w;
            accumDepthWeight += mb.DepthWeight * w;
            weightSum += w;
            if (vol.Priority >= bestPriority)
            {
                bestPriority = vol.Priority;
                sampleCount = std::clamp(mb.SampleCount, 4, 32);
            }
        });

    if (weightSum > 1e-4f)
    {
        out.Enabled = true;
        out.Intensity = std::clamp(accumIntensity / std::max(weightSum, 1.0f), 0.0f, 2.0f);
        out.MaxVelocityPixels = std::max(1.0f, accumMaxVel / weightSum);
        out.VelocityThreshold = std::max(0.0f, accumThresh / weightSum);
        out.DepthWeight = std::clamp(accumDepthWeight / weightSum, 0.0f, 1.0f);
        out.SampleCount = sampleCount;
    }
    return out;
}

WebGLPathTracingSettings PathTracingSettingsFromComponent(const Components::ThreeJsScene& comp)
{
    WebGLPathTracingSettings s{};
    s.Enabled = comp.PathTracingEnabled;
    s.MaxBounces = std::clamp(comp.PathTracingMaxBounces, 1u, 12u);
    s.SamplesPerPixel = std::clamp(comp.PathTracingSamplesPerPixel, 1u, 16u);
    s.Accumulate = comp.PathTracingAccumulate;
    s.Exposure = std::max(0.05f, comp.PathTracingExposure);
    s.SkyIntensity = std::max(0.05f, comp.PathTracingSkyIntensity);
    s.Denoise = comp.PathTracingDenoise;
    s.DenoiseStrength = std::clamp(comp.PathTracingDenoiseStrength, 0.0f, 2.0f);
    s.DenoiseIterations = std::clamp(comp.PathTracingDenoiseIterations, 1u, 5u);
    return s;
}

void WritePathTracingSettingsToComponent(const WebGLPathTracingSettings& s, Components::ThreeJsScene& comp)
{
    comp.PathTracingEnabled = s.Enabled;
    comp.PathTracingMaxBounces = std::clamp(s.MaxBounces, 1u, 12u);
    comp.PathTracingSamplesPerPixel = std::clamp(s.SamplesPerPixel, 1u, 16u);
    comp.PathTracingAccumulate = s.Accumulate;
    comp.PathTracingExposure = std::max(0.05f, s.Exposure);
    comp.PathTracingSkyIntensity = std::max(0.05f, s.SkyIntensity);
    comp.PathTracingDenoise = s.Denoise;
    comp.PathTracingDenoiseStrength = std::clamp(s.DenoiseStrength, 0.0f, 2.0f);
    comp.PathTracingDenoiseIterations = std::clamp(s.DenoiseIterations, 1u, 5u);
}

class ThreeJsLiveStatusLabel final : public Label
{
public:
    ThreeJsLiveStatusLabel(std::weak_ptr<bool> pluginAlive, ThreeJsSession* session)
        : m_PluginAlive(std::move(pluginAlive))
        , m_Session(session)
    {
        AddClass("inspector-text");
        RefreshText();
    }

    ~ThreeJsLiveStatusLabel() override
    {
        if (UIManager* manager = m_RefreshManager.Get(); manager && m_RefreshToken != 0)
            manager->UnregisterPeriodicRefresh(m_RefreshToken);
    }

private:
    void OnPostLayout() override
    {
        Label::OnPostLayout();
        if (m_RefreshToken == 0)
        {
            if (UIManager* manager = GetOwnerManager())
            {
                m_RefreshManager = UIManagerRef(manager);
                m_RefreshToken = manager->RegisterPeriodicRefresh([this]() { RefreshText(); });
            }
        }
    }

    void RefreshText()
    {
        const auto lock = m_PluginAlive.lock();
        if (!lock || !*lock || !m_Session || !m_Session->IsRunning())
        {
            SetText("Session: Stopped");
            return;
        }

        const ThreeJsSessionStatus st = m_Session->GetStatus();
        std::string backend = "Idle";
        if (st.NativePathTracingActive)
            backend = st.PathTracingDenoise ? "Lucia Native Path Tracer (Unified)" : "Lucia Native Path Tracer";
        else if (st.SharedSceneActive)
            backend = "Shared Scene";
        else if (st.PathTracingEnabled && st.PathTracingSupported)
            backend = st.PathTracingDenoise ? "Hardware Path Tracer (Denoised)" : "Hardware Path Tracer";
        else if (st.WebGpuActive)
            backend = "WebGPU (wgpu-native)";
        else if (st.WebGL2Active)
            backend = "WebGL2";
        else if (st.WebGLActive)
            backend = "Native WebGL";

        std::string line = backend;
        if (st.OutputWidth > 0 && st.OutputHeight > 0)
            line += "  |  " + std::to_string(st.OutputWidth) + "x" + std::to_string(st.OutputHeight);
        if (st.SmoothedFps > 0.1)
        {
            const int fpsRounded = static_cast<int>(std::lround(st.SmoothedFps));
            line += "  |  " + std::to_string(fpsRounded) + " FPS";
        }
        if (st.PathTracingEnabled && st.PathTracingSupported && !st.NativePathTracingActive)
            line += "  |  " + std::to_string(st.PathTracingSamples) + " spp";
        else if (st.WebGpuActive && !st.NativePathTracingActive && !st.SharedSceneActive)
            line += "  |  " + std::to_string(st.WebGpuShaderModules) + " WGSL";

        SetText(line);
    }

    std::weak_ptr<bool> m_PluginAlive;
    ThreeJsSession* m_Session = nullptr;
    UIManagerRef m_RefreshManager;
    uint64_t m_RefreshToken = 0;
};

struct PageControlOption
{
    std::string Value;
    std::string Label;
};

struct PageControlDesc
{
    uint32_t Index = 0;
    std::string Kind; // "range", "checkbox", "button", "select", "color", "number", "output"
    std::string Label;
    float Min = 0.0f;
    float Max = 1.0f;
    float Step = 0.01f;
    float Value = 0.0f;
    bool HasMin = false;
    bool HasMax = false;
    bool Checked = false;
    bool Pressed = false;
    std::string StringValue;
    int SelectedIndex = 0;
    std::vector<PageControlOption> Options;
};

constexpr const char* kPageControlSelector = "input, button, select, output";

bool ParseHexColorArgb(std::string_view raw, uint32_t& outArgb, std::string& outNormalized)
{
    std::string trimmed;
    for (char ch : raw)
    {
        if (!std::isspace(static_cast<unsigned char>(ch)))
            trimmed.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    if (trimmed.empty())
        return false;
    if (trimmed[0] == '#')
        trimmed.erase(0, 1);
    auto hexVal = [](char c, uint32_t& out) -> bool {
        if (c >= '0' && c <= '9') { out = static_cast<uint32_t>(c - '0'); return true; }
        if (c >= 'a' && c <= 'f') { out = static_cast<uint32_t>(10 + c - 'a'); return true; }
        return false;
    };
    uint32_t r = 0, g = 0, b = 0;
    if (trimmed.size() == 3u)
    {
        uint32_t h0 = 0, h1 = 0, h2 = 0;
        if (!hexVal(trimmed[0], h0) || !hexVal(trimmed[1], h1) || !hexVal(trimmed[2], h2))
            return false;
        r = h0 * 17u;
        g = h1 * 17u;
        b = h2 * 17u;
    }
    else if (trimmed.size() == 6u)
    {
        uint32_t d[6]{};
        for (size_t i = 0; i < 6u; ++i)
        {
            if (!hexVal(trimmed[i], d[i]))
                return false;
        }
        r = (d[0] << 4u) | d[1];
        g = (d[2] << 4u) | d[3];
        b = (d[4] << 4u) | d[5];
    }
    else
    {
        return false;
    }

    char buf[8]{};
    std::snprintf(buf, sizeof(buf), "#%02x%02x%02x", r, g, b);
    outNormalized = buf;
    outArgb = 0xFF000000u | (r << 16u) | (g << 8u) | b;
    return true;
}

bool IsWatchedHotReloadExtension(const std::filesystem::path& path)
{
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == ".html" || ext == ".htm" || ext == ".js" || ext == ".mjs" || ext == ".ts" || ext == ".wgsl" ||
           ext == ".glsl";
}

std::vector<PageControlDesc> QueryPageControls(ThreeJsSession& session)
{
    std::vector<PageControlDesc> controls;
    JSContext* ctx = session.JsRuntime().Context();
    if (!ctx)
        return controls;

    static constexpr const char* kQueryControlsJs = R"JS(
(() => {
    if (!globalThis.document || !document.body || typeof document.body.querySelectorAll !== 'function') return '[]';
    const els = document.body.querySelectorAll('input, button, select, output');
    const cleanText = (s) => String(s || '').replace(/\s+/g, ' ').trim();
    const findLabel = (el, fallback) => {
        if (el.id && typeof document.body.querySelector === 'function') {
            const lbl = document.body.querySelector('label[for="' + el.id + '"]');
            if (lbl) {
                const txt = cleanText(lbl.textContent);
                if (txt) return txt;
            }
        }
        if (el.parentElement && el.parentElement.tagName === 'LABEL') {
            const txt = cleanText(el.parentElement.textContent);
            if (txt) return txt;
        }
        const aria = el.getAttribute && el.getAttribute('aria-label');
        if (aria) return cleanText(aria);
        const title = el.getAttribute && el.getAttribute('title');
        if (title) return cleanText(title);
        return cleanText(fallback);
    };
    const out = [];
    for (let i = 0; i < els.length; ++i) {
        const el = els[i];
        if (!el || !el.tagName) continue;
        const tag = String(el.tagName).toLowerCase();
        if (tag === 'button') {
            const label = cleanText(el.textContent) ||
                          cleanText(el.getAttribute && el.getAttribute('aria-label')) ||
                          cleanText(el.getAttribute && el.getAttribute('title')) ||
                          cleanText(el.value) ||
                          cleanText(el.id) ||
                          ('Button ' + (i + 1));
            const pressedAttr = el.getAttribute && el.getAttribute('aria-pressed');
            out.push({ idx: i, kind: 'button', label, pressed: pressedAttr === 'true' });
            continue;
        }
        if (tag === 'select') {
            const opts = Array.isArray(el.options) ? el.options
                       : (el.children ? el.children.filter((c) => c && c.tagName === 'OPTION') : []);
            const mapped = opts.map((o, oi) => {
                const text = cleanText(o.textContent) || cleanText(o.label) || ('Option ' + (oi + 1));
                const attrVal = o.getAttribute && o.getAttribute('value');
                const val = attrVal !== null ? String(attrVal) : (o.value ? String(o.value) : text);
                return { value: val, label: text };
            });
            if (mapped.length > 0) {
                const curVal = String(el.value || '');
                let selIdx = typeof el.selectedIndex === 'number' ? el.selectedIndex : -1;
                if (curVal) {
                    const byVal = mapped.findIndex((o) => o.value === curVal);
                    if (byVal >= 0) selIdx = byVal;
                }
                if (selIdx < 0 || selIdx >= mapped.length) selIdx = 0;
                out.push({
                    idx: i,
                    kind: 'select',
                    label: findLabel(el, el.id || ('Select ' + (i + 1))),
                    options: mapped,
                    selectedIndex: selIdx,
                    value: mapped[selIdx].value,
                });
            }
            continue;
        }
        if (tag === 'output') {
            const txt = cleanText(el.textContent) || cleanText(el.value);
            if (txt) {
                const forId = (el.getAttribute && el.getAttribute('for')) || el.id || ('Output ' + (i + 1));
                out.push({ idx: i, kind: 'output', label: cleanText(forId), value: txt });
            }
            continue;
        }
        const rawType = (el.getAttribute && el.getAttribute('type')) || el.type || 'text';
        const t = String(rawType).toLowerCase();
        if (t === 'range') {
            const minRaw = el.getAttribute ? el.getAttribute('min') : el.min;
            const maxRaw = el.getAttribute ? el.getAttribute('max') : el.max;
            const stepRaw = el.getAttribute ? el.getAttribute('step') : el.step;
            const valRaw = (el.value !== undefined && el.value !== '') ? el.value
                         : (el.getAttribute ? el.getAttribute('value') : undefined);
            const minV = Number.isFinite(Number(minRaw)) ? Number(minRaw) : 0;
            const maxCandidate = Number(maxRaw);
            const maxV = (Number.isFinite(maxCandidate) && maxCandidate > minV) ? maxCandidate : (minV + 1);
            const stepCandidate = Number(stepRaw);
            const stepV = (Number.isFinite(stepCandidate) && stepCandidate > 0) ? stepCandidate : 0.01;
            const valCandidate = Number(valRaw);
            const valV = Number.isFinite(valCandidate) ? valCandidate : minV;
            out.push({
                idx: i,
                kind: 'range',
                label: findLabel(el, el.id || ('Slider ' + (i + 1))),
                min: minV,
                max: maxV,
                step: stepV,
                value: valV,
            });
        } else if (t === 'number') {
            const minRaw = el.getAttribute ? el.getAttribute('min') : el.min;
            const maxRaw = el.getAttribute ? el.getAttribute('max') : el.max;
            const valRaw = (el.value !== undefined && el.value !== '') ? el.value
                         : (el.getAttribute ? el.getAttribute('value') : undefined);
            const hasMin = minRaw !== null && minRaw !== undefined && minRaw !== '' && Number.isFinite(Number(minRaw));
            const hasMax = maxRaw !== null && maxRaw !== undefined && maxRaw !== '' && Number.isFinite(Number(maxRaw));
            const valV = Number.isFinite(Number(valRaw)) ? Number(valRaw) : (hasMin ? Number(minRaw) : 0);
            out.push({
                idx: i,
                kind: 'number',
                label: findLabel(el, el.id || ('Number ' + (i + 1))),
                hasMin,
                hasMax,
                min: hasMin ? Number(minRaw) : 0,
                max: hasMax ? Number(maxRaw) : 1,
                value: valV,
            });
        } else if (t === 'color') {
            const valRaw = cleanText(el.value || (el.getAttribute && el.getAttribute('value')) || '#ffffff');
            out.push({
                idx: i,
                kind: 'color',
                label: findLabel(el, el.id || ('Color ' + (i + 1))),
                value: valRaw || '#ffffff',
            });
        } else if (t === 'checkbox') {
            out.push({
                idx: i,
                kind: 'checkbox',
                label: findLabel(el, el.id || ('Toggle ' + (i + 1))),
                checked: !!el.checked,
            });
        }
    }
    return JSON.stringify(out);
})()
)JS";

    JSValue val = JS_Eval(ctx, kQueryControlsJs, std::strlen(kQueryControlsJs), "<threejs-query-controls>",
                          JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(val))
    {
        (void)session.JsRuntime().ConsumeException();
        return controls;
    }
    if (const char* str = JS_ToCString(ctx, val))
    {
        const nlohmann::json parsed = nlohmann::json::parse(str, nullptr, /*allow_exceptions=*/false);
        JS_FreeCString(ctx, str);
        if (parsed.is_array())
        {
            for (const auto& item : parsed)
            {
                if (!item.is_object())
                    continue;
                PageControlDesc desc;
                desc.Index = item.value("idx", 0u);
                desc.Kind = item.value("kind", "");
                desc.Label = item.value("label", "");
                if (desc.Kind == "range")
                {
                    desc.Min = item.value("min", 0.0f);
                    desc.Max = item.value("max", 1.0f);
                    desc.Step = item.value("step", 0.01f);
                    desc.Value = item.value("value", desc.Min);
                    controls.push_back(std::move(desc));
                }
                else if (desc.Kind == "number")
                {
                    desc.HasMin = item.value("hasMin", false);
                    desc.HasMax = item.value("hasMax", false);
                    desc.Min = item.value("min", 0.0f);
                    desc.Max = item.value("max", 1.0f);
                    desc.Value = item.value("value", 0.0f);
                    controls.push_back(std::move(desc));
                }
                else if (desc.Kind == "color")
                {
                    desc.StringValue = item.value("value", std::string("#ffffff"));
                    controls.push_back(std::move(desc));
                }
                else if (desc.Kind == "checkbox")
                {
                    desc.Checked = item.value("checked", false);
                    controls.push_back(std::move(desc));
                }
                else if (desc.Kind == "button")
                {
                    desc.Pressed = item.value("pressed", false);
                    controls.push_back(std::move(desc));
                }
                else if (desc.Kind == "select" && item.contains("options") && item["options"].is_array())
                {
                    for (const auto& optJson : item["options"])
                    {
                        if (!optJson.is_object())
                            continue;
                        PageControlOption opt;
                        opt.Value = optJson.value("value", "");
                        opt.Label = optJson.value("label", opt.Value);
                        desc.Options.push_back(std::move(opt));
                    }
                    if (!desc.Options.empty())
                    {
                        desc.SelectedIndex =
                            std::clamp(item.value("selectedIndex", 0), 0, static_cast<int>(desc.Options.size()) - 1);
                        desc.StringValue = item.value("value", desc.Options[desc.SelectedIndex].Value);
                        controls.push_back(std::move(desc));
                    }
                }
                else if (desc.Kind == "output")
                {
                    desc.StringValue = item.value("value", "");
                    controls.push_back(std::move(desc));
                }
            }
        }
    }
    JS_FreeValue(ctx, val);
    return controls;
}

} // namespace

ThreeJsEditorPlugin::ThreeJsEditorPlugin()
    : m_Session(std::make_unique<ThreeJsSession>())
    , m_Alive(std::make_shared<bool>(true))
{
}

ThreeJsEditorPlugin::~ThreeJsEditorPlugin()
{
    StopEntryFileWatcher();
    if (m_Alive)
        *m_Alive = false;
}

const Plugins::PluginDescriptor& ThreeJsEditorPlugin::GetDescriptor() const
{
    static const Plugins::PluginDescriptor descriptor{"threejs-runtime.editor", "Three.js Native Runtime", "0.1.0",
                                                      true};
    return descriptor;
}

void ThreeJsEditorPlugin::ApplyPathTracingSettingsFromComponent(const Components::ThreeJsScene& comp)
{
    if (!m_Session || !m_Session->IsRunning())
        return;
    m_Session->SyncNativePathTracingFromComponent(comp);
    m_NeedsPausedRedraw = true;
}

void ThreeJsEditorPlugin::SyncPathTracingSettingsToRootComponent(const WebGLPathTracingSettings& settings)
{
    ECS::World* world = EngineCore::GetInstance().GetPrimaryWorld();
    if (!world || !m_MirrorRootEntity.IsValid() || !world->IsValid(m_MirrorRootEntity))
        return;
    if (auto* sceneComp = world->GetComponentForWrite<Components::ThreeJsScene>(m_MirrorRootEntity))
    {
        WritePathTracingSettingsToComponent(settings, *sceneComp);
        NotifyRootComponentEdited(m_MirrorRootEntity);
    }
}

void ThreeJsEditorPlugin::RegisterInspectors()
{
    RegisterThreeJsSceneComponentAndSchema();

    const ECS::ComponentTypeId sceneTypeId = ECS::GetComponentTypeId<Components::ThreeJsScene>();
    Editor::EditorComponentTraits traits;
    traits.DisplayName = "Three.js Scene";
    traits.InspectorCategory = "Rendering";
    traits.InspectorTooltip = "Native Three.js runtime script, WebGL2/WebGPU output, and hardware ray-traced path tracer";
    Editor::EditorComponentTraitsRegistry::Get().Register(sceneTypeId, std::move(traits));

    std::weak_ptr<bool> alive = m_Alive;
    InspectorRegistry::Get().RegisterComponentInspector<Components::ThreeJsScene>(
        [this, alive](const InspectorContext& ctx) {
            ECS::World* initWorld = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!initWorld || !initWorld->IsValid(ctx.Entity))
                return;
            const auto* compPtr = initWorld->GetComponent<Components::ThreeJsScene>(ctx.Entity);
            if (!compPtr)
                return;
            const Components::ThreeJsScene initialComp = *compPtr;
            const ECS::EntityHandle entity = ctx.Entity;
            auto getWorld = ctx.GetWorld;
            auto fallbackWorld = ctx.World;
            auto changeNotifications = ctx.ChangeNotifications;

            auto resolveWorld = [getWorld, fallbackWorld]() -> ECS::World* {
                return getWorld ? getWorld() : fallbackWorld;
            };

            auto mutateComp = [resolveWorld, entity, changeNotifications](auto&& mutator, bool dirty) {
                ECS::World* w = resolveWorld();
                if (!w || !w->IsValid(entity))
                    return;
                auto* comp = w->GetComponentForWrite<Components::ThreeJsScene>(entity);
                if (!comp)
                    return;
                mutator(*comp);
                if (changeNotifications)
                {
                    Editor::EditorChangeNotifications::ComponentChangedEvent ev{};
                    ev.world = w;
                    ev.entity = entity;
                    ev.componentType = ECS::GetComponentTypeId<Components::ThreeJsScene>();
                    ev.kind = Editor::EditorChangeNotifications::ChangeKind::Commit;
                    ev.Untracked = !dirty;
                    changeNotifications->NotifyComponentChanged(ev);
                }
            };

            // Live session status + error notice
            const ThreeJsSessionStatus status = m_Session ? m_Session->GetStatus() : ThreeJsSessionStatus{};
            ctx.Parent->AddChild(std::make_unique<ThreeJsLiveStatusLabel>(alive, m_Session.get()));
            if (!status.LastError.empty())
                InspectorUI::AddNotice(ctx.Parent, status.LastError, EditorUI::InspectorNotice::Kind::Error);

            // Session controls row
            {
                auto row = std::make_unique<UIElement>();
                row->AddClass("inspector-row");

                auto runBtn = std::make_unique<Button>();
                runBtn->AddClass("small");
                runBtn->AddClass("secondary");
                runBtn->SetText(status.Running ? "Reload" : "Run");
                runBtn->SetTooltip("Start or reload the Three.js entry script");
                runBtn->SetOnClick([this, alive, resolveWorld, entity](UIEvent&) {
                    const auto lock = alive.lock();
                    if (!lock || !*lock || !m_Attached)
                        return;
                    ECS::World* w = resolveWorld();
                    if (!w || !w->IsValid(entity))
                        return;
                    const auto* comp = w->GetComponent<Components::ThreeJsScene>(entity);
                    if (!comp)
                        return;
                    const std::filesystem::path projectRoot = EngineCore::GetInstance().GetWorkspaceRoot();
                    const std::filesystem::path entry = ResolveStoredPath(GetEntryScript(*comp), projectRoot);
                    const std::filesystem::path threeRoot = ResolveStoredPath(GetThreeRoot(*comp), projectRoot);
                    const std::filesystem::path webRoot = ResolveStoredPath(GetWebLibraryRoot(*comp), projectRoot);
                    if (entry.empty())
                    {
                        Logger::Log::Warning("[ThreeJsEditorPlugin] Set an Entry Script before starting.");
                        return;
                    }
                    std::string err;
                    if (!StartSession(entry, threeRoot, webRoot, 1280, 720, 1.0, err, entity))
                        Logger::Log::Error("[ThreeJsEditorPlugin] Failed to start '{}': {}", entry.string(), err);
                });
                row->AddChild(std::move(runBtn));

                auto stopBtn = std::make_unique<Button>();
                stopBtn->AddClass("small");
                stopBtn->AddClass("secondary");
                stopBtn->SetText("Stop");
                stopBtn->SetTooltip("Stop the active Three.js session");
                stopBtn->SetEnabled(status.Running);
                stopBtn->SetOnClick([this, alive](UIEvent&) {
                    const auto lock = alive.lock();
                    if (!lock || !*lock || !m_Attached)
                        return;
                    StopSession(/*userInitiated=*/true);
                });
                row->AddChild(std::move(stopBtn));
                ctx.Parent->AddChild(std::move(row));
            }

            // Script configuration
            {
                const std::string entryStr = GetEntryScript(initialComp);
                UIElement* entryRow = InspectorUI::AddRow(ctx.Parent);
                constexpr const char* kEntryTooltip =
                    "JavaScript (.js / .mjs) or HTML (.html / .htm) entry point for this Three.js / WebGPU scene";
                InspectorUI::AddLabel(entryRow, "Entry Script", kEntryTooltip);
                auto dropField = std::make_unique<ThreeJsScriptDropField>();
                dropField->SetValueWithoutNotify(entryStr);
                dropField->SetTooltip(kEntryTooltip);
                TextField* entryField = dropField.get();
                InspectorUI::AddFieldContainer(entryRow)->AddChild(std::move(dropField));
                entryField->SetOnValueChanged([this, alive, mutateComp, resolveWorld, entity](const std::string& v) {
                    mutateComp(
                        [&v](Components::ThreeJsScene& c) {
                            SetEntryScript(c, v);
                        },
                        /*dirty=*/true);
                    const auto lock = alive.lock();
                    if (!lock || !*lock || !m_Attached || v.empty())
                        return;
                    ECS::World* w = resolveWorld();
                    const auto* comp = (w && w->IsValid(entity)) ? w->GetComponent<Components::ThreeJsScene>(entity) : nullptr;
                    const bool shouldLaunch =
                        (m_Session && m_Session->IsRunning() && m_MirrorRootEntity == entity) ||
                        (comp && comp->AutoStart);
                    if (!shouldLaunch)
                        return;
                    const std::filesystem::path projectRoot = EngineCore::GetInstance().GetWorkspaceRoot();
                    const std::filesystem::path resolved = ResolveStoredPath(v, projectRoot);
                    std::error_code ec;
                    if (!resolved.empty() && std::filesystem::is_regular_file(resolved, ec))
                    {
                        const std::filesystem::path threeRoot =
                            comp ? ResolveStoredPath(GetThreeRoot(*comp), projectRoot) : std::filesystem::path{};
                        const std::filesystem::path webRoot =
                            comp ? ResolveStoredPath(GetWebLibraryRoot(*comp), projectRoot) : std::filesystem::path{};
                        std::string err;
                        if (!StartSession(resolved, threeRoot, webRoot, 1280, 720, 1.0, err, entity))
                            Logger::Log::Error("[ThreeJsEditorPlugin] Failed to launch '{}': {}", resolved.string(),
                                               err);
                    }
                });

                Toggle* autoStartToggle = InspectorDrag::AddToggleRow(
                    ctx.Parent, "Auto Start", initialComp.AutoStart,
                    [mutateComp](bool v) {
                        mutateComp([v](Components::ThreeJsScene& c) { c.AutoStart = v; }, /*dirty=*/true);
                    },
                    "Automatically launch the Three.js script when the scene opens");
                (void)autoStartToggle;
                InspectorDrag::AddToggleRow(
                    ctx.Parent, "Use Shared Scene", initialComp.UseSharedScene,
                    [mutateComp](bool enabled) {
                        mutateComp([enabled](Components::ThreeJsScene& c) { c.UseSharedScene = enabled; },
                                   /*dirty=*/true);
                    },
                    "Use a Lucia camera to draw opaque, untextured Three.js standard materials alongside Lucia entities.");

                {
                    const float initialScale = std::clamp(initialComp.ResolutionScale, 0.25f, 2.0f);
                    auto applyScale = [this, alive, mutateComp](float v) {
                        const float clamped = std::clamp(v, 0.25f, 2.0f);
                        mutateComp([clamped](Components::ThreeJsScene& c) { c.ResolutionScale = clamped; },
                                   /*dirty=*/true);
                        const auto lock = alive.lock();
                        if (lock && *lock)
                        {
                            m_ResolutionScale = clamped;
                            m_LastViewportW = 0;
                            m_LastViewportH = 0;
                            m_NeedsPausedRedraw = true;
                        }
                    };
                    auto row = InspectorDrag::AddFloatSliderRow(
                        ctx.Parent, "Resolution Scale", initialScale, 0.25f, 2.0f, applyScale, applyScale,
                        "Render resolution multiplier relative to the active viewport size");
                    if (row.Slider)
                        row.Slider->SetStep(0.05f);
                }

                auto pathsFoldout = std::make_unique<Foldout>();
                pathsFoldout->SetTitle("Module Paths");
                pathsFoldout->AddClass("rp-foldout");
                pathsFoldout->SetExpanded(false);
                Foldout* pathsPtr = pathsFoldout.get();
                ctx.Parent->AddChild(std::move(pathsFoldout));

                const std::string threeStr = GetThreeRoot(initialComp);
                TextField* threeField = InspectorUI::AddTextRow(
                    pathsPtr, "Three.js Root", threeStr, "Optional custom path to the three package directory");
                threeField->SetOnValueChanged([mutateComp](const std::string& v) {
                    mutateComp(
                        [&v](Components::ThreeJsScene& c) {
                            SetThreeRoot(c, v);
                        },
                        /*dirty=*/true);
                });

                const std::string webStr = GetWebLibraryRoot(initialComp);
                TextField* webField = InspectorUI::AddTextRow(
                    pathsPtr, "WebLibrary Root", webStr, "Optional custom WebLibrary modules path");
                webField->SetOnValueChanged([mutateComp](const std::string& v) {
                    mutateComp(
                        [&v](Components::ThreeJsScene& c) {
                            SetWebLibraryRoot(c, v);
                        },
                        /*dirty=*/true);
                });
            }

            // Hardware Ray-Traced Path Tracer section
            {
                auto ptFoldout = std::make_unique<Foldout>();
                ptFoldout->SetTitle("Hardware Path Tracing");
                ptFoldout->AddClass("rp-foldout");
                ptFoldout->SetExpanded(true);
                Foldout* ptPtr = ptFoldout.get();
                ctx.Parent->AddChild(std::move(ptFoldout));

                if (status.Running && !status.PathTracingSupported)
                {
                    InspectorUI::AddNotice(
                        ptPtr, "Hardware ray queries are unavailable on this GPU; using native rasterization.",
                        EditorUI::InspectorNotice::Kind::Information);
                }

                const WebGLPathTracingSettings livePt =
                    (m_Session && m_Session->IsRunning())
                        ? m_Session->WebGLRenderer().PathTracingSettings()
                        : PathTracingSettingsFromComponent(initialComp);
                const bool initialPtEnabled =
                    (m_Session && m_Session->IsRunning())
                        ? (livePt.Enabled || m_Session->SceneMirror().IsNativePathTracingActive())
                        : initialComp.PathTracingEnabled;
                const bool initialUseNativePt = initialComp.UseNativePathTracer;
                const uint32_t initialBounces = std::clamp(initialComp.PathTracingMaxBounces, 1u, 12u);
                const uint32_t initialSpp = std::clamp(initialComp.PathTracingSamplesPerPixel, 1u, 16u);
                const bool initialAccum = initialComp.PathTracingAccumulate;
                const float initialExposure = std::clamp(initialComp.PathTracingExposure, 0.05f, 4.0f);
                const float initialSky = std::clamp(initialComp.PathTracingSkyIntensity, 0.05f, 4.0f);
                const bool initialDenoise = initialComp.PathTracingDenoise;
                const float initialDenoiseStrength = std::clamp(initialComp.PathTracingDenoiseStrength, 0.0f, 2.0f);
                const uint32_t initialDenoiseIters = std::clamp(initialComp.PathTracingDenoiseIterations, 1u, 5u);

                std::vector<UIElement*> dependentControls;
                std::vector<UIElement*> denoiseControls;
                auto enabledState = std::make_shared<std::pair<bool, bool>>(initialPtEnabled, initialDenoise);
                auto setDependentEnabled = std::make_shared<std::function<void()>>();

                auto applyLiveFromWorld = [this, alive, resolveWorld, entity]() {
                    const auto lock = alive.lock();
                    if (!lock || !*lock || !m_Attached)
                        return;
                    ECS::World* w = resolveWorld();
                    if (!w || !w->IsValid(entity))
                        return;
                    if (const auto* comp = w->GetComponent<Components::ThreeJsScene>(entity))
                        ApplyPathTracingSettingsFromComponent(*comp);
                };

                InspectorDrag::AddToggleRow(
                    ptPtr, "Enable Path Tracing", initialPtEnabled,
                    [mutateComp, applyLiveFromWorld, enabledState, setDependentEnabled](bool v) {
                        mutateComp([v](Components::ThreeJsScene& c) { c.PathTracingEnabled = v; }, /*dirty=*/true);
                        applyLiveFromWorld();
                        enabledState->first = v;
                        if (*setDependentEnabled)
                            (*setDependentEnabled)();
                    },
                    "Render Three.js meshes with hardware ray-traced shadows, reflections, and indirect light");

                {
                    Toggle* nativePtToggle = InspectorDrag::AddToggleRow(
                        ptPtr, "Use Lucia Native Path Tracer", initialUseNativePt,
                        [mutateComp, applyLiveFromWorld](bool v) {
                            mutateComp([v](Components::ThreeJsScene& c) { c.UseNativePathTracer = v; }, /*dirty=*/true);
                            applyLiveFromWorld();
                        },
                        "Route Three.js meshes, materials, and lights into Lucia's native PathTracingService "
                        "(HDRI MIS, spatial ReSTIR, SSS, adaptive resolution); automatically used for WebGL2/WebGPU scenes");
                    dependentControls.push_back(nativePtToggle);
                }

                // Max Bounces (int slider + field)
                {
                    auto row = InspectorDrag::AddSliderWithIntValueRow(
                        ptPtr, "Max Bounces", static_cast<int>(initialBounces), 1, 12,
                        "Maximum path-tracing ray bounces per pixel (1..12)");
                    dependentControls.push_back(row.Slider);
                    Slider* sl = row.Slider;
                    IntField* vf = row.ValueField;
                    auto commitBounces = [mutateComp, applyLiveFromWorld, sl, vf](int rawVal) {
                        const uint32_t clamped = static_cast<uint32_t>(std::clamp(rawVal, 1, 12));
                        if (sl) sl->SetValueWithoutNotify(static_cast<float>(clamped));
                        if (vf) vf->SetValueWithoutNotify(static_cast<int>(clamped));
                        mutateComp([clamped](Components::ThreeJsScene& c) { c.PathTracingMaxBounces = clamped; },
                                   /*dirty=*/true);
                        applyLiveFromWorld();
                    };
                    if (sl)
                    {
                        sl->SetStep(1.0f);
                        sl->SetShowValueBubble(false);
                        sl->SetOnValueChanging([commitBounces](const float& v) {
                            commitBounces(static_cast<int>(std::lround(v)));
                        });
                        sl->SetOnValueChanged([commitBounces](const float& v) {
                            commitBounces(static_cast<int>(std::lround(v)));
                        });
                    }
                    if (vf)
                    {
                        vf->SetOnValueChanged([commitBounces](const int& v) { commitBounces(v); });
                    }
                }

                // Samples / Pixel (int slider + field)
                {
                    auto row = InspectorDrag::AddSliderWithIntValueRow(
                        ptPtr, "Samples / Pixel", static_cast<int>(initialSpp), 1, 16,
                        "Hardware path-traced rays launched per pixel each frame (1..16)");
                    dependentControls.push_back(row.Slider);
                    Slider* sl = row.Slider;
                    IntField* vf = row.ValueField;
                    auto commitSpp = [mutateComp, applyLiveFromWorld, sl, vf](int rawVal) {
                        const uint32_t clamped = static_cast<uint32_t>(std::clamp(rawVal, 1, 16));
                        if (sl) sl->SetValueWithoutNotify(static_cast<float>(clamped));
                        if (vf) vf->SetValueWithoutNotify(static_cast<int>(clamped));
                        mutateComp(
                            [clamped](Components::ThreeJsScene& c) { c.PathTracingSamplesPerPixel = clamped; },
                            /*dirty=*/true);
                        applyLiveFromWorld();
                    };
                    if (sl)
                    {
                        sl->SetStep(1.0f);
                        sl->SetShowValueBubble(false);
                        sl->SetOnValueChanging([commitSpp](const float& v) {
                            commitSpp(static_cast<int>(std::lround(v)));
                        });
                        sl->SetOnValueChanged([commitSpp](const float& v) {
                            commitSpp(static_cast<int>(std::lround(v)));
                        });
                    }
                    if (vf)
                    {
                        vf->SetOnValueChanged([commitSpp](const int& v) { commitSpp(v); });
                    }
                }

                // Progressive accumulation
                {
                    Toggle* accumToggle = InspectorDrag::AddToggleRow(
                        ptPtr, "Accumulate", initialAccum,
                        [mutateComp, applyLiveFromWorld](bool v) {
                            mutateComp([v](Components::ThreeJsScene& c) { c.PathTracingAccumulate = v; },
                                       /*dirty=*/true);
                            applyLiveFromWorld();
                        },
                        "Progressively converge samples when camera and scene remain static");
                    dependentControls.push_back(accumToggle);
                }

                // Exposure
                {
                    auto applyExposure = [mutateComp, applyLiveFromWorld](float v) {
                        const float clamped = std::clamp(v, 0.05f, 4.0f);
                        mutateComp([clamped](Components::ThreeJsScene& c) { c.PathTracingExposure = clamped; },
                                   /*dirty=*/true);
                        applyLiveFromWorld();
                    };
                    auto row = InspectorDrag::AddFloatSliderRow(
                        ptPtr, "Exposure", initialExposure, 0.05f, 4.0f, applyExposure, applyExposure,
                        "Tone-mapped path-tracer exposure multiplier");
                    dependentControls.push_back(row.Slider);
                }

                // Sky Intensity
                {
                    auto applySky = [mutateComp, applyLiveFromWorld](float v) {
                        const float clamped = std::clamp(v, 0.05f, 4.0f);
                        mutateComp([clamped](Components::ThreeJsScene& c) { c.PathTracingSkyIntensity = clamped; },
                                   /*dirty=*/true);
                        applyLiveFromWorld();
                    };
                    auto row = InspectorDrag::AddFloatSliderRow(
                        ptPtr, "Sky Intensity", initialSky, 0.05f, 4.0f, applySky, applySky,
                        "Procedural sky and background contribution scale");
                    dependentControls.push_back(row.Slider);
                }

                // GPU A-Trous Denoiser
                {
                    Toggle* denoiseToggle = InspectorDrag::AddToggleRow(
                        ptPtr, "Denoiser", initialDenoise,
                        [mutateComp, applyLiveFromWorld, enabledState, setDependentEnabled](bool v) {
                            mutateComp([v](Components::ThreeJsScene& c) { c.PathTracingDenoise = v; },
                                       /*dirty=*/true);
                            applyLiveFromWorld();
                            enabledState->second = v;
                            if (*setDependentEnabled)
                                (*setDependentEnabled)();
                        },
                        "Edge-avoiding A-Trous wavelet denoiser guided by primary-hit normals, depth, and albedo");
                    dependentControls.push_back(denoiseToggle);
                }

                // Denoise Strength
                {
                    auto applyStrength = [mutateComp, applyLiveFromWorld](float v) {
                        const float clamped = std::clamp(v, 0.0f, 2.0f);
                        mutateComp([clamped](Components::ThreeJsScene& c) { c.PathTracingDenoiseStrength = clamped; },
                                   /*dirty=*/true);
                        applyLiveFromWorld();
                    };
                    auto row = InspectorDrag::AddFloatSliderRow(
                        ptPtr, "Denoise Strength", initialDenoiseStrength, 0.0f, 2.0f, applyStrength, applyStrength,
                        "Edge-stopping filter relaxation factor for Monte Carlo noise removal");
                    denoiseControls.push_back(row.Slider);
                }

                // Denoise Passes
                {
                    auto row = InspectorDrag::AddSliderWithIntValueRow(
                        ptPtr, "Denoise Passes", static_cast<int>(initialDenoiseIters), 1, 5,
                        "Number of A-Trous wavelet filter iterations (1..5)");
                    denoiseControls.push_back(row.Slider);
                    Slider* sl = row.Slider;
                    IntField* vf = row.ValueField;
                    auto commitPasses = [mutateComp, applyLiveFromWorld, sl, vf](int rawVal) {
                        const uint32_t clamped = static_cast<uint32_t>(std::clamp(rawVal, 1, 5));
                        if (sl) sl->SetValueWithoutNotify(static_cast<float>(clamped));
                        if (vf) vf->SetValueWithoutNotify(static_cast<int>(clamped));
                        mutateComp(
                            [clamped](Components::ThreeJsScene& c) { c.PathTracingDenoiseIterations = clamped; },
                            /*dirty=*/true);
                        applyLiveFromWorld();
                    };
                    if (sl)
                    {
                        sl->SetStep(1.0f);
                        sl->SetShowValueBubble(false);
                        sl->SetOnValueChanging([commitPasses](const float& v) {
                            commitPasses(static_cast<int>(std::lround(v)));
                        });
                        sl->SetOnValueChanged([commitPasses](const float& v) {
                            commitPasses(static_cast<int>(std::lround(v)));
                        });
                    }
                    if (vf)
                    {
                        vf->SetOnValueChanged([commitPasses](const int& v) { commitPasses(v); });
                    }
                }

                // Reset Accumulation action row
                {
                    UIElement* actionCell = InspectorUI::AddActionRow(ptPtr, "threejs-pt-reset-row");
                    auto resetBtn = std::make_unique<Button>();
                    resetBtn->AddClass("small");
                    resetBtn->AddClass("secondary");
                    resetBtn->SetText("Reset Accumulation");
                    resetBtn->SetTooltip("Clear accumulated path-tracer frames and restart convergence");
                    Button* resetBtnPtr = resetBtn.get();
                    resetBtn->SetOnClick([this, alive](UIEvent&) {
                        const auto lock = alive.lock();
                        if (!lock || !*lock || !m_Attached || !m_Session || !m_Session->IsRunning())
                            return;
                        m_Session->WebGLRenderer().ResetPathTracingAccumulation();
                        m_NeedsPausedRedraw = true;
                    });
                    actionCell->AddChild(std::move(resetBtn));
                    dependentControls.push_back(resetBtnPtr);
                }

                *setDependentEnabled = [dependentControls, denoiseControls, enabledState]() {
                    const bool ptOn = enabledState->first;
                    const bool dnOn = ptOn && enabledState->second;
                    for (UIElement* ctrl : dependentControls)
                        InspectorUI::SetRowOfControlEnabled(ctrl, ptOn);
                    for (UIElement* ctrl : denoiseControls)
                        InspectorUI::SetRowOfControlEnabled(ctrl, dnOn);
                };
                (*setDependentEnabled)();
            }

            // Runtime diagnostics & authored scene overrides
            {
                auto infoFoldout = std::make_unique<Foldout>();
                infoFoldout->SetTitle("Runtime Info");
                infoFoldout->AddClass("rp-foldout");
                infoFoldout->SetExpanded(false);
                Foldout* infoPtr = infoFoldout.get();
                ctx.Parent->AddChild(std::move(infoFoldout));

                InspectorUI::AddReadoutRow(
                    infoPtr, "Ray Queries", "Hardware BLAS/TLAS compute ray-query support on active GPU",
                    status.PathTracingSupported ? "Supported" : (status.Running ? "Unavailable" : "Pending Session"),
                    nullptr);
                InspectorUI::AddReadoutRow(
                    infoPtr, "WebGPU", "Native navigator.gpu / wgpu-native TSL pipeline status",
                    status.WebGpuActive ? ("Active (" + std::to_string(status.WebGpuShaderModules) + " WGSL modules)")
                                        : "Ready (three/webgpu)",
                    nullptr);
                InspectorUI::AddReadoutRow(
                    infoPtr, "Audio", "Embedded WebAudio synthesis status",
                    status.AudioRunning ? ("Running (" + std::to_string(status.AudioActiveNodes) + " nodes)")
                                        : "Idle",
                    nullptr);
                const std::uint32_t overrideCount = GetOverrideCount(initialComp);
                InspectorUI::AddReadoutRow(
                    infoPtr, "Scene Overrides", "Persisted transform/visibility overrides applied on scene load",
                    std::to_string(overrideCount), nullptr);

                if (overrideCount > 0)
                {
                    UIElement* clearCell = InspectorUI::AddActionRow(infoPtr, "threejs-clear-overrides-row");
                    auto clearBtn = std::make_unique<Button>();
                    clearBtn->AddClass("small");
                    clearBtn->AddClass("secondary");
                    clearBtn->SetText("Clear Overrides");
                    clearBtn->SetTooltip("Remove saved node transform and visibility overrides");
                    auto refreshInspector = ctx.RequestInspectorRefresh;
                    clearBtn->SetOnClick([mutateComp, refreshInspector](UIEvent&) {
                        mutateComp(
                            [](Components::ThreeJsScene& c) {
                                ClearNodeOverrides(c);
                            },
                            /*dirty=*/true);
                        if (refreshInspector)
                            refreshInspector();
                    });
                    clearCell->AddChild(std::move(clearBtn));
                }
            }

            if (status.Running && m_Session)
            {
                const std::vector<PageControlDesc> pageControls = QueryPageControls(*m_Session);
                if (!pageControls.empty())
                {
                    struct SyncedControlBinding
                    {
                        uint32_t Index = 0;
                        std::string Kind;
                        std::string Label;
                        Slider* RangeSlider = nullptr;
                        FloatField* RangeField = nullptr;
                        FloatField* NumberField = nullptr;
                        UIElement* Swatch = nullptr;
                        TextField* HexField = nullptr;
                        Toggle* Checkbox = nullptr;
                        Dropdown* SelectDropdown = nullptr;
                        std::vector<Dropdown::Option> SelectOptions;
                        GameEngine::Label* OutputLabel = nullptr;
                        Button* ButtonCtrl = nullptr;
                        bool LastPressed = false;
                    };

                    class PageControlsSyncHost final : public UIElement
                    {
                    public:
                        PageControlsSyncHost(ThreeJsSession* session, std::weak_ptr<bool> alive,
                                             std::shared_ptr<bool> syncing, std::function<void()> refreshInspector,
                                             std::vector<SyncedControlBinding> bindings)
                            : m_Session(session)
                            , m_Alive(std::move(alive))
                            , m_Syncing(std::move(syncing))
                            , m_RefreshInspector(std::move(refreshInspector))
                            , m_Bindings(std::move(bindings))
                        {
                        }

                        ~PageControlsSyncHost() override
                        {
                            UnregisterRefresh();
                        }

                        void OnOwnerManagerChanged(UIManager* owner) override
                        {
                            UIElement::OnOwnerManagerChanged(owner);
                            UnregisterRefresh();
                            m_RefreshManager = UIManagerRef(owner);
                            if (owner)
                            {
                                m_RefreshToken = owner->RegisterPeriodicRefresh([this]() { SyncFromDom(); });
                            }
                        }

                        void SyncFromDom()
                        {
                            const auto lock = m_Alive.lock();
                            if (!lock || !*lock || !m_Session || !m_Session->IsRunning())
                                return;

                            const std::vector<PageControlDesc> live = QueryPageControls(*m_Session);
                            if (live.size() != m_Bindings.size())
                            {
                                RequestStructureRebuild();
                                return;
                            }
                            for (size_t i = 0; i < m_Bindings.size(); ++i)
                            {
                                const auto& b = m_Bindings[i];
                                const auto& c = live[i];
                                if (b.Index != c.Index || b.Kind != c.Kind)
                                {
                                    RequestStructureRebuild();
                                    return;
                                }
                                if (c.Kind != "button" && b.Label != c.Label)
                                {
                                    RequestStructureRebuild();
                                    return;
                                }
                                if (c.Kind == "select")
                                {
                                    if (c.Options.size() != b.SelectOptions.size())
                                    {
                                        RequestStructureRebuild();
                                        return;
                                    }
                                    for (size_t oi = 0; oi < c.Options.size(); ++oi)
                                    {
                                        if (c.Options[oi].Value != b.SelectOptions[oi].value ||
                                            c.Options[oi].Label != b.SelectOptions[oi].label)
                                        {
                                            RequestStructureRebuild();
                                            return;
                                        }
                                    }
                                }
                            }

                            struct SyncGuard
                            {
                                std::shared_ptr<bool> Flag;
                                explicit SyncGuard(std::shared_ptr<bool> flag)
                                    : Flag(std::move(flag))
                                {
                                    if (Flag)
                                        *Flag = true;
                                }
                                ~SyncGuard()
                                {
                                    if (Flag)
                                        *Flag = false;
                                }
                            } syncGuard(m_Syncing);

                            for (size_t i = 0; i < m_Bindings.size(); ++i)
                            {
                                auto& b = m_Bindings[i];
                                const auto& c = live[i];
                                if (b.Kind == "range")
                                {
                                    if (b.RangeSlider && b.RangeField && !b.RangeSlider->IsInFocusChain() &&
                                        !b.RangeField->IsInFocusChain())
                                    {
                                        if (std::abs(b.RangeField->GetValue() - c.Value) > 1e-5f ||
                                            std::abs(b.RangeSlider->GetValue() - c.Value) > 1e-5f)
                                        {
                                            b.RangeSlider->SetValueWithoutNotify(c.Value);
                                            b.RangeField->SetValueWithoutNotify(c.Value);
                                        }
                                    }
                                }
                                else if (b.Kind == "number")
                                {
                                    if (b.NumberField && !b.NumberField->IsInFocusChain() &&
                                        std::abs(b.NumberField->GetValue() - c.Value) > 1e-5f)
                                    {
                                        b.NumberField->SetValueWithoutNotify(c.Value);
                                    }
                                }
                                else if (b.Kind == "color")
                                {
                                    uint32_t nextArgb = 0;
                                    std::string nextHex;
                                    if (b.HexField && !b.HexField->IsInFocusChain() &&
                                        ParseHexColorArgb(c.StringValue, nextArgb, nextHex) &&
                                        b.HexField->GetValue() != nextHex)
                                    {
                                        b.HexField->SetValueWithoutNotify(nextHex);
                                        if (b.Swatch)
                                            InspectorUI::StyleColorSwatch(b.Swatch, nextArgb);
                                    }
                                }
                                else if (b.Kind == "checkbox")
                                {
                                    if (b.Checkbox && !b.Checkbox->IsInFocusChain() &&
                                        b.Checkbox->GetValue() != c.Checked)
                                    {
                                        b.Checkbox->SetValueWithoutNotify(c.Checked);
                                    }
                                }
                                else if (b.Kind == "select")
                                {
                                    if (b.SelectDropdown && !b.SelectDropdown->IsMenuOpen() &&
                                        !b.SelectDropdown->IsInFocusChain())
                                    {
                                        int targetIdx = c.SelectedIndex;
                                        if (const int byVal = InspectorUI::OptionIndexOfValue(b.SelectOptions, c.StringValue);
                                            byVal >= 0)
                                        {
                                            targetIdx = byVal;
                                        }
                                        if (b.SelectDropdown->GetSelectedIndex() != targetIdx)
                                            b.SelectDropdown->SetSelectedIndexWithoutNotify(targetIdx);
                                    }
                                }
                                else if (b.Kind == "output")
                                {
                                    if (b.OutputLabel && b.OutputLabel->GetText() != c.StringValue)
                                        b.OutputLabel->SetText(c.StringValue);
                                }
                                else if (b.Kind == "button" && b.ButtonCtrl)
                                {
                                    if (b.LastPressed != c.Pressed)
                                    {
                                        b.ButtonCtrl->RemoveClass(b.LastPressed ? "primary" : "secondary");
                                        b.ButtonCtrl->AddClass(c.Pressed ? "primary" : "secondary");
                                        b.LastPressed = c.Pressed;
                                    }
                                    if (b.ButtonCtrl->GetText() != c.Label)
                                    {
                                        b.ButtonCtrl->SetText(c.Label);
                                        b.Label = c.Label;
                                    }
                                }
                            }
                        }

                    private:
                        void RequestStructureRebuild()
                        {
                            if (!m_RefreshRequested && m_RefreshInspector)
                            {
                                m_RefreshRequested = true;
                                m_RefreshInspector();
                            }
                        }

                        void UnregisterRefresh()
                        {
                            if (UIManager* mgr = m_RefreshManager.Get(); mgr && m_RefreshToken != 0)
                                mgr->UnregisterPeriodicRefresh(m_RefreshToken);
                            m_RefreshToken = 0;
                        }

                        ThreeJsSession* m_Session = nullptr;
                        std::weak_ptr<bool> m_Alive;
                        std::shared_ptr<bool> m_Syncing;
                        std::function<void()> m_RefreshInspector;
                        std::vector<SyncedControlBinding> m_Bindings;
                        UIManagerRef m_RefreshManager{};
                        uint64_t m_RefreshToken = 0;
                        bool m_RefreshRequested = false;
                    };

                    auto ctrlFoldout = std::make_unique<Foldout>();
                    ctrlFoldout->SetTitle("Page Controls");
                    ctrlFoldout->AddClass("rp-foldout");
                    ctrlFoldout->SetExpanded(true);
                    Foldout* ctrlPtr = ctrlFoldout.get();
                    ctx.Parent->AddChild(std::move(ctrlFoldout));
                    auto refreshInspector = ctx.RequestInspectorRefresh;
                    auto syncing = std::make_shared<bool>(false);
                    std::vector<SyncedControlBinding> syncBindings;
                    syncBindings.reserve(pageControls.size());

                    std::unique_ptr<UIElement> buttonRow;
                    size_t buttonsInRow = 0;
                    auto flushButtonRow = [&ctrlPtr, &buttonRow, &buttonsInRow]() {
                        if (buttonRow)
                        {
                            ctrlPtr->AddChild(std::move(buttonRow));
                            buttonsInRow = 0;
                        }
                    };

                    for (const PageControlDesc& ctrl : pageControls)
                    {
                        const uint32_t idx = ctrl.Index;
                        SyncedControlBinding binding{};
                        binding.Index = idx;
                        binding.Kind = ctrl.Kind;
                        binding.Label = ctrl.Label;

                        if (ctrl.Kind == "range")
                        {
                            flushButtonRow();
                            auto applyRange = [this, alive, idx, syncing](float v) {
                                if (*syncing)
                                    return;
                                const auto lock = alive.lock();
                                if (!lock || !*lock || !m_Session || !m_Session->IsRunning())
                                    return;
                                const std::string js =
                                    "(() => { const els = document.body.querySelectorAll('" +
                                    std::string(kPageControlSelector) + "'); const el = els[" + std::to_string(idx) +
                                    "]; if (!el) return; el.value = String(" + nlohmann::json(v).dump() +
                                    "); const ev = { type: 'input', target: el, currentTarget: el, bubbles: true, "
                                    "preventDefault(){} }; el.dispatchEvent(ev); el.dispatchEvent({ type: 'change', "
                                    "target: el, currentTarget: el, bubbles: true, preventDefault(){} }); })();";
                                std::string err;
                                m_Session->JsRuntime().EvaluateScript(js, "<threejs-page-range>", err);
                                m_NeedsPausedRedraw = true;
                            };
                            auto row = InspectorDrag::AddFloatSliderRow(ctrlPtr, ctrl.Label, ctrl.Value, ctrl.Min,
                                                                        ctrl.Max, applyRange, applyRange);
                            if (row.Slider && ctrl.Step > 0.0f)
                                row.Slider->SetStep(ctrl.Step);
                            binding.RangeSlider = row.Slider;
                            binding.RangeField = row.ValueField;
                        }
                        else if (ctrl.Kind == "number")
                        {
                            flushButtonRow();
                            const float minVal =
                                ctrl.HasMin ? ctrl.Min : -std::numeric_limits<float>::infinity();
                            const float maxVal =
                                ctrl.HasMax ? ctrl.Max : std::numeric_limits<float>::infinity();
                            auto applyNum = [this, alive, idx, syncing](float v) {
                                if (*syncing)
                                    return;
                                const auto lock = alive.lock();
                                if (!lock || !*lock || !m_Session || !m_Session->IsRunning())
                                    return;
                                const std::string js =
                                    "(() => { const els = document.body.querySelectorAll('" +
                                    std::string(kPageControlSelector) + "'); const el = els[" + std::to_string(idx) +
                                    "]; if (!el) return; el.value = String(" + nlohmann::json(v).dump() +
                                    "); el.dispatchEvent({ type: 'input', target: el, currentTarget: el, "
                                    "bubbles: true, preventDefault(){} }); el.dispatchEvent({ type: 'change', "
                                    "target: el, currentTarget: el, bubbles: true, preventDefault(){} }); })();";
                                std::string err;
                                m_Session->JsRuntime().EvaluateScript(js, "<threejs-page-number>", err);
                                m_NeedsPausedRedraw = true;
                            };
                            binding.NumberField = InspectorDrag::AddFloatRowWithDrag(
                                ctrlPtr, ctrl.Label, ctrl.Value, applyNum, applyNum,
                                std::numeric_limits<float>::quiet_NaN(), nullptr, minVal, maxVal);
                        }
                        else if (ctrl.Kind == "color")
                        {
                            flushButtonRow();
                            uint32_t argb = 0xFFFFFFFFu;
                            std::string normHex = "#ffffff";
                            (void)ParseHexColorArgb(ctrl.StringValue, argb, normHex);
                            UIElement* row = InspectorUI::AddRow(ctrlPtr);
                            InspectorUI::AddLabel(row, ctrl.Label);
                            UIElement* field = InspectorUI::AddFieldContainer(row);
                            field->AddClass("inspector-color-swatch-field");

                            auto swatch = std::make_unique<UIElement>();
                            UIElement* swatchPtr = swatch.get();
                            swatchPtr->AddClass("inspector-color-swatch");
                            InspectorUI::StyleColorSwatch(swatchPtr, argb);
                            field->AddChild(std::move(swatch));

                            auto hexField = std::make_unique<TextField>();
                            TextField* hexPtr = hexField.get();
                            hexPtr->AddClass("inspector-input");
                            hexPtr->SetValueWithoutNotify(normHex);
                            hexPtr->SetOnValueChanged([this, alive, idx, swatchPtr, hexPtr, syncing](const std::string& raw) {
                                if (*syncing)
                                    return;
                                uint32_t nextArgb = 0;
                                std::string nextHex;
                                if (!ParseHexColorArgb(raw, nextArgb, nextHex))
                                    return;
                                hexPtr->SetValueWithoutNotify(nextHex);
                                InspectorUI::StyleColorSwatch(swatchPtr, nextArgb);
                                const auto lock = alive.lock();
                                if (!lock || !*lock || !m_Session || !m_Session->IsRunning())
                                    return;
                                const std::string js =
                                    "(() => { const els = document.body.querySelectorAll('" +
                                    std::string(kPageControlSelector) + "'); const el = els[" + std::to_string(idx) +
                                    "]; if (!el) return; el.value = " + nlohmann::json(nextHex).dump() +
                                    "; el.dispatchEvent({ type: 'input', target: el, currentTarget: el, "
                                    "bubbles: true, preventDefault(){} }); el.dispatchEvent({ type: 'change', "
                                    "target: el, currentTarget: el, bubbles: true, preventDefault(){} }); })();";
                                std::string err;
                                m_Session->JsRuntime().EvaluateScript(js, "<threejs-page-color>", err);
                                m_NeedsPausedRedraw = true;
                            });
                            field->AddChild(std::move(hexField));
                            binding.Swatch = swatchPtr;
                            binding.HexField = hexPtr;
                        }
                        else if (ctrl.Kind == "checkbox")
                        {
                            flushButtonRow();
                            binding.Checkbox = InspectorDrag::AddToggleRow(
                                ctrlPtr, ctrl.Label, ctrl.Checked,
                                [this, alive, idx, refreshInspector, syncing](bool v) {
                                    if (*syncing)
                                        return;
                                    const auto lock = alive.lock();
                                    if (!lock || !*lock || !m_Session || !m_Session->IsRunning())
                                        return;
                                    const std::string js =
                                        "(() => { const els = document.body.querySelectorAll('" +
                                        std::string(kPageControlSelector) + "'); const el = els[" +
                                        std::to_string(idx) + "]; if (!el) return; el.checked = " +
                                        std::string(v ? "true" : "false") +
                                        "; el.dispatchEvent({ type: 'input', target: el, currentTarget: el, bubbles: true, "
                                        "preventDefault(){} }); el.dispatchEvent({ type: 'change', target: el, "
                                        "currentTarget: el, bubbles: true, preventDefault(){} }); })();";
                                    std::string err;
                                    m_Session->JsRuntime().EvaluateScript(js, "<threejs-page-checkbox>", err);
                                    m_NeedsPausedRedraw = true;
                                    if (refreshInspector)
                                        refreshInspector();
                                });
                        }
                        else if (ctrl.Kind == "select")
                        {
                            flushButtonRow();
                            std::vector<Dropdown::Option> ddOpts;
                            ddOpts.reserve(ctrl.Options.size());
                            for (const PageControlOption& o : ctrl.Options)
                            {
                                Dropdown::Option opt{};
                                opt.value = o.Value;
                                opt.label = o.Label;
                                ddOpts.push_back(std::move(opt));
                            }
                            Dropdown* dd =
                                InspectorUI::AddDropdownRow(ctrlPtr, ctrl.Label, ddOpts, ctrl.SelectedIndex);
                            dd->SetOnValueChanged(
                                [this, alive, idx, ddOpts, refreshInspector, syncing](const std::string& val) {
                                    if (*syncing)
                                        return;
                                    const auto lock = alive.lock();
                                    if (!lock || !*lock || !m_Session || !m_Session->IsRunning())
                                        return;
                                    const int selIdx = InspectorUI::OptionIndexOfValue(ddOpts, val);
                                    const std::string js =
                                        "(() => { const els = document.body.querySelectorAll('" +
                                        std::string(kPageControlSelector) + "'); const el = els[" +
                                        std::to_string(idx) + "]; if (!el) return; el.value = " +
                                        nlohmann::json(val).dump() + "; el.selectedIndex = " +
                                        std::to_string(std::max(0, selIdx)) +
                                        "; el.dispatchEvent({ type: 'input', target: el, currentTarget: el, "
                                        "bubbles: true, preventDefault(){} }); el.dispatchEvent({ type: 'change', "
                                        "target: el, currentTarget: el, bubbles: true, preventDefault(){} }); })();";
                                    std::string err;
                                    m_Session->JsRuntime().EvaluateScript(js, "<threejs-page-select>", err);
                                    m_NeedsPausedRedraw = true;
                                    if (refreshInspector)
                                        refreshInspector();
                                });
                            binding.SelectDropdown = dd;
                            binding.SelectOptions = std::move(ddOpts);
                        }
                        else if (ctrl.Kind == "output")
                        {
                            flushButtonRow();
                            binding.OutputLabel =
                                InspectorUI::AddReadoutRow(ctrlPtr, ctrl.Label, nullptr, ctrl.StringValue, nullptr);
                        }
                        else if (ctrl.Kind == "button")
                        {
                            if (!buttonRow || buttonsInRow >= 3)
                            {
                                flushButtonRow();
                                buttonRow = std::make_unique<UIElement>();
                                buttonRow->AddClass("inspector-row");
                            }
                            auto btn = std::make_unique<Button>();
                            Button* btnPtr = btn.get();
                            btn->AddClass("small");
                            btn->AddClass(ctrl.Pressed ? "primary" : "secondary");
                            btn->SetText(ctrl.Label);
                            btn->SetOnClick([this, alive, idx, refreshInspector, syncing](UIEvent&) {
                                if (*syncing)
                                    return;
                                const auto lock = alive.lock();
                                if (!lock || !*lock || !m_Session || !m_Session->IsRunning())
                                    return;
                                const std::string js =
                                    "(() => { const els = document.body.querySelectorAll('" +
                                    std::string(kPageControlSelector) + "'); const el = els[" + std::to_string(idx) +
                                    "]; if (!el) return; if (typeof el.click === 'function') el.click(); "
                                    "else el.dispatchEvent({ type: 'click', target: el, currentTarget: el, bubbles: true, "
                                    "preventDefault(){} }); })();";
                                std::string err;
                                m_Session->JsRuntime().EvaluateScript(js, "<threejs-page-button>", err);
                                m_NeedsPausedRedraw = true;
                                if (refreshInspector)
                                    refreshInspector();
                            });
                            buttonRow->AddChild(std::move(btn));
                            ++buttonsInRow;
                            binding.ButtonCtrl = btnPtr;
                            binding.LastPressed = ctrl.Pressed;
                        }
                        syncBindings.push_back(std::move(binding));
                    }
                    flushButtonRow();

                    auto syncHost = std::make_unique<PageControlsSyncHost>(
                        m_Session.get(), alive, syncing, refreshInspector, std::move(syncBindings));
                    ctrlPtr->AddChild(std::move(syncHost));
                }
            }
        });
}

void ThreeJsEditorPlugin::OnEditorAttach(const Editor::EditorHostServices& host)
{
    m_Host = host;
    m_Attached = true;
    RegisterThreeJsSceneComponentAndSchema();
    if (auto* rs = EngineCore::GetInstance().GetRenderServices())
        rs->SetRuntimeExternalPresentManagedByEditor(true);
    std::weak_ptr<bool> alive = m_Alive;

    if (m_Host.RegisterRenderGraphTick && m_RenderGraphTick == 0)
    {
        m_RenderGraphTick = m_Host.RegisterRenderGraphTick(
            [this, alive](uint64_t windowId, UIManager* ui, Rendering::RenderGraph::RGFrame& frame) {
                const auto lock = alive.lock();
                if (!lock || !*lock || !m_Attached)
                    return;
                TickRenderGraph(windowId, ui, frame);
            },
            [this, alive]() {
                const auto lock = alive.lock();
                m_RenderGraphTick = 0;
                if (lock && *lock)
                {
                    ClearExternalViewportOverride();
                    if (m_Session)
                        m_Session->Stop();
                }
            });
    }

    auto& menuRegistry = Editor::EditorMenuRegistry::Get();
    m_RunDemoMenuItem = menuRegistry.RegisterMenuItem({"Tools/Three.js/Run Demo", 0, [this, alive] {
        const auto lock = alive.lock();
        if (!lock || !*lock || !m_Attached)
            return;
        std::filesystem::path sourceRoot;
#ifdef GE_THREEJS_SOURCE_ROOT
        sourceRoot = std::filesystem::path(GE_THREEJS_SOURCE_ROOT);
#endif
        if (m_DemoModal)
        {
            const std::filesystem::path projectRoot = EngineCore::GetInstance().GetWorkspaceRoot();
            m_DemoModal->Show(
                sourceRoot,
                projectRoot,
                [this, alive](const std::filesystem::path& script,
                              const std::filesystem::path& threeRoot,
                              const std::filesystem::path& webRoot,
                              std::string& outError) -> bool
                {
                    const auto innerLock = alive.lock();
                    if (!innerLock || !*innerLock || !m_Attached)
                    {
                        outError = "Three.js editor plugin is no longer attached.";
                        return false;
                    }
                    return StartSession(script, threeRoot, webRoot, 1280, 720, 1.0, outError);
                });
            return;
        }
        const std::filesystem::path demoPath =
            sourceRoot.empty() ? std::filesystem::path{} : (sourceRoot / "Apps" / "WebLibrary" / "examples" / "three" / "main.js");
        std::error_code ec;
        if (demoPath.empty() || !std::filesystem::is_regular_file(demoPath, ec))
        {
            Logger::Log::Warning("[ThreeJsEditorPlugin] Built-in demo script not found at '{}'.", demoPath.string());
            return;
        }
        std::string err;
        if (!StartSession(demoPath, {}, {}, 1280, 720, 1.0, err))
            Logger::Log::Error("[ThreeJsEditorPlugin] Failed to run Three.js demo: {}", err);
    }});

    m_StopMenuItem = menuRegistry.RegisterMenuItem({"Tools/Three.js/Stop Session", 10, [this, alive] {
        const auto lock = alive.lock();
        if (!lock || !*lock || !m_Attached)
            return;
        StopSession(/*userInitiated=*/true);
    }});

    m_TogglePathTracingMenuItem = menuRegistry.RegisterMenuItem({"Tools/Three.js/Toggle Path Tracing", 20, [this, alive] {
        const auto lock = alive.lock();
        if (!lock || !*lock || !m_Attached || !m_Session || !m_Session->IsRunning())
            return;
        ECS::World* world = EngineCore::GetInstance().GetPrimaryWorld();
        if (world && m_MirrorRootEntity.IsValid() && world->IsValid(m_MirrorRootEntity))
        {
            if (auto* sceneComp = world->GetComponentForWrite<Components::ThreeJsScene>(m_MirrorRootEntity))
            {
                sceneComp->PathTracingEnabled = !sceneComp->PathTracingEnabled;
                ApplyPathTracingSettingsFromComponent(*sceneComp);
                NotifyRootComponentEdited(m_MirrorRootEntity);
                return;
            }
        }
        WebGLPathTracingSettings s = m_Session->WebGLRenderer().PathTracingSettings();
        s.Enabled = !s.Enabled;
        m_Session->WebGLRenderer().SetPathTracingSettings(s);
        SyncPathTracingSettingsToRootComponent(s);
        m_NeedsPausedRedraw = true;
    }});

    menuRegistry.RegisterAssetFileMenuItem(
        {"Run Three.js Script",
         0,
         EditorIcons::kPlay,
         [alive](const std::filesystem::path& file) {
             const auto lock = alive.lock();
             if (!lock || !*lock)
                 return false;
             return IsSupportedThreeJsScriptExtension(LowerCaseExtension(file));
         },
         [this, alive](const std::filesystem::path& file) {
             const auto lock = alive.lock();
             if (!lock || !*lock || !m_Attached)
                 return;
             std::string err;
             if (!StartSession(file, {}, {}, 1280, 720, 1.0, err))
                 Logger::Log::Error("[ThreeJsEditorPlugin] Failed to run '{}': {}", file.string(), err);
         }});

    Editor::AssetOpenerRegistry::Get().Register(
        {"threejs.html",
         [alive](std::string_view lowerExt) {
             const auto lock = alive.lock();
             if (!lock || !*lock)
                 return false;
             return IsSupportedHtmlExtension(lowerExt);
         },
         [this, alive](const std::filesystem::path& file) {
             const auto lock = alive.lock();
             if (!lock || !*lock || !m_Attached)
                 return false;
             std::error_code ec;
             if (file.empty() || !std::filesystem::is_regular_file(file, ec))
                 return false;
             std::string err;
             if (!StartSession(file, {}, {}, 1280, 720, 1.0, err))
             {
                 Logger::Log::Error("[ThreeJsEditorPlugin] Failed to open HTML asset '{}': {}", file.string(), err);
                 return false;
             }
             return true;
         }});

    Editor::Picking::EditorPickProvider pickProvider;
    pickProvider.Resolve = [this, alive](ECS::World&, ECS::EntityHandle entity,
                                         Editor::Picking::SyntheticMeshPick& outPick) -> bool {
        const auto lock = alive.lock();
        if (!lock || !*lock || !m_Attached || !m_Session || !m_Session->IsRunning())
            return false;
        if (m_Session->SceneMirror().UsesNativePresentation() || !m_Session->SceneMirror().IsPickableEntity(entity))
            return false;
        const uint64_t gpuId = m_Session->SceneMirror().GetMeshGpuHandleId(entity);
        outPick.MeshGpuHandleId = (gpuId != 0) ? gpuId : kThreeJsProxyPickMeshGpuId;
        outPick.RenderLayers = Rendering::RenderLayerMask::All();
        return true;
    };
    pickProvider.Enumerate =
        [this, alive](ECS::World&,
                      const std::function<void(ECS::EntityHandle, const Editor::Picking::SyntheticMeshPick&)>& emit) {
            const auto lock = alive.lock();
            if (!lock || !*lock || !m_Attached || !m_Session || !m_Session->IsRunning())
                return;
            if (m_Session->SceneMirror().UsesNativePresentation())
                return;
            m_Session->SceneMirror().EnumeratePickableEntities([this, &emit](ECS::EntityHandle entity) {
                Editor::Picking::SyntheticMeshPick pick{};
                const uint64_t gpuId = m_Session->SceneMirror().GetMeshGpuHandleId(entity);
                pick.MeshGpuHandleId = (gpuId != 0) ? gpuId : kThreeJsProxyPickMeshGpuId;
                pick.RenderLayers = Rendering::RenderLayerMask::All();
                emit(entity, pick);
            });
        };
    Editor::Picking::EditorPickProviderRegistry::Get().Register(kThreeJsProxyPickTypeId, std::move(pickProvider));
}

bool ThreeJsEditorPlugin::StartSession(const std::filesystem::path& entryScript,
                                       const std::filesystem::path& explicitThree,
                                       const std::filesystem::path& explicitWeb, int32_t width, int32_t height,
                                       double devicePixelRatio, std::string& outError,
                                       ECS::EntityHandle existingRoot, bool fromAutoBoot)
{
    ECS::World* world = EngineCore::GetInstance().GetPrimaryWorld();
    Engine::Renderer::RenderServices* rs = EngineCore::GetInstance().GetRenderServices();
    if (!world || !rs)
    {
        outError = "Primary ECS World or RenderServices is not available";
        return false;
    }

    const std::filesystem::path projectRoot = EngineCore::GetInstance().GetWorkspaceRoot();
    const std::filesystem::path cleanEntry = StripFileSchemePath(entryScript.string());
    ThreeJsSessionConfig config;
    config.EntryScript = cleanEntry.is_relative() && !projectRoot.empty()
                             ? (projectRoot / cleanEntry).lexically_normal()
                             : cleanEntry.lexically_normal();
    ResolveModuleRoots(config.EntryScript, projectRoot, explicitThree, explicitWeb, config.ThreeRoot,
                       config.WebLibraryRoot);
    const bool inPlayMode = m_Host.IsPlayingOrPaused && m_Host.IsPlayingOrPaused();
    const bool isPaused = m_Host.IsPaused && m_Host.IsPaused();
    const bool activelyPlaying = inPlayMode && !isPaused;
    const bool preserveCameraPose = fromAutoBoot && m_SeededSceneViewCamera && config.EntryScript == m_LastEntry;

    int32_t effectiveW = width;
    int32_t effectiveH = height;

    config.ProjectRoot = projectRoot;
    // Without a render-graph callback nobody consumes the recorded frame.
    // Real editor viewports keep their pending frame until the next render tick.
    config.AutoExecuteStandaloneWebGL = m_RenderGraphTick == 0;
    config.StartPaused = !activelyPlaying;
    config.Viewport.DevicePixelRatio = devicePixelRatio;
    config.Viewport.EnableHardwareAudio = true;

    ECS::EntityHandle rootEntity =
        (existingRoot.IsValid() && world->IsValid(existingRoot) && world->HasComponent<Components::ThreeJsScene>(existingRoot))
            ? existingRoot
            : FindThreeJsSceneEntity(*world);
    bool createdRoot = false;
    if (!rootEntity.IsValid())
    {
        rootEntity = world->CreateEntity();
        if (rootEntity.IsValid())
        {
            world->AddComponentImmediate(rootEntity, Components::Transform{});
            world->AddComponentImmediate(rootEntity, Components::Name{Components::MakeName("Three.js Scene")});
            world->AddComponentImmediate(rootEntity, Components::ThreeJsScene{});
            createdRoot = true;
        }
    }

    bool hasComponentPtSettings = false;
    WebGLPathTracingSettings componentPtSettings{};
    bool updatedRootComponent = false;
    if (rootEntity.IsValid())
    {
        if (auto* sceneComp = world->GetComponentForWrite<Components::ThreeJsScene>(rootEntity))
        {
            hasComponentPtSettings = sceneComp->PathTracingEnabled;
            componentPtSettings = PathTracingSettingsFromComponent(*sceneComp);
            m_ResolutionScale = std::clamp(sceneComp->ResolutionScale, 0.25f, 2.0f);

            const std::filesystem::path prevResolved = ResolveStoredPath(GetEntryScript(*sceneComp), projectRoot);
            const bool sameScript = !prevResolved.empty() && prevResolved == config.EntryScript;
            if (!sameScript)
            {
                ClearNodeOverrides(*sceneComp);
                updatedRootComponent = true;
            }

            const std::string storedEntry = MakeStoredPath(config.EntryScript, projectRoot);
            const std::string storedThree = MakeStoredPath(explicitThree, projectRoot);
            const std::string storedWeb = MakeStoredPath(explicitWeb, projectRoot);
            if (GetEntryScript(*sceneComp) != storedEntry)
            {
                SetEntryScript(*sceneComp, storedEntry);
                updatedRootComponent = true;
            }
            if (GetThreeRoot(*sceneComp) != storedThree)
            {
                SetThreeRoot(*sceneComp, storedThree);
                updatedRootComponent = true;
            }
            if (GetWebLibraryRoot(*sceneComp) != storedWeb)
            {
                SetWebLibraryRoot(*sceneComp, storedWeb);
                updatedRootComponent = true;
            }
            if (!sceneComp->AutoStart)
            {
                sceneComp->AutoStart = true;
                updatedRootComponent = true;
            }
        }
    }

    if (!rootEntity.IsValid())
        m_ResolutionScale = 1.0f;

    if ((effectiveW <= 0 || effectiveH <= 0 || (effectiveW == 1280 && effectiveH == 720)) && m_Host.GetViewportSize)
    {
        uint32_t liveW = 0;
        uint32_t liveH = 0;
        if (m_Host.GetViewportSize(0, liveW, liveH) && liveW >= 64u && liveH >= 64u)
        {
            const uint32_t scaledW =
                static_cast<uint32_t>(std::lround(static_cast<double>(liveW) * m_ResolutionScale));
            const uint32_t scaledH =
                static_cast<uint32_t>(std::lround(static_cast<double>(liveH) * m_ResolutionScale));
            effectiveW = static_cast<int32_t>(std::clamp(scaledW, 64u, 3840u));
            effectiveH = static_cast<int32_t>(std::clamp(scaledH, 64u, 3840u));
        }
    }
    config.Viewport.Width = effectiveW;
    config.Viewport.Height = effectiveH;

    config.MirrorRootEntity = rootEntity;
    std::weak_ptr<bool> alive = m_Alive;
    config.OnWorldStructureChanged = [this, alive]() {
        const auto lock = alive.lock();
        if (!lock || !*lock || !m_Attached)
            return;
        NotifyMirrorStructureChanged();
    };
    config.OnRootComponentEdited = [this, alive](ECS::EntityHandle editedRoot) {
        const auto lock = alive.lock();
        if (!lock || !*lock || !m_Attached)
            return;
        NotifyRootComponentEdited(editedRoot);
    };

    m_LastEntry = config.EntryScript;
    m_LastThreeRoot = explicitThree;
    m_LastWebRoot = explicitWeb;
    m_LastWidth = width;
    m_LastHeight = height;
    m_LastDpr = devicePixelRatio;
    m_HasLastStart = true;
    if (!preserveCameraPose)
        m_SeededSceneViewCamera = false;
    m_LastViewportW = 0;
    m_LastViewportH = 0;
    m_InputForwarder.ReleaseAll(nullptr, EngineCore::GetInstance().GetInputSystem());

    if (!m_Session->Start(config, *world, rs, nullptr, outError))
    {
        if (createdRoot && rootEntity.IsValid() && world->IsValid(rootEntity))
            world->DestroyEntityImmediate(rootEntity);
        if (outError.empty())
            outError = "Failed to start Three.js session";
        return false;
    }

    m_MirrorRootEntity = rootEntity;
    m_ManuallyStoppedRoot = {};
    m_FailedAutoStartKey.clear();

    if (rootEntity.IsValid() && world->IsValid(rootEntity))
    {
        if (const auto* sceneComp = world->GetComponent<Components::ThreeJsScene>(rootEntity))
            m_Session->SyncNativePathTracingFromComponent(*sceneComp);
    }
    if (hasComponentPtSettings && !rootEntity.IsValid())
    {
        m_Session->WebGLRenderer().SetPathTracingSettings(componentPtSettings);
    }
    else if (m_Session->WebGLRenderer().PathTracingSettings().Enabled && rootEntity.IsValid())
    {
        if (auto* sceneComp = world->GetComponentForWrite<Components::ThreeJsScene>(rootEntity))
        {
            if (!sceneComp->PathTracingEnabled)
            {
                WritePathTracingSettingsToComponent(m_Session->WebGLRenderer().PathTracingSettings(), *sceneComp);
                updatedRootComponent = true;
            }
        }
    }

    if (!fromAutoBoot)
    {
        if (createdRoot)
            Editor::NotifyWorldStructure(m_Host.ChangeNotifications, world);
        else if (updatedRootComponent)
            NotifyRootComponentEdited(rootEntity);
    }

    m_Session->Shims().SetClockPaused(!activelyPlaying);
    m_Session->Shims().AudioEngine().SetOutputMuted(!activelyPlaying);
    m_Session->WebGLRenderer().ResetMotionHistory();
    m_Session->WebGLRenderer().SetMotionBlurSettings(
        ResolveThreeJsMotionBlur(world, !(inPlayMode && !activelyPlaying)));
    m_WasInPlayMode = inPlayMode;
    m_NeedsPausedRedraw = false;
    m_LastUsedSceneViewCamera = !inPlayMode;
    m_HasLastSceneViewCamera = false;

    m_LastUpdate = std::chrono::steady_clock::now();
    m_HasLastUpdate = true;
    StartEntryFileWatcher(config.EntryScript);
    if (m_Attached)
        NotifyMirrorStructureChanged();
    return true;
}

void ThreeJsEditorPlugin::StopSession(bool userInitiated)
{
    StopEntryFileWatcher();
    m_InputForwarder.ReleaseAll(m_Session.get(), EngineCore::GetInstance().GetInputSystem());
    ClearExternalViewportOverride();
    if (userInitiated && m_MirrorRootEntity.IsValid())
    {
        m_ManuallyStoppedRoot = m_MirrorRootEntity;
        if (ECS::World* world = EngineCore::GetInstance().GetPrimaryWorld();
            world && world->IsValid(m_MirrorRootEntity))
        {
            if (auto* sceneComp = world->GetComponentForWrite<Components::ThreeJsScene>(m_MirrorRootEntity))
            {
                if (sceneComp->AutoStart)
                {
                    sceneComp->AutoStart = false;
                    NotifyRootComponentEdited(m_MirrorRootEntity);
                }
            }
        }
    }
    m_MirrorRootEntity = {};
    m_PausedByPlayMode = false;
    m_InPlayModePhase = false;
    m_RunningBeforePlay = false;
    m_ResumeAfterEnterPlay = false;
    m_ResumeAfterExitPlay = false;
    m_PendingPlayModeRestart = false;
    m_PlayModeSceneViewActive = false;
    m_LastUsedSceneViewCamera = false;
    m_HasLastSceneViewCamera = false;
    m_HasLastStart = false;
    m_HasLastUpdate = false;
    if (m_Session)
        m_Session->Stop();
    NotifyMirrorStructureChanged();
}

void ThreeJsEditorPlugin::NotifyMirrorStructureChanged()
{
    if (!m_Host.ChangeNotifications)
        return;
    ECS::World* activeWorld = EngineCore::GetInstance().GetPrimaryWorld();
    if (!activeWorld)
        return;
    // Use InspectorRebuild so runtime child mirror churn refreshes Hierarchy without dirtying .scene.
    Editor::EditorChangeNotifications::WorldStructureChangedEvent e{};
    e.world = activeWorld;
    e.kind = Editor::EditorChangeNotifications::ChangeKind::InspectorRebuild;
    e.change = Editor::EditorChangeNotifications::StructureChange::Composition;
    m_Host.ChangeNotifications->NotifyWorldStructureChanged(e);
}

void ThreeJsEditorPlugin::NotifyRootComponentEdited(ECS::EntityHandle rootEntity)
{
    if (!m_Host.ChangeNotifications || !rootEntity.IsValid())
        return;
    if (m_Host.IsPlayingOrPaused && m_Host.IsPlayingOrPaused())
        return;
    ECS::World* activeWorld = EngineCore::GetInstance().GetPrimaryWorld();
    if (!activeWorld || !activeWorld->IsValid(rootEntity))
        return;
    Editor::EditorChangeNotifications::ComponentChangedEvent e{};
    e.world = activeWorld;
    e.entity = rootEntity;
    e.componentType = ECS::GetComponentTypeId<Components::ThreeJsScene>();
    e.kind = Editor::EditorChangeNotifications::ChangeKind::Commit;
    e.Untracked = true;
    m_Host.ChangeNotifications->NotifyComponentChanged(e);
}

void ThreeJsEditorPlugin::TryAutoStartFromWorld()
{
    ECS::World* world = EngineCore::GetInstance().GetPrimaryWorld();
    if (!world || !EngineCore::GetInstance().GetRenderServices())
        return;

    ECS::EntityHandle candidate{};
    world->Query<ECS::Read<Components::ThreeJsScene>>().Each(
        [&candidate](ECS::EntityHandle e, const Components::ThreeJsScene& comp) {
            if (!candidate.IsValid() && comp.AutoStart && !GetEntryScript(comp).empty())
                candidate = e;
        });
    if (!candidate.IsValid())
        return;
    if (candidate == m_ManuallyStoppedRoot)
        return;

    const auto* comp = world->GetComponent<Components::ThreeJsScene>(candidate);
    if (!comp)
        return;
    const std::filesystem::path projectRoot = EngineCore::GetInstance().GetWorkspaceRoot();
    const std::filesystem::path entry = ResolveStoredPath(GetEntryScript(*comp), projectRoot);
    if (entry.empty())
        return;
    const std::string key = AutoStartKey(candidate, entry);
    if (key == m_FailedAutoStartKey)
        return;

    const std::filesystem::path explicitThree = ResolveStoredPath(GetThreeRoot(*comp), projectRoot);
    const std::filesystem::path explicitWeb = ResolveStoredPath(GetWebLibraryRoot(*comp), projectRoot);

    std::string err;
    if (!StartSession(entry, explicitThree, explicitWeb, 1280, 720, 1.0, err, candidate, /*fromAutoBoot=*/true))
    {
        m_FailedAutoStartKey = key;
        Logger::Log::Error("[ThreeJsEditorPlugin] Failed to auto-start ThreeJsScene '{}': {}", entry.string(), err);
    }
}

void ThreeJsEditorPlugin::CollectSelectionMaskParts(ECS::World& /*world*/, ECS::EntityHandle entity,
                                                      std::vector<Editor::SelectionMaskPart>& outParts)
{
    if (!m_Attached || !m_Session || !m_Session->IsRunning())
        return;
    if (m_Session->SceneMirror().UsesNativePresentation())
        return;
    const uint64_t gpuId = m_Session->SceneMirror().GetMeshGpuHandleId(entity);
    if (gpuId == 0)
        return;
    Editor::SelectionMaskPart part{};
    part.MeshGpuHandleId = gpuId;
    outParts.push_back(part);
}

void ThreeJsEditorPlugin::TickRenderGraph(uint64_t windowId, UIManager* ui, Rendering::RenderGraph::RGFrame& frame)
{
    if (!ui || !m_Session || !m_Session->IsRunning())
        return;

    uint32_t vpW = 0;
    uint32_t vpH = 0;
    if (!m_Host.GetViewportSize || !m_Host.GetViewportSize(windowId, vpW, vpH))
        return;

    vpW = std::clamp(static_cast<uint32_t>(std::lround(static_cast<double>(vpW) * m_ResolutionScale)), 64u, 3840u);
    vpH = std::clamp(static_cast<uint32_t>(std::lround(static_cast<double>(vpH) * m_ResolutionScale)), 64u, 3840u);
    if (vpW != m_LastViewportW || vpH != m_LastViewportH)
    {
        m_LastViewportW = vpW;
        m_LastViewportH = vpH;
        m_NeedsPausedRedraw = true;
        m_Session->Shims().ResizeViewport(static_cast<int32_t>(vpW), static_cast<int32_t>(vpH), 1.0);
        std::string resizeErr;
        m_Session->JsRuntime().EvaluateScript("window.dispatchEvent({ type: 'resize' });", "<threejs-resize>",
                                              resizeErr);
    }

    if (m_Session->SceneMirror().UsesNativePresentation())
    {
        ClearExternalViewportOverride();
        if (m_Host.SetExternalGameViewActive)
            m_Host.SetExternalGameViewActive(windowId, false);
        return;
    }

    NativeWebGLRenderer& gl = m_Session->WebGLRenderer();
    if (!gl.IsInitialized() || !gl.HasUsedWebGL())
        return;

    const Rendering::TextureHandle outTex = gl.EnsureAndGetOutputTexture();
    if (!outTex.IsValid())
        return;

    const uint32_t outW = gl.OutputWidth();
    const uint32_t outH = gl.OutputHeight();
    const Rendering::ResourceState initState =
        (gl.HasRecordedPasses() || gl.HasPendingExternalPresent() || gl.HasPendingPathTraceFrame())
            ? gl.PrimaryColorState()
            : Rendering::ResourceState::ShaderResource;
    const Rendering::RenderGraph::RGTexture rgTex =
        frame.ImportExternalTexture("ThreeJs.WebGLOutput", outTex, initState, Rendering::TextureFormat::RGBA8_UNORM);
    if (!rgTex.IsValid())
        return;

    if (gl.HasRecordedPasses() || gl.HasPendingExternalPresent() || gl.HasPendingPathTraceFrame())
    {
        ThreeJsSession* session = m_Session.get();
        frame.AddPass(
            "ThreeJs.WebGLRenderer", Rendering::PassPhase::kOverlay,
            [rgTex](Rendering::RenderGraph::RGPassBuilder& p) {
                p.Write(rgTex, Rendering::RenderGraph::RGTextureWrite::CopyDst);
            },
            [session](Rendering::RenderGraph::RGContext& ctx) {
                const auto gpuStart = std::chrono::steady_clock::now();
                session->WebGLRenderer().NotifyPrimaryColorState(Rendering::ResourceState::CopyDest);
                session->WebGLRenderer().RecordFrame(*ctx.Cmd, Rendering::ResourceState::CopyDest);
                session->RecordGpuTimingSample(
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - gpuStart).count());
            });
        gl.NotifyPrimaryColorState(Rendering::ResourceState::ShaderResource);
    }

    const bool playing = m_Host.IsPlayingOrPaused && m_Host.IsPlayingOrPaused();
    bool drawSceneOverlays = !playing;
    if (playing && m_LastUsedSceneViewCamera)
    {
        Editor::EditorViewportState vpState{};
        const bool gameViewVisible =
            m_Host.GetViewportState && m_Host.GetViewportState(windowId, vpState) && vpState.GameViewVisible;
        drawSceneOverlays = !gameViewVisible;
    }
    if (drawSceneOverlays && m_Host.DeclareExternalSceneOverlaysRG)
        m_Host.DeclareExternalSceneOverlaysRG(windowId, frame, rgTex);

    ui->SetExternalTextureRG("scene_main", outW, outH, UI::UITextureSpace::SdrFinalized(),
                             Rendering::TextureFormat::RGBA8_UNORM);
    ui->PublishExternalTextureRG("scene_main", frame, rgTex);
    ui->SetExternalTextureRG("game_main", outW, outH, UI::UITextureSpace::SdrFinalized(),
                             Rendering::TextureFormat::RGBA8_UNORM);
    ui->PublishExternalTextureRG("game_main", frame, rgTex);
    if (m_Host.SetExternalGameViewActive)
        m_Host.SetExternalGameViewActive(windowId, true);
    if (m_Host.SetExternalViewportOverride)
    {
        m_Host.SetExternalViewportOverride(windowId, true);
        m_ExternalViewportActive = true;
    }
}

void ThreeJsEditorPlugin::ClearExternalViewportOverride()
{
    if (m_ExternalViewportActive && m_Host.SetExternalViewportOverride)
    {
        m_Host.SetExternalViewportOverride(0, false);
        m_ExternalViewportActive = false;
    }
}

void ThreeJsEditorPlugin::StartEntryFileWatcher(const std::filesystem::path& entryScript)
{
    std::error_code ec;
    const std::filesystem::path normEntry = entryScript.lexically_normal();
    const std::filesystem::path watchDir = normEntry.parent_path();
    if (watchDir.empty() || !std::filesystem::exists(watchDir, ec))
    {
        StopEntryFileWatcher();
        return;
    }

    if (m_EntryWatcher && m_EntryWatcher->IsWatching() && m_WatchedDir == watchDir)
    {
        std::lock_guard<std::mutex> lock(m_WatcherMutex);
        m_WatchedEntry = normEntry;
        m_PendingHotReload = false;
        return;
    }

    StopEntryFileWatcher();
    m_EntryWatcher = std::make_unique<FileWatcher>();
    {
        std::lock_guard<std::mutex> lock(m_WatcherMutex);
        m_WatchedDir = watchDir;
        m_WatchedEntry = normEntry;
        m_PendingHotReload = false;
    }
    m_EntryWatcher->SetCallback([this](const FileChangeEvent& ev) {
        if (ev.Type == FileChangeType::Deleted)
            return;
        std::lock_guard<std::mutex> lock(m_WatcherMutex);
        const bool sameEntry = (!m_WatchedEntry.empty() && ev.Path.lexically_normal() == m_WatchedEntry);
        if (!sameEntry && !IsWatchedHotReloadExtension(ev.Path))
            return;
        m_PendingHotReload = true;
        m_HotReloadQueuedAt = std::chrono::steady_clock::now();
    });
    if (!m_EntryWatcher->StartWatching(watchDir, /*recursive=*/false))
    {
        m_EntryWatcher.reset();
        std::lock_guard<std::mutex> lock(m_WatcherMutex);
        m_WatchedDir.clear();
        m_WatchedEntry.clear();
        m_PendingHotReload = false;
    }
}

void ThreeJsEditorPlugin::StopEntryFileWatcher()
{
    if (m_EntryWatcher)
    {
        m_EntryWatcher->StopWatching();
        m_EntryWatcher.reset();
    }
    std::lock_guard<std::mutex> lock(m_WatcherMutex);
    m_WatchedDir.clear();
    m_WatchedEntry.clear();
    m_PendingHotReload = false;
}

bool ThreeJsEditorPlugin::ShouldUseSceneViewCameraInPlayMode(const Editor::EditorViewportState& vpState,
                                                             bool cameraChanged)
{
    if (vpState.SceneViewVisible && !vpState.GameViewVisible)
    {
        m_PlayModeSceneViewActive = true;
        return true;
    }
    if (!vpState.SceneViewVisible)
    {
        m_PlayModeSceneViewActive = false;
        return false;
    }
    // Both Scene View and Game View are visible side-by-side: follow whichever view the user interacts with.
    if (vpState.SceneViewMouseCaptured || cameraChanged)
        m_PlayModeSceneViewActive = true;
    else if (vpState.GameViewHasInputFocus)
        m_PlayModeSceneViewActive = false;
    return m_PlayModeSceneViewActive;
}

void ThreeJsEditorPlugin::AttachSceneMirrorIfNeeded()
{
    if (!m_Session || !m_Session->IsRunning())
        return;
    const bool hasActiveRenderer = m_Session->SceneMirror().UsesNativePresentation() ||
                                   m_Session->WebGLRenderer().HasUsedWebGL() || m_Session->WebGL2Context().IsActive() ||
                                   m_Session->WebGpuBridge().IsActive();
    if (!hasActiveRenderer)
        return;

    ECS::World* world = EngineCore::GetInstance().GetPrimaryWorld();
    if (!world)
        return;

    ThreeJsSceneMirror& mirror = m_Session->SceneMirror();
    if (mirror.IsAttached() && mirror.World() == world)
    {
        if (m_MirrorRootEntity.IsValid() &&
            (!world->IsValid(m_MirrorRootEntity) ||
             !world->HasComponent<Components::ThreeJsScene>(m_MirrorRootEntity)))
        {
            StopSession(/*userInitiated=*/false);
        }
        return;
    }

    const ECS::EntityHandle foundRoot = FindThreeJsSceneEntity(*world);
    if (!foundRoot.IsValid())
    {
        StopSession(/*userInitiated=*/false);
        return;
    }

    const auto* sceneComp = world->GetComponent<Components::ThreeJsScene>(foundRoot);
    const std::filesystem::path projectRoot = EngineCore::GetInstance().GetWorkspaceRoot();
    const std::filesystem::path foundEntry =
        sceneComp ? ResolveStoredPath(GetEntryScript(*sceneComp), projectRoot)
                  : std::filesystem::path{};
    if (!foundEntry.empty() && !m_LastEntry.empty() && foundEntry != m_LastEntry)
    {
        StopSession(/*userInitiated=*/false);
        return;
    }

    m_MirrorRootEntity = foundRoot;
    mirror.Shutdown();
    std::weak_ptr<bool> alive = m_Alive;
    mirror.Attach(
        world, EngineCore::GetInstance().GetRenderServices(), foundRoot,
        [this, alive]() {
            const auto lock = alive.lock();
            if (!lock || !*lock || !m_Attached)
                return;
            NotifyMirrorStructureChanged();
        },
        [this, alive](ECS::EntityHandle editedRoot) {
            const auto lock = alive.lock();
            if (!lock || !*lock || !m_Attached)
                return;
            NotifyRootComponentEdited(editedRoot);
        });
}

void ThreeJsEditorPlugin::SyncEditCameraToSession()
{
    if (!m_Session || !m_Session->IsRunning())
        return;
    const bool hasActiveRenderer = m_Session->SceneMirror().UsesNativePresentation() ||
                                   m_Session->WebGLRenderer().HasUsedWebGL() || m_Session->WebGL2Context().IsActive() ||
                                   m_Session->WebGpuBridge().IsActive();
    if (!hasActiveRenderer)
        return;

    NativeWebGLBridge& bridge = m_Session->WebGLBridge();
    if (!m_SeededSceneViewCamera && bridge.HasInitialAppCamera() && m_Host.SetSceneViewCameraPose)
    {
        const AppCameraSnapshot& appCam = bridge.InitialAppCamera();
        const float eyeL[3] = {appCam.Position[0], appCam.Position[1], -appCam.Position[2]};
        float fwdL[3] = {appCam.Forward[0], appCam.Forward[1], -appCam.Forward[2]};
        if (!Normalize3(fwdL))
        {
            fwdL[0] = 0.0f;
            fwdL[1] = 0.0f;
            fwdL[2] = 1.0f;
        }
        const float yawDeg = std::atan2(fwdL[2], fwdL[0]) * (180.0f / kPiF);
        const float pitchDeg = std::asin(std::clamp(fwdL[1], -0.999f, 0.999f)) * (180.0f / kPiF);
        const float eyeDist = std::sqrt(Dot3(eyeL, eyeL));
        const float orbitDist = std::clamp(eyeDist, 4.0f, 40.0f);
        m_Host.SetSceneViewCameraPose(0, eyeL[0], eyeL[1], eyeL[2], yawDeg, pitchDeg, orbitDist);
        m_SeededSceneViewCamera = true;
    }

    Editor::EditorSceneViewCameraSnapshot snap{};
    if (m_Host.GetSceneViewCamera && m_Host.GetSceneViewCamera(0, snap))
    {
        const uint32_t outW = m_Session->WebGLRenderer().OutputWidth();
        const uint32_t outH = m_Session->WebGLRenderer().OutputHeight();
        bridge.SetEditCameraOverride(BuildEditCameraOverride(snap, bridge.InitialAppCamera(), outW, outH));
    }
}

void ThreeJsEditorPlugin::OnEditorUpdate()
{
    if (m_HasLastStart)
    {
        bool shouldReload = false;
        {
            std::lock_guard<std::mutex> lock(m_WatcherMutex);
            if (m_PendingHotReload &&
                (std::chrono::steady_clock::now() - m_HotReloadQueuedAt) >= std::chrono::milliseconds(250))
            {
                m_PendingHotReload = false;
                shouldReload = true;
            }
        }
        if (shouldReload)
        {
            Logger::Log::Info("[ThreeJsEditorPlugin] Reloading entry '{}' after file change.", m_LastEntry.string());
            std::string reloadErr;
            if (!StartSession(m_LastEntry, m_LastThreeRoot, m_LastWebRoot, m_LastWidth, m_LastHeight, m_LastDpr,
                              reloadErr, m_MirrorRootEntity, /*fromAutoBoot=*/true))
            {
                Logger::Log::Error("[ThreeJsEditorPlugin] Hot-reload failed for '{}': {}", m_LastEntry.string(),
                                   reloadErr);
            }
            return;
        }
    }

    const bool inPlayMode = (m_Host.IsPlayingOrPaused && m_Host.IsPlayingOrPaused()) || m_InPlayModePhase;
    const bool isPaused = (m_Host.IsPaused && m_Host.IsPaused()) || m_PausedByPlayMode;
    const bool activelyPlaying = inPlayMode && !isPaused;

    if (m_PendingPlayModeRestart && m_HasLastStart)
    {
        m_PendingPlayModeRestart = false;
        std::string err;
        if (!StartSession(m_LastEntry, m_LastThreeRoot, m_LastWebRoot, m_LastWidth, m_LastHeight, m_LastDpr, err))
            Logger::Log::Error("[ThreeJsEditorPlugin] Failed to restart session for Play Mode: {}", err);
        return;
    }

    if (!m_Session || !m_Session->IsRunning())
    {
        m_HasLastUpdate = false;
        m_SeededSceneViewCamera = false;
        m_WasInPlayMode = inPlayMode;
        m_NeedsPausedRedraw = false;
        m_LastUsedSceneViewCamera = false;
        m_HasLastSceneViewCamera = false;
        ClearExternalViewportOverride();
        TryAutoStartFromWorld();
        if (!m_Session || !m_Session->IsRunning())
            return;
    }

    AttachSceneMirrorIfNeeded();
    if (!m_Session || !m_Session->IsRunning())
        return;

    if (ECS::World* world = EngineCore::GetInstance().GetPrimaryWorld();
        world && m_MirrorRootEntity.IsValid() && world->IsValid(m_MirrorRootEntity))
    {
        if (const auto* sceneComp = world->GetComponent<Components::ThreeJsScene>(m_MirrorRootEntity))
            m_Session->SyncNativePathTracingFromComponent(*sceneComp);
    }

    const bool prevInPlayMode = m_WasInPlayMode;
    m_WasInPlayMode = inPlayMode;
    if (prevInPlayMode && !inPlayMode && m_HasLastStart)
    {
        if (ECS::World* world = EngineCore::GetInstance().GetPrimaryWorld())
        {
            const ECS::EntityHandle restoredRoot = FindThreeJsSceneEntity(*world);
            if (restoredRoot.IsValid())
            {
                std::string err;
                if (!StartSession(m_LastEntry, m_LastThreeRoot, m_LastWebRoot, m_LastWidth, m_LastHeight, m_LastDpr,
                                  err, restoredRoot, /*fromAutoBoot=*/true))
                {
                    Logger::Log::Error("[ThreeJsEditorPlugin] Failed to reset ThreeJsScene after Play Mode: {}", err);
                }
            }
            else
            {
                StopSession(/*userInitiated=*/false);
            }
        }
        return;
    }

    m_Session->Shims().SetClockPaused(!activelyPlaying);
    m_Session->Shims().AudioEngine().SetOutputMuted(!activelyPlaying);
    if (!prevInPlayMode && inPlayMode)
        m_Session->WebGLRenderer().ResetMotionHistory();
    if (inPlayMode && isPaused)
        m_Session->WebGLRenderer().ResetMotionHistory();
    m_Session->WebGLRenderer().SetMotionBlurSettings(
        ResolveThreeJsMotionBlur(EngineCore::GetInstance().GetPrimaryWorld(), !(inPlayMode && isPaused)));

    Editor::EditorSceneViewCameraSnapshot currentSnap{};
    const bool hasCurrentSnap = m_Host.GetSceneViewCamera && m_Host.GetSceneViewCamera(0, currentSnap);
    const bool cameraChanged =
        hasCurrentSnap && m_HasLastSceneViewCamera && CameraSnapshotChanged(m_LastSceneViewCamera, currentSnap);

    bool useSceneViewCamera = !inPlayMode && !m_Session->SceneMirror().UsesNativePresentation();
    Editor::EditorViewportState vpState{};
    const bool hasViewportState = m_Host.GetViewportState && m_Host.GetViewportState(0, vpState);
    if (inPlayMode && hasViewportState)
        useSceneViewCamera = ShouldUseSceneViewCameraInPlayMode(vpState, cameraChanged);

    if (useSceneViewCamera != m_LastUsedSceneViewCamera)
    {
        m_Session->WebGLRenderer().ResetMotionHistory();
        if (inPlayMode && isPaused)
            m_NeedsPausedRedraw = true;
        m_LastUsedSceneViewCamera = useSceneViewCamera;
    }

    if (useSceneViewCamera)
    {
        m_InputForwarder.ReleaseAll(m_Session.get(), EngineCore::GetInstance().GetInputSystem());
        if (!m_Session->SceneMirror().UsesNativePresentation())
            SyncEditCameraToSession();
        if (inPlayMode && isPaused && cameraChanged)
            m_NeedsPausedRedraw = true;
    }
    else
    {
        m_Session->WebGLBridge().ClearEditCameraOverride();
        if (activelyPlaying && !vpState.SceneViewMouseCaptured)
            m_InputForwarder.ForwardInput(*m_Session, EngineCore::GetInstance().GetInputSystem());
        else
            m_InputForwarder.ReleaseAll(m_Session.get(), EngineCore::GetInstance().GetInputSystem());
    }

    if (hasCurrentSnap)
    {
        if (useSceneViewCamera && m_Host.GetSceneViewCamera)
            m_Host.GetSceneViewCamera(0, currentSnap);
        m_LastSceneViewCamera = currentSnap;
        m_HasLastSceneViewCamera = true;
    }

    // A hidden viewport skips TickRenderGraph. Keep one complete frame for its
    // return instead of appending every hidden tick to the same command list.
    if (!m_Session->SceneMirror().UsesNativePresentation() && m_Session->WebGLRenderer().HasRecordedPasses())
    {
        m_HasLastUpdate = false;
        return;
    }

    if (inPlayMode && isPaused)
    {
        m_HasLastUpdate = false;
        const bool hasActiveRenderer = m_Session->SceneMirror().UsesNativePresentation() ||
                                   m_Session->WebGLRenderer().HasUsedWebGL() ||
                                       m_Session->WebGL2Context().IsActive() || m_Session->WebGpuBridge().IsActive();
        const bool needsWebGlPausedRedraw =
            hasActiveRenderer && (m_NeedsPausedRedraw || m_Session->SceneMirror().HasPendingReplayOverrides());
        if (needsWebGlPausedRedraw)
        {
            m_NeedsPausedRedraw = false;
            std::string err;
            if (!m_Session->Tick(0.0f, err))
            {
                Logger::Log::Error("[ThreeJsEditorPlugin] Stopping session after error: {}", err);
                StopSession(/*userInitiated=*/false);
            }
        }
        return;
    }

    float dt = 0.0f;
    if (activelyPlaying)
    {
        const auto now = std::chrono::steady_clock::now();
        dt = m_HasLastUpdate
                 ? std::clamp(std::chrono::duration<float>(now - m_LastUpdate).count(), 0.0f, 0.25f)
                 : (1.0f / 60.0f);
        m_LastUpdate = now;
        m_HasLastUpdate = true;
    }
    else
    {
        m_HasLastUpdate = false;
    }

    std::string err;
    if (!m_Session->Tick(dt, err))
    {
        Logger::Log::Error("[ThreeJsEditorPlugin] Stopping session after error: {}", err);
        StopSession(/*userInitiated=*/false);
    }
}

void ThreeJsEditorPlugin::OnSceneInvalidated()
{
    StopSession(/*userInitiated=*/false);
}

void ThreeJsEditorPlugin::OnPlayModeStateChanged(Editor::EditorPlayModePhase phase)
{
    switch (phase)
    {
    case Editor::EditorPlayModePhase::EnteringPlay:
        m_PausedByPlayMode = false;
        m_InPlayModePhase = false;
        m_ResumeAfterExitPlay = false;
        m_PlayModeSceneViewActive = false;
        m_InputForwarder.ReleaseAll(m_Session.get(), EngineCore::GetInstance().GetInputSystem());
        if (m_Session && m_Session->IsRunning())
        {
            m_RunningBeforePlay = m_HasLastStart;
            if (m_Session->WebGLRenderer().HasUsedWebGL() && !m_Session->SceneMirror().UsesNativePresentation())
            {
                // Tear down mirror proxies before PlayModeManager snapshots the world; OnEditorUpdate re-attaches.
                m_Session->SceneMirror().Shutdown();
                m_ResumeAfterEnterPlay = false;
            }
            else
            {
                // Tear down transient ECS-bridged Three.js entities before snapshot capture, then restart on Play.
                m_ResumeAfterEnterPlay = m_HasLastStart;
                m_Session->Stop();
                m_HasLastUpdate = false;
            }
        }
        else
        {
            m_RunningBeforePlay = false;
            m_ResumeAfterEnterPlay = false;
        }
        break;
    case Editor::EditorPlayModePhase::Play:
        m_PausedByPlayMode = false;
        m_InPlayModePhase = true;
        if (m_ResumeAfterEnterPlay && m_HasLastStart)
        {
            m_ResumeAfterEnterPlay = false;
            std::string err;
            if (!StartSession(m_LastEntry, m_LastThreeRoot, m_LastWebRoot, m_LastWidth, m_LastHeight, m_LastDpr, err))
                Logger::Log::Error("[ThreeJsEditorPlugin] Failed to resume session in Play Mode: {}", err);
        }
        break;
    case Editor::EditorPlayModePhase::Paused:
        m_PausedByPlayMode = true;
        m_InPlayModePhase = true;
        m_HasLastUpdate = false;
        m_InputForwarder.ReleaseAll(m_Session.get(), EngineCore::GetInstance().GetInputSystem());
        break;
    case Editor::EditorPlayModePhase::ExitingPlay:
        m_PausedByPlayMode = false;
        m_InPlayModePhase = false;
        m_ResumeAfterEnterPlay = false;
        m_PlayModeSceneViewActive = false;
        m_InputForwarder.ReleaseAll(m_Session.get(), EngineCore::GetInstance().GetInputSystem());
        m_ResumeAfterExitPlay = m_RunningBeforePlay && m_HasLastStart;
        if (m_Session && m_Session->IsRunning())
        {
            if (m_Session->WebGLRenderer().HasUsedWebGL() && !m_Session->SceneMirror().UsesNativePresentation())
            {
                m_Session->SceneMirror().Shutdown();
            }
            else
            {
                m_Session->Stop();
                m_HasLastUpdate = false;
            }
        }
        break;
    case Editor::EditorPlayModePhase::Edit:
    case Editor::EditorPlayModePhase::ChangeReview:
        m_PausedByPlayMode = false;
        m_InPlayModePhase = false;
        m_PlayModeSceneViewActive = false;
        if (m_ResumeAfterEnterPlay || m_ResumeAfterExitPlay)
        {
            m_ResumeAfterEnterPlay = false;
            m_ResumeAfterExitPlay = false;
            m_RunningBeforePlay = false;
            if (m_HasLastStart)
            {
                ECS::World* world = EngineCore::GetInstance().GetPrimaryWorld();
                const ECS::EntityHandle restoredRoot = world ? FindThreeJsSceneEntity(*world) : ECS::EntityHandle{};
                const bool isWebGL = m_Session && m_Session->WebGLRenderer().HasUsedWebGL();
                if (!isWebGL || restoredRoot.IsValid())
                {
                    std::string err;
                    if (!StartSession(m_LastEntry, m_LastThreeRoot, m_LastWebRoot, m_LastWidth, m_LastHeight,
                                      m_LastDpr, err, restoredRoot, /*fromAutoBoot=*/true))
                        Logger::Log::Error("[ThreeJsEditorPlugin] Failed to restore session after Play Mode: {}", err);
                }
                else
                {
                    StopSession(/*userInitiated=*/false);
                }
            }
        }
        else
        {
            m_RunningBeforePlay = false;
        }
        break;
    }
}

void ThreeJsEditorPlugin::OnEditorShutdown()
{
    StopEntryFileWatcher();
    if (auto* rs = EngineCore::GetInstance().GetRenderServices())
        rs->SetRuntimeExternalPresentManagedByEditor(false);
    m_Attached = false;
    m_PendingPlayModeRestart = false;
    ClearExternalViewportOverride();
    if (m_Alive)
        *m_Alive = false;
    if (m_RenderGraphTick != 0 && m_Host.UnregisterRenderGraphTick)
        m_Host.UnregisterRenderGraphTick(m_RenderGraphTick);
    m_RenderGraphTick = 0;
    m_Host = {};
    m_RunDemoMenuItem.Reset();
    m_StopMenuItem.Reset();
    m_TogglePathTracingMenuItem.Reset();
    StopSession(/*userInitiated=*/false);
}

bool ThreeJsEditorPlugin::TryInvokeCommand(std::string_view method, const nlohmann::json& params,
                                           nlohmann::json& outResult)
{
    const bool isPaused = (m_Host.IsPaused && m_Host.IsPaused()) || m_PausedByPlayMode;
    if (method == "threejs_status")
    {
        outResult = StatusJson(m_Session->GetStatus(), isPaused, m_LastUsedSceneViewCamera);
        return true;
    }

    if (method == "threejs_stop")
    {
        StopSession(/*userInitiated=*/true);
        outResult = StatusJson(m_Session->GetStatus(), false, false);
        outResult["stopped"] = true;
        return true;
    }

    if (method == "threejs_run")
    {
        if (!params.contains("entry") || !params["entry"].is_string())
        {
            outResult = nlohmann::json{{"error", "threejs_run requires string parameter 'entry'"}};
            return true;
        }

        const std::filesystem::path projectRoot = EngineCore::GetInstance().GetWorkspaceRoot();
        const std::filesystem::path entry = StripFileSchemePath(params["entry"].get<std::string>());
        const std::filesystem::path explicitThree = ResolvePathParam(params, "threeRoot", projectRoot);
        const std::filesystem::path explicitWeb = ResolvePathParam(params, "webLibraryRoot", projectRoot);

        std::string err;
        if (!StartSession(entry, explicitThree, explicitWeb, params.value("width", 1280), params.value("height", 720),
                          params.value("devicePixelRatio", 1.0), err))
        {
            outResult = nlohmann::json{{"error", err}};
            return true;
        }

        outResult = StatusJson(m_Session->GetStatus(), isPaused, m_LastUsedSceneViewCamera);
        return true;
    }

    if (method == "threejs_dispatch_key")
    {
        if (!m_Session || !m_Session->IsRunning())
        {
            outResult = nlohmann::json{{"error", "No running Three.js session"}};
            return true;
        }
        const std::string code = params.value("code", std::string("KeyW"));
        const std::string key = params.value("key", ThreeJsInputForwarder::DomKeyFromCode(code));
        const bool down = params.value("down", true);
        const nlohmann::json evJson = {{"type", down ? "keydown" : "keyup"}, {"code", code}, {"key", key}};
        std::string err;
        const std::string js = "(() => { const e = " + evJson.dump() +
                               "; e.ctrlKey=false; e.metaKey=false; e.altKey=false; e.repeat=false; "
                               "e.target=document.body; e.preventDefault=function(){}; window.dispatchEvent(e); })();";
        const bool ok = m_Session->JsRuntime().EvaluateScript(js, "<threejs-debug-key>", err);
        outResult = ok ? StatusJson(m_Session->GetStatus(), isPaused, m_LastUsedSceneViewCamera)
                       : nlohmann::json{{"error", err}};
        return true;
    }

    if (method == "threejs_set_path_tracing")
    {
        if (!m_Session || !m_Session->IsRunning())
        {
            outResult = nlohmann::json{{"error", "No running Three.js session"}};
            return true;
        }
        ECS::World* world = EngineCore::GetInstance().GetPrimaryWorld();
        if (world && m_MirrorRootEntity.IsValid() && world->IsValid(m_MirrorRootEntity))
        {
            if (auto* sceneComp = world->GetComponentForWrite<Components::ThreeJsScene>(m_MirrorRootEntity))
            {
                sceneComp->PathTracingEnabled = params.value("enabled", !sceneComp->PathTracingEnabled);
                sceneComp->UseNativePathTracer =
                    params.value("useNativePathTracer", sceneComp->UseNativePathTracer);
                sceneComp->PathTracingMaxBounces =
                    std::clamp(params.value("maxBounces", sceneComp->PathTracingMaxBounces), 1u, 12u);
                sceneComp->PathTracingSamplesPerPixel =
                    std::clamp(params.value("samplesPerPixel", sceneComp->PathTracingSamplesPerPixel), 1u, 16u);
                sceneComp->PathTracingAccumulate = params.value("accumulate", sceneComp->PathTracingAccumulate);
                sceneComp->PathTracingExposure = std::max(0.05f, params.value("exposure", sceneComp->PathTracingExposure));
                sceneComp->PathTracingSkyIntensity =
                    std::max(0.05f, params.value("skyIntensity", sceneComp->PathTracingSkyIntensity));
                sceneComp->PathTracingDenoise = params.value("denoise", sceneComp->PathTracingDenoise);
                sceneComp->PathTracingDenoiseStrength =
                    std::clamp(params.value("denoiseStrength", sceneComp->PathTracingDenoiseStrength), 0.0f, 2.0f);
                sceneComp->PathTracingDenoiseIterations =
                    std::clamp(params.value("denoiseIterations", sceneComp->PathTracingDenoiseIterations), 1u, 5u);
                ApplyPathTracingSettingsFromComponent(*sceneComp);
                NotifyRootComponentEdited(m_MirrorRootEntity);
                outResult = StatusJson(m_Session->GetStatus(), isPaused, m_LastUsedSceneViewCamera);
                return true;
            }
        }
        WebGLPathTracingSettings s = m_Session->WebGLRenderer().PathTracingSettings();
        s.Enabled = params.value("enabled", !s.Enabled);
        s.MaxBounces = std::clamp(params.value("maxBounces", s.MaxBounces), 1u, 12u);
        s.SamplesPerPixel = std::clamp(params.value("samplesPerPixel", s.SamplesPerPixel), 1u, 16u);
        s.Accumulate = params.value("accumulate", s.Accumulate);
        s.Exposure = std::max(0.05f, params.value("exposure", s.Exposure));
        s.SkyIntensity = std::max(0.05f, params.value("skyIntensity", s.SkyIntensity));
        s.Denoise = params.value("denoise", s.Denoise);
        s.DenoiseStrength = std::clamp(params.value("denoiseStrength", s.DenoiseStrength), 0.0f, 2.0f);
        s.DenoiseIterations = std::clamp(params.value("denoiseIterations", s.DenoiseIterations), 1u, 5u);
        m_Session->WebGLRenderer().SetPathTracingSettings(s);
        SyncPathTracingSettingsToRootComponent(s);
        m_NeedsPausedRedraw = true;
        outResult = StatusJson(m_Session->GetStatus(), isPaused, m_LastUsedSceneViewCamera);
        return true;
    }

    return false;
}

} // namespace GameEngine::ThreeJsRuntime
