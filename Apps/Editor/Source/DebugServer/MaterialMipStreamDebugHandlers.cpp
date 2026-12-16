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

} // namespace

void RegisterMaterialMipStreamDebugHandlers(EditorDebugServer& server)
{
    // get_material_mip_streams — every material mip stream now, most need first. No parameters.
    server.RegisterHandler("get_material_mip_streams",
                           [](const EditorDebugServer::RequestContext&) -> json { return HandleMaterialMipStreams(); });
    // get_virtual_material_stats — live virtual material pool, residency, and feedback metrics.
    server.RegisterHandler("get_virtual_material_stats",
                           [](const EditorDebugServer::RequestContext&) -> json { return HandleVirtualMaterialStats(); });
}

} // namespace GameEngine
