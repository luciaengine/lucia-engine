#include "DebugServer/JasperToolHandlers.h"

#include "DebugServer/DebugServerReply.h"
#include "DebugServer/EditorDebugServer.h"
#include "Diagnostics/ProfilingHints.h"
#include "Image/Decode.h"
#include "Image/Encode.h"
#include "Image/ImageDiff.h"
#include "Physics/PhysicsPlacementSolver.h"
#include "Platform/SafeArea.h"
#include "Scene/SceneCheck.h"
#include "SpriteNormals/SpriteNormals.h"
#include "TextureSynthesis/TextureSynthesis.h"

#include <nlohmann/json.hpp>

#include <fstream>
#include <vector>

namespace GameEngine
{
namespace
{

bool ReadBinaryFile(const std::string& path, std::vector<uint8>& outBytes)
{
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs)
        return false;
    const auto size = ifs.tellg();
    if (size < 0)
        return false;
    outBytes.resize(static_cast<size_t>(size));
    ifs.seekg(0, std::ios::beg);
    return static_cast<bool>(ifs.read(reinterpret_cast<char*>(outBytes.data()), size));
}

} // namespace

void RegisterJasperToolHandlers(EditorDebugServer& server)
{
    JasperToolHandlers::Register(server);
}

void JasperToolHandlers::Register(EditorDebugServer& server)
{
    server.RegisterHandler("scene_check", [](const EditorDebugServer::RequestContext& ctx) -> nlohmann::json {
        std::vector<Scene::SceneCheckEntity> entities;
        if (ctx.params.contains("entities") && ctx.params["entities"].is_array())
        {
            for (const auto& je : ctx.params["entities"])
            {
                if (!je.is_object())
                    continue;
                Scene::SceneCheckEntity e{};
                e.EntityId = je.value("entityId", uint64{0});
                e.Name = je.value("name", std::string{});
                e.Active = je.value("active", true);
                e.Visible = je.value("visible", true);
                e.Selected = je.value("selected", false);
                e.HasRenderable = je.value("hasRenderable", false);
                e.HasCollider = je.value("hasCollider", false);
                e.HasChildren = je.value("hasChildren", false);
                e.ReferencedByOther = je.value("referencedByOther", false);
                e.InPrefabInstance = je.value("inPrefabInstance", false);
                if (je.contains("scale") && je["scale"].is_array() && je["scale"].size() >= 3)
                    e.Scale = Mathematics::Vector3(je["scale"][0], je["scale"][1], je["scale"][2]);
                if (je.contains("position") && je["position"].is_array() && je["position"].size() >= 3)
                    e.Position = Mathematics::Vector3(je["position"][0], je["position"][1], je["position"][2]);
                if (je.contains("components") && je["components"].is_array())
                {
                    for (const auto& c : je["components"])
                    {
                        if (c.is_string())
                            e.Components.push_back(c.get<std::string>());
                    }
                }
                entities.push_back(std::move(e));
            }
        }

        Scene::SceneCheckOptions opts{};
        opts.CheckEmptyObjects = ctx.params.value("checkEmptyObjects", false);
        auto findings = Scene::SceneChecker::Run(entities, opts);

        nlohmann::json out = nlohmann::json::array();
        for (const auto& f : findings)
        {
            out.push_back({
                {"id", f.FindingId},
                {"rule", Scene::SceneChecker::RuleName(f.Rule)},
                {"severity", Scene::SceneChecker::SeverityName(f.Severity)},
                {"entityId", f.EntityId},
                {"entityName", f.EntityName},
                {"message", f.Message},
                {"canFix", f.CanFix()},
                {"cantFixReason", f.CantFixReason},
            });
        }
        return nlohmann::json{{"findings", std::move(out)}, {"count", findings.size()}};
    });

    server.RegisterHandler("image_diff", [](const EditorDebugServer::RequestContext& ctx) -> nlohmann::json {
        const std::string pathA = ctx.params.value("pathA", std::string{});
        const std::string pathB = ctx.params.value("pathB", std::string{});
        const uint8_t threshold = static_cast<uint8_t>(ctx.params.value("threshold", 2));
        if (pathA.empty() || pathB.empty())
            return Editor::RefuseRequest("image_diff requires 'pathA' and 'pathB'.");

        std::vector<uint8> bytesA, bytesB;
        if (!ReadBinaryFile(pathA, bytesA) || !ReadBinaryFile(pathB, bytesB))
            return Editor::RefuseRequest("Failed to read input image file(s).");

        const auto imgA = Image::Decode8(bytesA, pathA, Image::DecodeChannels::Rgba);
        const auto imgB = Image::Decode8(bytesB, pathB, Image::DecodeChannels::Rgba);
        if (!imgA.Valid || !imgB.Valid || imgA.Width != imgB.Width || imgA.Height != imgB.Height)
            return Editor::RefuseRequest("Images must decode cleanly and share identical dimensions.");

        const auto diff = Image::CompareRgba8(imgA.Pixels, imgB.Pixels,
                                              static_cast<int32_t>(imgA.Width),
                                              static_cast<int32_t>(imgA.Height),
                                              threshold, false);
        return nlohmann::json{
            {"compatible", diff.Compatible},
            {"psnrDb", diff.PsnrDb},
            {"mae", diff.MeanAbsoluteError},
            {"maxChannelDiff", diff.MaxChannelDiff},
            {"changedPercent", diff.ChangedPixelPercent},
            {"dirtyBounds", {diff.DirtyMinX, diff.DirtyMinY, diff.DirtyMaxX, diff.DirtyMaxY}},
        };
    });

    server.RegisterHandler("profiling_hints", [](const EditorDebugServer::RequestContext& ctx) -> nlohmann::json {
        Editor::FrameProfileSummary summary{};
        summary.FrameMs = ctx.params.value("frameMs", 0.0);
        summary.CpuFrameMs = ctx.params.value("cpuFrameMs", 0.0);
        summary.GpuFrameMs = ctx.params.value("gpuFrameMs", 0.0);
        summary.TotalDrawCalls = ctx.params.value("drawCalls", 0u);
        summary.TargetBudgetMs = ctx.params.value("targetBudgetMs", 16.67);
        if (ctx.params.contains("passes") && ctx.params["passes"].is_array())
        {
            for (const auto& jp : ctx.params["passes"])
            {
                if (!jp.is_object())
                    continue;
                summary.Passes.push_back(Editor::PassTimingSample{
                    jp.value("name", std::string{}),
                    jp.value("gpuMs", 0.0),
                    jp.value("cpuMs", 0.0),
                    jp.value("drawCalls", 0u),
                });
            }
        }
        const auto hints = Editor::AnalyzeProfilingHints(summary);
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& h : hints)
        {
            arr.push_back({
                {"severity", static_cast<int>(h.Severity)},
                {"category", h.Category},
                {"message", h.Message},
                {"remediation", h.Remediation},
            });
        }
        return nlohmann::json{{"hints", std::move(arr)}};
    });

    server.RegisterHandler("physics_place", [](const EditorDebugServer::RequestContext& ctx) -> nlohmann::json {
        std::vector<Physics::PlacementBody> bodies;
        if (ctx.params.contains("bodies") && ctx.params["bodies"].is_array())
        {
            for (const auto& jb : ctx.params["bodies"])
            {
                if (!jb.is_object())
                    continue;
                Physics::PlacementBody b{};
                b.EntityId = jb.value("entityId", uint64{0});
                b.IsStatic = jb.value("isStatic", false);
                b.IsSelected = jb.value("isSelected", false);
                if (jb.contains("position") && jb["position"].is_array() && jb["position"].size() >= 3)
                    b.Position = Mathematics::Vector3(jb["position"][0], jb["position"][1], jb["position"][2]);
                if (jb.contains("halfExtents") && jb["halfExtents"].is_array() && jb["halfExtents"].size() >= 3)
                    b.HalfExtents = Mathematics::Vector3(jb["halfExtents"][0], jb["halfExtents"][1], jb["halfExtents"][2]);
                bodies.push_back(b);
            }
        }
        Physics::PlacementOptions opts{};
        opts.Mode = static_cast<Physics::PlacementMode>(ctx.params.value("mode", 0));
        const auto res = Physics::PhysicsPlacementSolver::Solve(bodies, opts);
        nlohmann::json deltas = nlohmann::json::array();
        for (const auto& d : res.Deltas)
        {
            deltas.push_back({
                {"entityId", d.EntityId},
                {"moved", d.Moved},
                {"hitSurface", d.HitSurface},
                {"finalPosition", {d.FinalPosition.x, d.FinalPosition.y, d.FinalPosition.z}},
            });
        }
        return nlohmann::json{{"converged", res.Converged}, {"iterations", res.IterationsUsed}, {"deltas", std::move(deltas)}};
    });

    server.RegisterHandler("generate_sprite_normals", [](const EditorDebugServer::RequestContext& ctx) -> nlohmann::json {
        const std::string inputPath = ctx.params.value("inputPath", std::string{});
        const std::string outputPath = ctx.params.value("outputPath", std::string{});
        if (inputPath.empty() || outputPath.empty())
            return Editor::RefuseRequest("generate_sprite_normals requires 'inputPath' and 'outputPath'.");

        std::vector<uint8> inBytes;
        if (!ReadBinaryFile(inputPath, inBytes))
            return Editor::RefuseRequest("Failed to read input sprite image.");

        const auto decoded = Image::Decode8(inBytes, inputPath, Image::DecodeChannels::Rgba);
        if (!decoded.Valid)
            return Editor::RefuseRequest("Failed to decode input sprite image.");

        SpriteNormals::RgbaImage src{static_cast<int32>(decoded.Width), static_cast<int32>(decoded.Height), decoded.Pixels};
        const auto preset = static_cast<SpriteNormals::Preset>(ctx.params.value("preset", static_cast<int>(SpriteNormals::Preset::Default)));
        const auto result = SpriteNormals::Generate(src, SpriteNormals::GetPresetSettings(preset));
        if (!Image::WritePngFile(outputPath, result.NormalMap.Pixels,
                                 static_cast<uint32_t>(result.NormalMap.Width),
                                 static_cast<uint32_t>(result.NormalMap.Height)))
        {
            return Editor::RefuseRequest("Failed to encode/write sprite normal map.");
        }
        return nlohmann::json{
            {"outputPath", outputPath},
            {"usedInflate", result.UsedInflate},
            {"islandCount", result.IslandCount},
            {"warningCount", result.Warnings.size()},
        };
    });

    server.RegisterHandler("synthesize_texture", [](const EditorDebugServer::RequestContext& ctx) -> nlohmann::json {
        const std::string inputPath = ctx.params.value("inputPath", std::string{});
        const std::string outputPath = ctx.params.value("outputPath", std::string{});
        if (inputPath.empty() || outputPath.empty())
            return Editor::RefuseRequest("synthesize_texture requires 'inputPath' and 'outputPath'.");

        std::vector<uint8> inBytes;
        if (!ReadBinaryFile(inputPath, inBytes))
            return Editor::RefuseRequest("Failed to read input example texture.");

        const auto decoded = Image::Decode8(inBytes, inputPath, Image::DecodeChannels::Rgba);
        if (!decoded.Valid)
            return Editor::RefuseRequest("Failed to decode input example texture.");

        TextureSynthesis::SynthesisRequest req{};
        req.Examples.push_back(TextureSynthesis::RgbaBuffer{
            static_cast<int32>(decoded.Width), static_cast<int32>(decoded.Height), 4, decoded.Pixels});
        req.Params.OutputWidth = ctx.params.value("outputWidth", static_cast<int32>(decoded.Width));
        req.Params.OutputHeight = ctx.params.value("outputHeight", static_cast<int32>(decoded.Height));
        req.Params.Seed = ctx.params.value("seed", uint64{42});
        req.Params.Mode = static_cast<TextureSynthesis::SynthesisMode>(ctx.params.value("mode", 0));

        const auto res = TextureSynthesis::Synthesize(req);
        if (!res.Succeeded())
            return Editor::RefuseRequest(res.Error);

        if (!Image::WritePngFile(outputPath, res.Output.Data,
                                 static_cast<uint32_t>(res.Output.Width),
                                 static_cast<uint32_t>(res.Output.Height)))
        {
            return Editor::RefuseRequest("Failed to encode/write synthesized texture.");
        }
        return nlohmann::json{{"outputPath", outputPath}, {"width", res.Output.Width}, {"height", res.Output.Height}};
    });

    server.RegisterHandler("device_simulate", [](const EditorDebugServer::RequestContext& ctx) -> nlohmann::json {
        const std::string presetId = ctx.params.value("preset", std::string("phone_notch"));
        const auto* preset = Platform::FindSimulatedDevicePreset(presetId);
        if (!preset)
            return Editor::RefuseRequest("Unknown simulated device preset: " + presetId);
        const auto orientation = static_cast<Platform::ScreenOrientation>(ctx.params.value("orientation", 0));
        const auto insets = preset->PortraitInsets.RotateFor(orientation);
        const bool landscape = (orientation == Platform::ScreenOrientation::LandscapeLeft ||
                                orientation == Platform::ScreenOrientation::LandscapeRight);
        const float w = landscape ? preset->PortraitHeight : preset->PortraitWidth;
        const float h = landscape ? preset->PortraitWidth : preset->PortraitHeight;
        const auto safe = Platform::ComputeSafeRect(w, h, insets);
        return nlohmann::json{
            {"preset", preset->Id},
            {"displayName", preset->DisplayName},
            {"width", w},
            {"height", h},
            {"insets", {{"left", insets.Left}, {"right", insets.Right}, {"top", insets.Top}, {"bottom", insets.Bottom}}},
            {"safeRect", {{"x", safe.X}, {"y", safe.Y}, {"width", safe.Width}, {"height", safe.Height}}},
        };
    });
}

} // namespace GameEngine
