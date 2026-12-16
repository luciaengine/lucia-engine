#include "DebugServer/MaterialMipStreamDebugHandlers.h"

#include "Assets/AssetManager.h"
#include "Core/Engine.h"
#include "DebugServer/DebugServerReply.h"
#include "DebugServer/EditorDebugServer.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialAssetCook.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialBatchCook.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialRenderFeature.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialCooker.h"
#include "ProceduralMaterial/MaterialGraphPresets.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>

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
            {"skippedUnchangedTableUploads", view.SkippedUnchangedTableUploads},
            {"poolMigrationCount", view.PoolMigrationCount},
            {"asyncFetchesInFlight", view.AsyncFetchesInFlight},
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

json HandleBakeProceduralVirtualMaterial(const json& params)
{
    if (!params.contains("outputPath") || !params["outputPath"].is_string())
        return Editor::RefuseRequest("outputPath (string) is required");

    const std::filesystem::path outputPath(params["outputPath"].get<std::string>());
    const uint32_t bundleId = params.value("bundleId", 1u);
    const uint32_t seed = params.value("seed", 1u);
    const uint32_t size = params.value("size", 256u);

    const std::string encStr = params.value("encoding", std::string("bc7bc5"));
    const PageStreaming::VirtualMaterialEncoding encoding =
        (encStr == "rgba8") ? PageStreaming::VirtualMaterialEncoding::Rgba8
                            : PageStreaming::VirtualMaterialEncoding::Bc7Bc5;

    const std::string wrapStr = params.value("wrapMode", std::string("repeat"));
    const PageStreaming::VirtualMaterialWrapMode wrapMode =
        (wrapStr == "clamp") ? PageStreaming::VirtualMaterialWrapMode::Clamp
                             : PageStreaming::VirtualMaterialWrapMode::Repeat;

    Engine::Renderer::VirtualMaterialProceduralCookRequest req{};
    req.BundleId = bundleId != 0u ? bundleId : 1u;
    req.OutputVmatPath = outputPath;
    req.Encoding = encoding;
    req.WrapMode = wrapMode;
    req.FallbackToRgba8 = true;
    req.JobPool = EngineCore::GetInstance().FindJobSystem();
    req.Parallel = true;

    if (params.contains("graphPath") && params["graphPath"].is_string() &&
        !params["graphPath"].get<std::string>().empty())
    {
        req.GraphJsonPath = std::filesystem::path(params["graphPath"].get<std::string>());
        req.SizeOverride = params.value("size", 0u);
    }
    else
    {
        ProceduralMaterial::ProceduralMaterialPreset preset =
            ProceduralMaterial::ProceduralMaterialPreset::BrickWall;
        const std::string presetName = params.value("preset", std::string("brick_wall"));
        if (!ProceduralMaterial::TryParseProceduralMaterialPreset(presetName, preset))
            return Editor::RefuseRequest("Unknown procedural material preset: " + presetName);

        const ProceduralMaterial::MaterialGraphDocument doc =
            ProceduralMaterial::BuildProceduralMaterialPreset(preset, size, seed);
        req.GraphJsonText = ProceduralMaterial::SerializeMaterialGraphJson(doc);

        if (params.contains("writeGraphPath") && params["writeGraphPath"].is_string() &&
            !params["writeGraphPath"].get<std::string>().empty())
        {
            const std::filesystem::path writePath(params["writeGraphPath"].get<std::string>());
            std::error_code ec;
            if (writePath.has_parent_path())
                std::filesystem::create_directories(writePath.parent_path(), ec);
            std::ofstream out(writePath, std::ios::binary | std::ios::trunc);
            if (!out.is_open())
                return Editor::RefuseRequest("Failed to write graph file: " + writePath.string());
            out.write(req.GraphJsonText.data(),
                      static_cast<std::streamsize>(req.GraphJsonText.size()));
        }
    }

    std::string cookErr;
    if (!Engine::Renderer::CookVirtualMaterialBundleFromProceduralGraphFile(req, cookErr))
        return Editor::RefuseRequest("Procedural bake failed: " + cookErr);

    PageStreaming::VirtualMaterialBundleHeader hdr{};
    std::string hdrErr;
    if (!PageStreaming::ReadVirtualMaterialBundleHeaderFromFile(outputPath, hdr, hdrErr))
        return Editor::RefuseRequest("Baked .vmat verification failed: " + hdrErr);

    return json{
        {"ok", true},
        {"outputPath", outputPath.generic_string()},
        {"bundleId", hdr.BundleId},
        {"width", hdr.BaseWidth},
        {"height", hdr.BaseHeight},
        {"mipCount", hdr.MipCount},
        {"pageCount", hdr.Directory.size()},
        {"encoding",
         hdr.Encoding == PageStreaming::VirtualMaterialEncoding::Bc7Bc5 ? "bc7bc5" : "rgba8"},
        {"wrapMode",
         hdr.WrapMode == PageStreaming::VirtualMaterialWrapMode::Repeat ? "repeat" : "clamp"},
    };
}

json HandleCookAllVirtualMaterials(const json& params)
{
    const std::filesystem::path wsRoot = EngineCore::GetInstance().GetWorkspaceRoot();
    if (wsRoot.empty())
        return Editor::RefuseRequest("No workspace root is open");

    const bool forceRecook = params.value("force", false);
    const AssetRegistry& registry = EngineCore::GetInstance().GetAssetManager().GetRegistry();
    Engine::Renderer::RenderServices* rs = EngineCore::GetInstance().GetRenderServices();
    const Engine::Renderer::VirtualMaterialBatchCookStats stats =
        Engine::Renderer::CookProjectVirtualMaterialBundles(wsRoot, registry, rs, forceRecook);

    return json{
        {"ok", stats.BundlesFailed == 0u},
        {"materialsScanned", stats.MaterialsScanned},
        {"bundlesCooked", stats.BundlesCooked},
        {"bundlesReused", stats.BundlesReused},
        {"bundlesFailed", stats.BundlesFailed},
        {"bundlesReloaded", stats.BundlesReloaded},
        {"errors", stats.Errors},
    };
}

json HandleReloadVirtualMaterialBundle(const json& params)
{
    if (!params.contains("path") || !params["path"].is_string() ||
        params["path"].get<std::string>().empty())
    {
        return Editor::RefuseRequest("Missing required parameter: path");
    }

    auto* rs = EngineCore::GetInstance().GetRenderServices();
    if (!rs)
        return Editor::RefuseRequest("No render services: the renderer has not started");
    auto* vm = rs->GetFeature<Engine::Renderer::VirtualMaterialRenderFeature>();
    if (!vm)
        return Editor::RefuseRequest("VirtualMaterialRenderFeature is not active");

    std::filesystem::path bundlePath(params["path"].get<std::string>());
    if (bundlePath.is_relative())
    {
        const std::filesystem::path assetRoot =
            EngineCore::GetInstance().GetAssetManager().GetAssetRoot();
        if (!assetRoot.empty())
            bundlePath = assetRoot / bundlePath;
    }

    const uint32_t reloaded = vm->ReloadBundleFromFile(bundlePath);
    return json{{"ok", true}, {"path", bundlePath.generic_string()}, {"reloadedPools", reloaded}};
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
    // virtual_material_bake_procedural — bake a procedural material preset or graph directly to .vmat.
    server.RegisterHandler("virtual_material_bake_procedural",
                           [](const EditorDebugServer::RequestContext& ctx) -> json
                           { return HandleBakeProceduralVirtualMaterial(ctx.params); });
    // cook_all_virtual_materials — batch-cook all .material virtualMaterialBundle assets in the project.
    server.RegisterHandler("cook_all_virtual_materials",
                           [](const EditorDebugServer::RequestContext& ctx) -> json
                           { return HandleCookAllVirtualMaterials(ctx.params); });
    // reload_virtual_material_bundle — reload an on-disk .vmat bundle across active GPU pools.
    server.RegisterHandler("reload_virtual_material_bundle",
                           [](const EditorDebugServer::RequestContext& ctx) -> json
                           { return HandleReloadVirtualMaterialBundle(ctx.params); });
}

} // namespace GameEngine
