#include "DebugServer/MaterialMipStreamDebugHandlers.h"

#include "Assets/AssetManager.h"
#include "Core/Engine.h"
#include "DebugServer/DebugServerReply.h"
#include "DebugServer/EditorDebugServer.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialRenderFeature.h"

#include <nlohmann/json.hpp>

#include <algorithm>

namespace GameEngine
{

using json = nlohmann::json;
using StreamState = Engine::Renderer::TextureService::MaterialMipStreamState;

namespace
{

// The longest edge of the first resident level, in texels.
uint32_t ResidentExtent(const StreamState& stream)
{
    return std::max(stream.TopExtent >> stream.FirstMip, 1u);
}

// The value that MaterialMipStepPlanner orders by: screen coverage per resident texel.
double Need(const StreamState& stream)
{
    return static_cast<double>(stream.ScreenCoverage) / static_cast<double>(ResidentExtent(stream));
}

bool NeedsMore(const StreamState& left, const StreamState& right)
{
    return Need(left) > Need(right);
}

json DescribeStream(const StreamState& stream, AssetManager* assets)
{
    json item = {
        {"texture", stream.Texture.ToString()},
        {"firstMip", stream.FirstMip},
        {"tail", stream.Tail},
        {"topExtent", stream.TopExtent},
        {"residentExtent", ResidentExtent(stream)},
        {"residentBytes", stream.ResidentBytes},
        {"screenCoverage", stream.ScreenCoverage},
        {"need", Need(stream)},
        {"keepsLevel", stream.KeepsLevel},
    };
    if (stream.StepTargetMip)
        item["stepTargetMip"] = *stream.StepTargetMip;
    if (AssetMetadata meta; assets && assets->GetRegistry().TryGetAssetMetadata(stream.Texture, meta))
        item["path"] = meta.Path.generic_string();
    return item;
}

json HandleMaterialMipStreams()
{
    auto* renderServices = EngineCore::GetInstance().GetRenderServices();
    if (!renderServices)
        return Editor::RefuseRequest("No render services: the renderer has not started");
    Engine::Renderer::TextureService::MaterialMipStreamReport report =
        renderServices->Textures().ReportMaterialMipStreams();
    std::ranges::stable_sort(report.Streams, NeedsMore);

    AssetManager* assets = EngineCore::GetInstance().TryGetAssetManager();
    uint64_t residentBytes = 0;
    json streams = json::array();
    for (const StreamState& stream : report.Streams)
    {
        residentBytes += stream.ResidentBytes;
        streams.push_back(DescribeStream(stream, assets));
    }
    return json{{"enabled", report.BudgetBytes != 0},
                {"budgetBytes", report.BudgetBytes},
                {"residentBytes", residentBytes},
                {"streams", std::move(streams)}};
}

const char* DebugModeToString(Engine::Renderer::VirtualMaterialDebugMode mode)
{
    switch (mode)
    {
    case Engine::Renderer::VirtualMaterialDebugMode::None: return "none";
    case Engine::Renderer::VirtualMaterialDebugMode::MipHeatmap: return "mip_heatmap";
    case Engine::Renderer::VirtualMaterialDebugMode::PageBorders: return "page_borders";
    case Engine::Renderer::VirtualMaterialDebugMode::FallbackTint: return "fallback_tint";
    case Engine::Renderer::VirtualMaterialDebugMode::PhysicalLayerHash: return "physical_layer";
    }
    return "none";
}

bool TryParseDebugMode(const std::string& name,
                       Engine::Renderer::VirtualMaterialDebugMode& outMode)
{
    if (name == "none")
        outMode = Engine::Renderer::VirtualMaterialDebugMode::None;
    else if (name == "mip_heatmap")
        outMode = Engine::Renderer::VirtualMaterialDebugMode::MipHeatmap;
    else if (name == "page_borders")
        outMode = Engine::Renderer::VirtualMaterialDebugMode::PageBorders;
    else if (name == "fallback_tint")
        outMode = Engine::Renderer::VirtualMaterialDebugMode::FallbackTint;
    else if (name == "physical_layer")
        outMode = Engine::Renderer::VirtualMaterialDebugMode::PhysicalLayerHash;
    else
        return false;
    return true;
}

json HandleVirtualMaterialStats()
{
    auto* renderServices = EngineCore::GetInstance().GetRenderServices();
    if (!renderServices)
        return Editor::RefuseRequest("No render services: the renderer has not started");

    const auto* feature =
        renderServices->GetFeature<Engine::Renderer::VirtualMaterialRenderFeature>();
    if (!feature)
    {
        return json{{"available", false},
                    {"activeViewCount", 0u},
                    {"retiredViewCount", 0u},
                    {"destroyedBufferCount", 0u},
                    {"totalPoolVramBytes", 0u},
                    {"views", json::array()}};
    }

    const Engine::Renderer::VirtualMaterialDiagnosticsReport report = feature->ReportDiagnostics();
    json viewsJson = json::array();
    for (const auto& view : report.Views)
    {
        viewsJson.push_back(json{
            {"viewId", static_cast<uint32_t>(view.ViewId)},
            {"worldId", view.WorldId},
            {"sharedPool", view.SharedPool},
            {"poolInitialized", view.PoolInitialized},
            {"useConventionalFallback", view.UseConventionalFallback},
            {"debugMode", DebugModeToString(view.DebugMode)},
            {"mipBias", view.MipBias},
            {"physicalLayers", view.PhysicalLayers},
            {"fineLayers", view.FineLayers},
            {"tailLayers", view.TailLayers},
            {"bundleCount", view.BundleCount},
            {"residentFinePages", view.ResidentFinePages},
            {"quarantinedSlots", view.QuarantinedSlots},
            {"pendingLoadCount", view.PendingLoadCount},
            {"pendingPageUploads", view.PendingPageUploads},
            {"pendingStagingBuffers", view.PendingStagingBuffers},
            {"pendingRetiredTableBuffers", view.PendingRetiredTableBuffers},
            {"totalPagesUploaded", view.TotalPagesUploaded},
            {"totalFeedbackRequestsProcessed", view.TotalFeedbackRequestsProcessed},
            {"activeUploadRingBytes", view.ActiveUploadRingBytes},
            {"estimatedPoolVramBytes", view.EstimatedPoolVramBytes},
            {"residentBundleIds", view.ResidentBundleIds},
        });
    }

    return json{
        {"available", true},
        {"activeViewCount", report.ActiveViewCount},
        {"retiredViewCount", report.RetiredViewCount},
        {"destroyedBufferCount", report.DestroyedBufferCount},
        {"totalPoolVramBytes", report.TotalPoolVramBytes},
        {"views", std::move(viewsJson)},
    };
}

json HandleSetVirtualMaterialConfig(const json& params)
{
    auto* renderServices = EngineCore::GetInstance().GetRenderServices();
    if (!renderServices)
        return Editor::RefuseRequest("No render services: the renderer has not started");

    auto& feature =
        renderServices->EnsureFeature<Engine::Renderer::VirtualMaterialRenderFeature>();

    std::optional<Rendering::ViewId> targetView;
    if (params.contains("viewId") && params["viewId"].is_number_unsigned())
        targetView = static_cast<Rendering::ViewId>(params["viewId"].get<uint32_t>());

    if (params.contains("debugMode"))
    {
        if (!params["debugMode"].is_string())
            return Editor::RefuseRequest("debugMode must be a string");
        Engine::Renderer::VirtualMaterialDebugMode mode{};
        if (!TryParseDebugMode(params["debugMode"].get<std::string>(), mode))
        {
            return Editor::RefuseRequest(
                "Invalid debugMode (expected none, mip_heatmap, page_borders, fallback_tint, "
                "physical_layer)");
        }
        if (targetView)
        {
            feature.SetDebugMode(*targetView, mode);
        }
        else
        {
            feature.SetDefaultDebugMode(mode);
            for (const auto& view : feature.ReportDiagnostics().Views)
                feature.SetDebugMode(view.ViewId, mode);
        }
    }

    if (params.contains("mipBias"))
    {
        if (!params["mipBias"].is_number())
            return Editor::RefuseRequest("mipBias must be a number");
        const float mipBias = params["mipBias"].get<float>();
        if (targetView)
        {
            feature.SetMipBias(*targetView, mipBias);
        }
        else
        {
            feature.SetDefaultMipBias(mipBias);
            for (const auto& view : feature.ReportDiagnostics().Views)
                feature.SetMipBias(view.ViewId, mipBias);
        }
    }

    if (params.contains("sharedWorldPool"))
    {
        if (!params["sharedWorldPool"].is_boolean())
            return Editor::RefuseRequest("sharedWorldPool must be a boolean");
        const uint64_t worldId = params.value("worldId", 1ull);
        feature.SetWorldPoolSharing(worldId, params["sharedWorldPool"].get<bool>());
    }

    if (params.contains("maxMemoryBytes") || params.contains("encoding"))
    {
        PageStreaming::VirtualMaterialPoolBudget budget{};
        budget.MaterialTextureBudgetBytes =
            params.value("maxMemoryBytes", 64ull * 1024ull * 1024ull);
        budget.ProfileLayerCap = 64u;
        budget.MinUsableLayers = 2u;
        budget.FramesInFlight = 3u;
        budget.MaxReadsPerFrame = 8u;
        budget.MaxUploadsPerFrame = 8u;
        budget.MaxTableUpdatesPerFrame = 16u;
        const std::string enc = params.value("encoding", std::string("rgba8"));
        if (enc == "bc7bc5")
            budget.Encoding = PageStreaming::VirtualMaterialEncoding::Bc7Bc5;
        else
            budget.Encoding = PageStreaming::VirtualMaterialEncoding::Rgba8;

        if (targetView)
        {
            feature.ConfigureView(*targetView, budget);
        }
        else
        {
            for (const auto& view : feature.ReportDiagnostics().Views)
                feature.ConfigureView(view.ViewId, budget);
        }
    }

    return HandleVirtualMaterialStats();
}

} // namespace

void RegisterMaterialMipStreamDebugHandlers(EditorDebugServer& server)
{
    // get_material_mip_streams — every material mip stream now, most need first. No parameters.
    server.RegisterHandler("get_material_mip_streams",
                           [](const EditorDebugServer::RequestContext&) -> json { return HandleMaterialMipStreams(); });
    // get_virtual_material_stats — live virtual material pool, residency, and feedback metrics.
    server.RegisterHandler("get_virtual_material_stats",
                           [](const EditorDebugServer::RequestContext&) -> json { return HandleVirtualMaterialStats(); });
    // set_virtual_material_config — update runtime debug overlay, mip bias, or pool budget/sharing.
    server.RegisterHandler("set_virtual_material_config",
                           [](const EditorDebugServer::RequestContext& ctx) -> json
                           { return HandleSetVirtualMaterialConfig(ctx.params); });
}

} // namespace GameEngine
