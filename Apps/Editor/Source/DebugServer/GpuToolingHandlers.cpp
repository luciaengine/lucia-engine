#include "DebugServer/GpuToolingHandlers.h"

#include "DebugServer/DebugServerReply.h"
#include "DebugServer/EditorDebugServer.h"
#include "DebugServer/Capture/NsightGraphicsCapture.h"
#include "EditorApplication/EditorApplication.h"

#include "Core/Engine.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TexturePaintService.h"
#include "Rendering/Core/Device.h"

#include <nlohmann/json.hpp>

#include <memory>

namespace GameEngine
{

using json = nlohmann::json;

namespace
{
// Nsight serializes a capture over many frames -- far longer than a RenderDoc
// .rdc -- and a multi-frame request stretches it further. Budget generously;
// the poll costs one counter read per frame.
constexpr int kNsightCapturePollBudget = 300;
constexpr uint32_t kDefaultNsightCaptureFrames = 1;

Mathematics::Vector3 ParseVec3(const json& obj, const char* key, const Mathematics::Vector3& fallback)
{
    if (!obj.contains(key) || !obj[key].is_array() || obj[key].size() < 3)
        return fallback;
    return Mathematics::Vector3(
        obj[key][0].get<float>(),
        obj[key][1].get<float>(),
        obj[key][2].get<float>());
}

Mathematics::Vector4 ParseVec4(const json& obj, const char* key, const Mathematics::Vector4& fallback)
{
    if (!obj.contains(key) || !obj[key].is_array() || obj[key].size() < 4)
        return fallback;
    return Mathematics::Vector4(
        obj[key][0].get<float>(),
        obj[key][1].get<float>(),
        obj[key][2].get<float>(),
        obj[key][3].get<float>());
}

json TexturePaintStatusJson(const Engine::Renderer::TexturePaintSessionStatus& s)
{
    return json{
        {"active", s.active},
        {"width", s.width},
        {"height", s.height},
        {"tileSize", s.tileSize},
        {"undoCount", s.undoCount},
        {"redoCount", s.redoCount},
        {"strokesApplied", s.strokesApplied},
        {"seamDilationPasses", s.seamDilationPasses},
    };
}
} // namespace

void RegisterGpuToolingHandlers(EditorDebugServer& server, EditorApplication& app)
{
    // get_gpu_tooling — one answer to "what sits between this engine and the GPU
    // right now": whose hardware, whether GPU debug labels actually resolved on
    // this device, whether the validation layer is active, and which capture or
    // profiling tools have attached themselves.
    //
    // Every field is observed at runtime. debugUtilsEnabled reports that the
    // label entry points resolved on THIS device — an engine built with label
    // calls compiled into it reports false whenever they did not, which is the
    // fact a capture preflight needs and the one no compile-time constant can
    // give.
    //
    // toolingInfoAvailable false means the runtime could not be asked at all,
    // which is distinct from an empty attachedTools — that means it was asked
    // and reports nothing attached.
    server.RegisterHandler("get_gpu_tooling", [](const EditorDebugServer::RequestContext&) -> json
    {
        auto* renderServices = EngineCore::GetInstance().GetRenderServices();
        auto* device = renderServices ? renderServices->GetDevice() : nullptr;
        if (!device)
            return Editor::RefuseRequest("No rendering device");

        const Rendering::RenderingDeviceCapabilities& caps = device->GetCapabilities();
        const Rendering::GpuToolingReport report = device->GetGpuToolingReport();

        json attachedTools = json::array();
        for (const Rendering::AttachedGraphicsTool& tool : report.AttachedTools)
        {
            json entry{{"name", tool.Name},
                       {"version", tool.Version},
                       {"purposes", tool.Purposes},
                       {"purposeBits", tool.PurposeBits},
                       {"description", tool.Description}};
            if (!tool.Layer.empty())
                entry["layer"] = tool.Layer;
            attachedTools.push_back(std::move(entry));
        }

        return json{{"vendor", Rendering::GpuVendorName(caps.vendor)},
                    {"vendorId", caps.vendorId},
                    {"hardware", device->GetHardwareDescription()},
                    {"debugUtilsEnabled", report.DebugLabelsAvailable},
                    {"validationLayerEnabled", report.ValidationLayerEnabled},
                    {"toolingInfoAvailable", report.ToolingQueryAvailable},
                    {"attachedTools", attachedTools}};
    });

    // nsight_capture — NVIDIA Nsight Graphics frame capture through the in-app
    // SDK. Only works when the editor was launched by ngfx-capture.exe: the
    // capture libraries arrive by injection, and this process never loads them
    // itself.
    //
    // get_gpu_tooling's attachedTools does NOT report Nsight: it hooks the
    // loader through ngfx-capture-interception.dll rather than registering a
    // Vulkan layer, so VK_EXT_tooling_info never sees it. This handler's own
    // availability answer is the check; to confirm injection out-of-band, look
    // for that DLL in the process module list.
    server.RegisterHandler("nsight_capture", [&app, &server](const EditorDebugServer::RequestContext& ctx) -> json
                           {
        auto* nsight = app.m_NsightCapture.get();
        if (!nsight || !nsight->IsAvailable())
            return Editor::RefuseRequest("Nsight Graphics not available (editor not launched under ngfx-capture). "
                                         "Relaunch it with: node mcp/scripts/ngfx-capture-editor.mjs");

        const uint32_t countBefore = nsight->GetCaptureCount();

        // Answer a rejected request now. Deferring one would poll for a file
        // that is never coming and time the caller out with a generic message.
        if (auto rejection = nsight->TriggerCapture(ctx.params.value("frames", kDefaultNsightCaptureFrames)))
            return Editor::RefuseRequest(*rejection);

        // The capture file only exists once Nsight has finished serializing it,
        // several frames after the request. Poll the completed-file count
        // instead of calling the SDK's blocking wait, which would stall the
        // main thread for the whole serialization.
        //
        // The count is process-wide, so two captures in flight at once can each
        // resolve to the other's file. Same tradeoff as trigger_capture; capture
        // is a one-at-a-time debugging action in practice.
        auto state = std::make_shared<uint32_t>(countBefore);
        server.EnqueueDeferredResponse(ctx.id,
            [&app, state](json& outResult) -> bool
            {
                auto* nsight = app.m_NsightCapture.get();
                if (!nsight)
                    return false;
                const uint32_t current = nsight->GetCaptureCount();
                if (current <= *state)
                    return false; // not ready yet

                outResult = {
                    {"captured", true},
                    {"captureIndex", current - 1},
                    {"filePath", nsight->GetLastCapturePath()}
                };
                return true;
            },
            kNsightCapturePollBudget);

        return EditorDebugServer::DeferredMarker(); });

    server.RegisterHandler("texture_paint_begin", [](const EditorDebugServer::RequestContext& ctx) -> json
    {
        auto* renderServices = EngineCore::GetInstance().GetRenderServices();
        auto* device = renderServices ? renderServices->GetDevice() : nullptr;
        if (!device)
            return Editor::RefuseRequest("No rendering device");

        const uint32 width = ctx.params.value("width", 256u);
        const uint32 height = ctx.params.value("height", 256u);
        const uint32 tileSize = ctx.params.value("tileSize", 64u);
        const uint32 maxHistory = ctx.params.value("maxHistory", 32u);
        const Mathematics::Vector4 clearColor =
            ParseVec4(ctx.params, "clearColor", Mathematics::Vector4(0.0f, 0.0f, 0.0f, 1.0f));

        auto& feature = renderServices->EnsureFeature<Engine::Renderer::TexturePaintFeature>();
        if (!feature.BeginSession(*device, width, height, tileSize, maxHistory, clearColor))
            return Editor::RefuseRequest("Failed to begin texture paint session (valid dimensions 1..2048)");

        return TexturePaintStatusJson(feature.GetStatus());
    });

    server.RegisterHandler("texture_paint_stroke", [](const EditorDebugServer::RequestContext& ctx) -> json
    {
        auto* renderServices = EngineCore::GetInstance().GetRenderServices();
        auto* device = renderServices ? renderServices->GetDevice() : nullptr;
        auto* feature = renderServices ? renderServices->GetFeature<Engine::Renderer::TexturePaintFeature>() : nullptr;
        if (!device || !feature || !feature->GetStatus().active)
            return Editor::RefuseRequest("No active texture paint session");

        Engine::Renderer::TexturePaintBrushStroke stroke{};
        const std::string projStr = ctx.params.value("projection", std::string("uv"));
        if (projStr == "world")
            stroke.projection = Engine::Renderer::TexturePaintProjectionMode::WorldSpace3D;
        else if (projStr == "uv")
            stroke.projection = Engine::Renderer::TexturePaintProjectionMode::UVSpace2D;
        else
            return Editor::RefuseRequest("Unsupported projection mode (use 'world' or 'uv')");

        const std::string blendStr = ctx.params.value("blend", std::string("alpha"));
        if (blendStr == "alpha")
            stroke.blend = Engine::Renderer::TexturePaintBlendMode::AlphaOver;
        else if (blendStr == "additive")
            stroke.blend = Engine::Renderer::TexturePaintBlendMode::Additive;
        else if (blendStr == "multiply")
            stroke.blend = Engine::Renderer::TexturePaintBlendMode::Multiply;
        else if (blendStr == "erase")
            stroke.blend = Engine::Renderer::TexturePaintBlendMode::Erase;
        else
            return Editor::RefuseRequest("Unsupported blend mode (use 'alpha', 'additive', 'multiply', or 'erase')");

        stroke.strokeStart = ParseVec3(ctx.params, "start", Mathematics::Vector3(0.5f, 0.5f, 0.0f));
        stroke.strokeEnd = ParseVec3(ctx.params, "end", stroke.strokeStart);
        stroke.strokeNormal = ParseVec3(ctx.params, "normal", Mathematics::Vector3(0.0f, 1.0f, 0.0f));
        stroke.radius = ctx.params.value("radius", 0.25f);
        stroke.hardness = ctx.params.value("hardness", 0.5f);
        stroke.normalFalloffExponent = ctx.params.value("normalFalloff", 1.0f);
        stroke.color = ParseVec4(ctx.params, "color", Mathematics::Vector4(1.0f, 1.0f, 1.0f, 1.0f));
        stroke.channelMask = ParseVec4(ctx.params, "channelMask", Mathematics::Vector4(1.0f, 1.0f, 1.0f, 1.0f));

        Engine::Renderer::TexturePaintTileRect tile{};
        if (ctx.params.contains("tile") && ctx.params["tile"].is_object())
        {
            const json& t = ctx.params["tile"];
            tile.minX = t.value("minX", 0u);
            tile.minY = t.value("minY", 0u);
            tile.width = t.value("width", 0u);
            tile.height = t.value("height", 0u);
        }

        const uint32 seamDilation = ctx.params.value("seamDilation", 0u);
        if (!feature->ApplyStroke(*device, stroke, tile, seamDilation))
            return Editor::RefuseRequest("Texture paint stroke failed");

        return TexturePaintStatusJson(feature->GetStatus());
    });

    server.RegisterHandler("texture_paint_undo", [](const EditorDebugServer::RequestContext&) -> json
    {
        auto* renderServices = EngineCore::GetInstance().GetRenderServices();
        auto* feature = renderServices ? renderServices->GetFeature<Engine::Renderer::TexturePaintFeature>() : nullptr;
        if (!feature || !feature->GetStatus().active)
            return Editor::RefuseRequest("No active texture paint session");

        const bool undone = feature->Undo();
        json out = TexturePaintStatusJson(feature->GetStatus());
        out["undone"] = undone;
        return out;
    });

    server.RegisterHandler("texture_paint_redo", [](const EditorDebugServer::RequestContext&) -> json
    {
        auto* renderServices = EngineCore::GetInstance().GetRenderServices();
        auto* feature = renderServices ? renderServices->GetFeature<Engine::Renderer::TexturePaintFeature>() : nullptr;
        if (!feature || !feature->GetStatus().active)
            return Editor::RefuseRequest("No active texture paint session");

        const bool redone = feature->Redo();
        json out = TexturePaintStatusJson(feature->GetStatus());
        out["redone"] = redone;
        return out;
    });

    server.RegisterHandler("texture_paint_status", [](const EditorDebugServer::RequestContext& ctx) -> json
    {
        auto* renderServices = EngineCore::GetInstance().GetRenderServices();
        auto* feature = renderServices ? renderServices->GetFeature<Engine::Renderer::TexturePaintFeature>() : nullptr;
        if (!feature)
            return TexturePaintStatusJson(Engine::Renderer::TexturePaintSessionStatus{});

        json out = TexturePaintStatusJson(feature->GetStatus());
        if (ctx.params.contains("sampleX") && ctx.params.contains("sampleY"))
        {
            const uint32 sx = ctx.params.value("sampleX", 0u);
            const uint32 sy = ctx.params.value("sampleY", 0u);
            const Mathematics::Vector4 texel = feature->SampleTexel(sx, sy);
            out["sample"] = {texel.x, texel.y, texel.z, texel.w};
        }
        return out;
    });

    server.RegisterHandler("texture_paint_end", [](const EditorDebugServer::RequestContext&) -> json
    {
        auto* renderServices = EngineCore::GetInstance().GetRenderServices();
        if (auto* feature = renderServices ? renderServices->GetFeature<Engine::Renderer::TexturePaintFeature>() : nullptr)
            feature->EndSession();
        return json{{"active", false}};
    });
}

} // namespace GameEngine
