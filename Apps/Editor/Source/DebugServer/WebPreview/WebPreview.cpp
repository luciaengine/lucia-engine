#include "DebugServer/WebPreview/WebPreview.h"

#include "AssetCore/GUID.h"
#include "Core/Engine.h"
#include "DebugServer/Preview/PreviewScriptDrafts.h"
#include "DebugServer/WebPreview/WebPreviewRecord.h"
#include "ECS/World.h"
#include "Logger/Logger.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "PlayMode/PlayModeManager.h"
#include "Scene/AssetManagerSceneResolver.h"
#include "Scene/SceneEditorController.h"
#include "TerrainECS/TerrainService.h"

#include <emscripten/emscripten.h>

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <utility>

// A JSON argument to ccall would land on the small WASM stack. Copy the complete
// bounded UTF-8 record straight into a native heap allocation instead.
EM_JS_DEPS(WebPreviewRecord, "$lengthBytesUTF8,$stringToUTF8");
EM_JS(int, WebPreviewRecordSize, (), {
    const record = Module.gePreviewRecord;
    return typeof record === "string" && record.length <= 16777216 ? lengthBytesUTF8(record) : 0;
});
EM_JS(int, ReadWebPreviewRecord, (char* bytes, int capacity), {
    return stringToUTF8(Module.gePreviewRecord, bytes, capacity);
});
EM_JS(bool, IsOriginalFrame, (), {
    return window !== window.parent && document.querySelector('meta[name="lucia-versions"]')?.dataset.role === 'original';
});
EM_JS(bool, IsPreviewFrame, (), {
    return window !== window.parent && document.querySelector('meta[name="lucia-versions"]')?.dataset.role === 'preview';
});

namespace GameEngine::Editor
{
namespace
{
struct Recipient
{
    uint64 World;
    uint64 Generation;
    uint64 EntryTick;
    std::filesystem::path Scene;
};

PlayModeManager* s_Play = nullptr;
SceneEditorController* s_Scene = nullptr;
std::optional<Recipient> s_Recipient;
std::string s_Captured;
std::string s_Draft;
std::string s_DraftDigest;
WebPreview::ScriptDrafts s_Buffers;

bool Refuse(const std::string& reason)
{
    Logger::Log::Warning("WebEditor preview: {}", reason);
    return false;
}

// The play snapshot uses process-local component and asset handles. Exchange an
// authored scene instead, before scripts and physics can change the world.
struct DraftFile
{
    std::filesystem::path Path;

    // SceneIO derives the scene name from the destination stem. Make only
    // the directory unique, so re-capturing the same edit is byte-stable.
    explicit DraftFile(const std::filesystem::path& scene)
    {
        const auto directory = std::filesystem::path("/tmp") / GUID::Generate().ToString();
        std::error_code error;
        if (std::filesystem::create_directory(directory, error))
            Path = directory / scene.filename();
    }

    ~DraftFile()
    {
        if (Path.empty())
            return;
        std::error_code ignored;
        std::filesystem::remove(Path, ignored);
        std::filesystem::remove(Path.parent_path(), ignored);
    }
};

std::string RecordBytes()
{
    const int size = WebPreviewRecordSize();
    if (size <= 0 || size > WebPreview::kMaxRecordBytes)
        return {};
    std::string bytes(size + 1, '\0');
    if (ReadWebPreviewRecord(bytes.data(), size + 1) != size)
        return {};
    bytes.resize(size);
    return bytes;
}

std::string DraftDigest(std::string_view bytes)
{
    std::string digest;
    AppendHexBytes(digest, Hashing::Sha256(bytes));
    return digest;
}

bool CaptureDraft()
{
    s_Draft.clear();
    s_DraftDigest.clear();
    if (!s_Scene->IsSceneDirty())
    {
        s_Draft = "{}";
        return true;
    }
    const auto scene = s_Scene->GetActiveScenePath();
    auto& engine = EngineCore::GetInstance();
    auto* world = engine.GetPrimaryWorld();
    if (!scene || !world || !s_Scene->GetDocument() || s_Scene->GetOutstandingSceneLoadDegraded())
        return false;
    // The scene writer does not include unsaved terrain sidecars.
    if (auto* terrain = TerrainECS::TerrainService::TryGet();
        terrain && (terrain->AnyZonePayloadNeedsSave() || terrain->AnyPlanetHeightLayerNeedsSave()))
        return false;
    auto digest = WebPreview::SceneDigest(*scene);
    if (digest.empty())
        return false;
    DraftFile temporary(*scene);
    if (temporary.Path.empty())
        return false;
    Scene::AssetManagerSceneResolver resolver(engine.GetAssetManager(), engine.GetResolvedAssetRoot(),
                                              Scene::AssetManagerSceneResolver::UnknownFile::AssignGuid);
    Scene::SceneWriteOptions options;
    options.assetResolver = &resolver;
    options.assetRootOverride = resolver.GetAssetRoot();
    options.preserveFrom = *scene;
    if (!Scene::WriteSceneFile(*world, temporary.Path, options))
        return false;
    ByteBuffer contents;
    if (!ReadFileBytesShared(temporary.Path, contents, WebPreview::kMaxRecordBytes) || contents.Size() == 0)
        return false;
    const std::string text(reinterpret_cast<const char*>(contents.Data()), contents.Size());
    nlohmann::json packet = {{"scene", scene->generic_string()}, {"digest", digest}, {"source", text}};
    auto encoded = packet.dump(-1, ' ', true);
    if (encoded.size() > WebPreview::kMaxRecordBytes)
        return false;
    s_DraftDigest = DraftDigest(encoded);
    s_Draft = std::move(encoded);
    return true;
}

} // namespace

void AttachWebPreview(PlayModeManager& play, SceneEditorController* scene)
{
    if (!scene && s_Play != &play)
        return;
    s_Buffers = {};
    s_Play = scene ? &play : nullptr;
    s_Scene = scene;
    std::string().swap(s_Draft);
    s_DraftDigest.clear();
    s_Recipient.reset();
    std::string().swap(s_Captured);
}

// 0 ready for Play, 1 warming, 2 playing, 3 paused, -1 unavailable.
// Only the receiver needs to wait for the first physics step.
extern "C" EMSCRIPTEN_KEEPALIVE int GePreviewStatus()
{
    if (!s_Captured.empty())
        std::string().swap(s_Captured);
    if (!s_Play || !s_Scene)
        return -1;
    auto* world = EngineCore::GetInstance().GetPrimaryWorld();
    if (!world || s_Scene->IsSceneBuildInProgress())
        return 1;
    switch (s_Play->GetState())
    {
    case PlayModeState::Edit:
        s_Recipient.reset();
        if (!s_Draft.empty())
        {
            std::string().swap(s_Draft);
            s_DraftDigest.clear();
        }
        return s_Scene->GetActiveScenePath() ? 0 : -1;
    case PlayModeState::EnteringPlay:
        return 1;
    case PlayModeState::Play:
    {
        const auto& clock = world->GetSimulationClock();
        return s_Recipient && (clock.GetTick() == 0 || clock.GetTick() == s_Recipient->EntryTick) &&
                       clock.GetTimeScale() > 0 && !clock.IsPaused()
                   ? 1
                   : 2;
    }
    case PlayModeState::Paused:
        return 3;
    default:
        return -1;
    }
}

void RememberWebPreviewDraft(PlayModeManager& play)
{
    if (&play == s_Play && s_Scene && IsOriginalFrame() && !CaptureDraft())
        Refuse("The current scene edits could not be staged. Play can continue in the original.");
}

// "{}" means the saved file is current. An empty string refuses the transfer.
extern "C" EMSCRIPTEN_KEEPALIVE const char* GePreviewDraft()
{
    if (!IsOriginalFrame())
        return "";
    const int status = GePreviewStatus();
    if (status == 0 && !CaptureDraft())
        return "";
    return status == 0 || status == 2 || status == 3 ? s_Draft.c_str() : "";
}

static bool ApplySceneDraft()
{
    if (GePreviewStatus() != 0 || s_Scene->IsSceneDirty() || !s_DraftDigest.empty())
        return false;
    auto* document = s_Scene->GetDocument();
    const auto path = s_Scene->GetActiveScenePath();
    const auto bytes = RecordBytes();
    const auto packet = nlohmann::json::parse(bytes, nullptr, false);
    if (!path || !document || !packet.is_object() || !packet.contains("scene") ||
        packet["scene"] != path->generic_string() || !packet.contains("digest") ||
        !packet["digest"].is_string() || packet["digest"].get_ref<const std::string&>().size() != 64 ||
        packet["digest"] != WebPreview::SceneDigest(*path) || !packet.contains("source") ||
        !packet["source"].is_string())
        return Refuse("The unsaved scene does not match the receiving project.");

    const auto& text = packet["source"].get_ref<const std::string&>();
    if (text.empty() || text.find('\0') != std::string::npos)
        return false;
    DraftFile temporary(*path);
    if (temporary.Path.empty())
        return false;
    std::ofstream file(temporary.Path, std::ios::binary);
    file.write(text.data(), text.size());
    file.close();
    if (!file || !document->OpenSceneRecovered(temporary.Path, *path))
        return Refuse("The receiving editor could not open the unsaved scene.");
    s_Scene->DrainSceneBuild();
    if (!document->IsDirty() || document->GetLastLoadFailure() || document->GetOutstandingLoadDegraded() ||
        s_Scene->GetActiveScenePath() != path)
        return Refuse("The receiving editor could not resolve the entire unsaved scene.");
    s_DraftDigest = DraftDigest(bytes);
    return true;
}

extern "C" EMSCRIPTEN_KEEPALIVE bool GePreviewApplyDraft()
{
    return IsPreviewFrame() && ApplySceneDraft();
}

// Recovery never applies the runtime world or a remote preview. The JS host
// runs these calls at an edit-mode boundary, outside any pending handoff.
uint64_t WebSceneRecoveryRevision();

extern "C" EMSCRIPTEN_KEEPALIVE const char* GeLocalDocument()
{
    if (IsPreviewFrame() || GePreviewStatus() != 0)
        return "";
    const auto scene = s_Scene->GetActiveScenePath();
    if (!scene || !s_Scene->GetDocument())
        return "";
    static std::string context;
    context = nlohmann::json{{"scene", scene->generic_string()},
                             {"root", EngineCore::GetInstance().GetResolvedAssetRoot().generic_string()},
                             {"revision", WebSceneRecoveryRevision()},
                             {"dirty", s_Scene->IsSceneDirty()}}.dump();
    return context.c_str();
}

extern "C" EMSCRIPTEN_KEEPALIVE const char* GeLocalDraft()
{
    if (IsPreviewFrame() || GePreviewStatus() != 0 || !CaptureDraft())
        return "";
    return s_Draft.c_str();
}

extern "C" EMSCRIPTEN_KEEPALIVE const char* GeLocalBuffers()
{
    if (IsPreviewFrame() || GePreviewStatus() != 0)
        return "";
    s_Captured = WebPreview::ScriptDrafts::Capture(EngineCore::GetInstance().GetResolvedAssetRoot());
    return s_Captured.c_str();
}

extern "C" EMSCRIPTEN_KEEPALIVE bool GeLocalApplyDraft()
{
    return !IsPreviewFrame() && ApplySceneDraft();
}

extern "C" EMSCRIPTEN_KEEPALIVE bool GeLocalApplyBuffers()
{
    return !IsPreviewFrame() && GePreviewStatus() == 0 &&
           s_Buffers.Restore(EngineCore::GetInstance().GetResolvedAssetRoot(), RecordBytes());
}

extern "C" EMSCRIPTEN_KEEPALIVE const char* GePreviewBuffers()
{
    if (!IsOriginalFrame() || !s_Scene)
        return "";
    s_Captured = WebPreview::ScriptDrafts::Capture(EngineCore::GetInstance().GetResolvedAssetRoot());
    return s_Captured.c_str();
}

extern "C" EMSCRIPTEN_KEEPALIVE bool GePreviewApplyBuffers()
{
    return IsPreviewFrame() && s_Scene &&
           s_Buffers.Restore(EngineCore::GetInstance().GetResolvedAssetRoot(), RecordBytes());
}

extern "C" EMSCRIPTEN_KEEPALIVE bool GePreviewStart()
{
    if (!IsPreviewFrame() || GePreviewStatus() != 0)
        return false;
    auto* world = EngineCore::GetInstance().GetPrimaryWorld();
    const auto scene = *s_Scene->GetActiveScenePath();
    const auto tick = world->GetSimulationClock().GetTick();
    s_Play->EnterPlayMode();
    if (!s_Play->IsPlaying() || world != EngineCore::GetInstance().GetPrimaryWorld())
        return false;
    s_Recipient = Recipient{world->GetWorldId(), world->GetLifecycleResetGeneration(), tick, scene};
    return true;
}

extern "C" EMSCRIPTEN_KEEPALIVE const char* GePreviewCapture()
{
    const int status = GePreviewStatus();
    if (status != 2 && status != 3)
        return "";
    const auto scene = s_Scene->GetActiveScenePath();
    if (!scene)
        return "";
    auto* world = EngineCore::GetInstance().GetPrimaryWorld();
    std::string error;
    if (!WebPreview::Capture(*world, PhysicsECS::PhysicsWorldService::TryGet(), *scene, s_Captured, error, s_DraftDigest))
    {
        Refuse(error);
        return "";
    }
    return s_Captured.c_str();
}

extern "C" EMSCRIPTEN_KEEPALIVE bool GePreviewRestore()
{
    if (!s_Recipient || !IsPreviewFrame() || GePreviewStatus() != 2)
        return false;
    const auto recipient = std::exchange(s_Recipient, std::nullopt);
    auto* world = EngineCore::GetInstance().GetPrimaryWorld();
    if (recipient->World != world->GetWorldId() || recipient->Generation != world->GetLifecycleResetGeneration() ||
        recipient->Scene != s_Scene->GetActiveScenePath())
        return Refuse("The receiving world changed.");
    const auto bytes = RecordBytes();
    bool paused = false;
    std::string error;
    if (!WebPreview::Restore(*world, PhysicsECS::PhysicsWorldService::TryGet(), recipient->Scene, bytes, paused, error, s_DraftDigest))
        return Refuse(error);
    if (paused)
        s_Play->TogglePause();
    return true;
}
} // namespace GameEngine::Editor
