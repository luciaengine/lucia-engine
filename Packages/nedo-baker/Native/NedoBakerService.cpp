#include "NedoBakerService.h"

#include "Upstream/bake.hpp"
#include "Upstream/core.hpp"
#include "Upstream/geometry.hpp"
#include "Upstream/input.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <stdexcept>

#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

namespace GameEngine::NedoBaker
{
namespace
{

namespace Up = GameEngine::NedoBaker::Upstream;
using Json = nlohmann::json;

std::filesystem::path ExecutableDir()
{
#if defined(__APPLE__)
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    if (size > 0)
    {
        std::string buf(size, '\0');
        if (_NSGetExecutablePath(buf.data(), &size) == 0)
            return std::filesystem::path(buf.c_str()).parent_path();
    }
#endif
    std::error_code ec;
    return std::filesystem::current_path(ec);
}

Up::Scene BuildExampleScene()
{
    Up::Scene s;
    s.frames = 61;
    s.steps = 6;
    s.iterations = 5;
    s.gravity.assign(s.frames, {0, -9.81f, 0});
    Up::Cloth layer;
    layer.name = "swatch";
    layer.material = {.2, 54, 102, .00096, .48, .0041, .38, 1.96};
    constexpr Up::U w = 33, h = 25;
    layer.pose.count = w * h;
    for (Up::U y = 0; y < h; y++)
    {
        for (Up::U x = 0; x < w; x++)
        {
            Up::U i = y * w + x;
            layer.rest.insert(layer.rest.end(), {.02f * x, 1.f - .01f * y, .01732f * y});
            if (x && y)
                layer.triangles.insert(layer.triangles.end(), {i - w - 1, i - 1, i - w, i - w, i - 1, i});
        }
    }
    layer.pins = {0, w - 1};
    for (Up::U i = 0; i < s.frames; i++)
        layer.pose.data.insert(layer.pose.data.end(), layer.rest.begin(), layer.rest.end());
    s.cloth.push_back(std::move(layer));
    return s;
}

Up::Scene LoadPresetScene(Components::NedoPresetId preset,
                          const std::filesystem::path& customScenePath,
                          Json& outMeta)
{
    if (preset == Components::NedoPresetId::Swatch)
    {
        outMeta = Json{
            {"format", "nedo.scene/1"},
            {"name", "swatch"},
            {"frames", 61},
            {"fps", 30},
            {"layers", Json::array({"swatch"})},
        };
        return BuildExampleScene();
    }
    const std::filesystem::path path =
        (preset == Components::NedoPresetId::CustomJson)
            ? customScenePath
            : NedoBakerService::ResolveExamplePath(preset);
    if (path.empty() || !std::filesystem::exists(path))
        throw std::runtime_error("NeDO scene file not found: " + path.string());
    return Up::loadScene(path, outMeta);
}

Json FormatParametersJson(const Up::Scene& s)
{
    Json layers = Json::array();
    for (const auto& l : s.cloth)
    {
        layers.push_back({
            {"name", l.name},
            {"vertices", l.pose.count},
            {"triangles", l.triangles.size() / 3},
            {"pins", l.pins.size()},
            {"lining", l.lining},
            {"animated", l.animated},
        });
    }
    return Json{
        {"frames", s.frames},
        {"substeps", s.steps},
        {"iterations", s.iterations},
        {"fps", s.fps},
        {"vertices", s.verts},
        {"faces", s.faces},
        {"edges", s.edges},
        {"hinges", s.hinges},
        {"bodyRadius", s.bodyRadius},
        {"clothRadius", s.clothRadius},
        {"queryRadius", s.queryRadius()},
        {"filterRings", s.filterRings()},
        {"bodyStiffness", s.bodyStiffness()},
        {"clothStiffness", s.clothStiffness},
        {"deterministic", s.deterministic},
        {"scaleScope", s.scaleScope},
        {"initialization", s.initialization},
        {"layers", std::move(layers)},
    };
}

void WriteBakeDirectory(const Up::Scene& s,
                        const Up::Result& r,
                        const Json& sourceMeta,
                        const std::filesystem::path& outputDir,
                        bool newer)
{
    std::error_code ec;
    std::filesystem::create_directories(outputDir, ec);
    const std::filesystem::path xyzPath = outputDir / "web-dat.f32";
    {
        std::ofstream out(xyzPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open())
            throw std::runtime_error("Failed to open output file: " + xyzPath.string());
        out.write(reinterpret_cast<const char*>(r.xyz.data()),
                  static_cast<std::streamsize>(r.xyz.size() * sizeof(float)));
        if (!out.good())
            throw std::runtime_error("Failed writing web-dat.f32");
    }

    Json layers = Json::array();
    Json counts = Json::array();
    Json tris = Json::array();
    for (const auto& l : s.cloth)
    {
        if (l.lining)
            continue;
        layers.push_back(l.name);
        counts.push_back(l.pose.count);
        for (Up::U idx : l.triangles)
            tris.push_back(idx);
    }

    Json meta{
        {"format", "nedo.bake/1"},
        {"checkpoint", newer ? "2026-12-08" : "2026-12-05"},
        {"precision", s.fp32 ? "fp32" : "fp16"},
        {"deterministic", s.deterministic},
        {"iterations", s.iterations},
        {"substeps", s.steps},
        {"adapter", r.adapter},
        {"frames", s.frames},
        {"fps", s.fps},
        {"vertices", s.stride / 3},
        {"layers", std::move(layers)},
        {"counts", std::move(counts)},
        {"triangles", std::move(tris)},
        {"setupSeconds", r.setup},
        {"seconds", r.seconds},
        {"firstFrameSeconds", r.first},
        {"pinMaxMm", r.pinMM},
    };
    if (sourceMeta.is_object() && sourceMeta.contains("name"))
        meta["scene"] = sourceMeta["name"];

    const std::filesystem::path metaPath = outputDir / "web-dat.json";
    std::ofstream mout(metaPath, std::ios::trunc);
    if (!mout.is_open())
        throw std::runtime_error("Failed to write web-dat.json");
    mout << meta.dump(2) << '\n';
}

} // namespace

std::filesystem::path NedoBakerService::ResolvePackageRoot()
{
    std::vector<std::filesystem::path> candidates;
    const auto exeDir = ExecutableDir();
    if (!exeDir.empty())
    {
        candidates.push_back(exeDir / "Packages" / "nedo-baker");
        candidates.push_back(exeDir / ".." / "Resources" / "Packages" / "nedo-baker");
    }
    std::error_code ec;
    const auto cwd = std::filesystem::current_path(ec);
    if (!ec && !cwd.empty())
        candidates.push_back(cwd / "Packages" / "nedo-baker");
#if defined(GE_NEDO_PACKAGE_DIR)
    candidates.emplace_back(GE_NEDO_PACKAGE_DIR);
#endif
    for (const auto& c : candidates)
    {
        std::error_code checkEc;
        if (std::filesystem::is_directory(c / "Assets" / "Examples", checkEc))
            return std::filesystem::weakly_canonical(c, checkEc);
    }
    return {};
}

std::filesystem::path NedoBakerService::ResolveExamplePath(Components::NedoPresetId preset)
{
    const auto root = ResolvePackageRoot();
    if (root.empty())
        return {};
    switch (preset)
    {
    case Components::NedoPresetId::Sleeve:
        return root / "Assets" / "Examples" / "sleeve.json";
    case Components::NedoPresetId::Contacts:
        return root / "Assets" / "Examples" / "contacts.json";
    case Components::NedoPresetId::Gust:
        return root / "Assets" / "Examples" / "gust.json";
    default:
        return {};
    }
}

const char* NedoBakerService::PresetLabel(Components::NedoPresetId preset)
{
    switch (preset)
    {
    case Components::NedoPresetId::Swatch: return "Hanging Swatch";
    case Components::NedoPresetId::Sleeve: return "Sleeve";
    case Components::NedoPresetId::Contacts: return "Contacts";
    case Components::NedoPresetId::Gust: return "Wind Gust";
    case Components::NedoPresetId::CustomJson: return "Custom JSON";
    }
    return "Hanging Swatch";
}

bool NedoBakerService::InspectParameters(Components::NedoPresetId preset,
                                         const std::filesystem::path& customScenePath,
                                         std::string& outJson,
                                         std::string& outError)
{
    try
    {
        Json meta;
        Up::Scene s = LoadPresetScene(preset, customScenePath, meta);
        s.topology();
        outJson = FormatParametersJson(s).dump(2);
        outError.clear();
        return true;
    }
    catch (const std::exception& ex)
    {
        outError = ex.what();
        return false;
    }
}

bool NedoBakerService::RunCpuSelfTest(std::string& outError)
{
    try
    {
        Up::Scene s = BuildExampleScene();
        s.topology();
        if (s.verts == 0 || s.faces == 0 || s.edges == 0)
            throw std::runtime_error("Example topology produced empty counts");
        Up::Mesh colliderMesh;
        colliderMesh.positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
        colliderMesh.triangles = {0, 1, 2};
        if (!colliderMesh.update(false))
            throw std::runtime_error("BVH build failed for triangle");
        outError.clear();
        return true;
    }
    catch (const std::exception& ex)
    {
        outError = ex.what();
        return false;
    }
}

NedoProbeResult NedoBakerService::ProbeGpu()
{
    NedoProbeResult result;
    try
    {
        bool fp32 = false;
        result.AdapterName = Up::probe(fp32);
        result.Available = true;
        result.SupportsFp16 = !fp32;
    }
    catch (const std::exception& ex)
    {
        result.Available = false;
        result.Error = ex.what();
    }
    return result;
}

bool NedoBakerService::WriteExampleJson(const std::filesystem::path& destPath, std::string& outError)
{
    try
    {
        const Up::Scene s = BuildExampleScene();
        const auto& l = s.cloth.front();
        Json pins = Json::array();
        for (Up::U p : l.pins)
            pins.push_back(p);
        Json verts = Json::array();
        for (size_t i = 0; i < l.pose.count; ++i)
            verts.push_back({l.rest[i * 3 + 0], l.rest[i * 3 + 1], l.rest[i * 3 + 2]});
        Json faces = Json::array();
        for (size_t i = 0; i < l.triangles.size(); i += 3)
            faces.push_back({l.triangles[i + 0], l.triangles[i + 1], l.triangles[i + 2]});
        Json doc{
            {"format", "nedo.scene/1"},
            {"name", "swatch"},
            {"frames", s.frames},
            {"fps", s.fps},
            {"substeps", s.steps},
            {"iterations", s.iterations},
            {"gravity", {0.0, -9.81, 0.0}},
            {"layers", Json::array({Json{
                {"name", l.name},
                {"material", l.material},
                {"vertices", std::move(verts)},
                {"triangles", std::move(faces)},
                {"pins", std::move(pins)},
            }})},
        };
        std::error_code ec;
        if (destPath.has_parent_path())
            std::filesystem::create_directories(destPath.parent_path(), ec);
        std::ofstream out(destPath, std::ios::trunc);
        if (!out.is_open())
            throw std::runtime_error("Cannot write " + destPath.string());
        out << doc.dump(2) << '\n';
        outError.clear();
        return true;
    }
    catch (const std::exception& ex)
    {
        outError = ex.what();
        return false;
    }
}

NedoBakeSummary NedoBakerService::BakeToDirectory(const Components::NedoBaker& settings,
                                                  const std::filesystem::path& outputDir)
{
    NedoBakeSummary summary;
    summary.OutputDir = outputDir.string();
    try
    {
        Json meta;
        Up::Scene s = LoadPresetScene(settings.Preset, settings.CustomScenePath, meta);
        s.fp32 = (settings.Precision == Components::NedoPrecisionId::Fp32);
        s.deterministic = settings.Deterministic;
        s.topology();
        const bool newer = (settings.Checkpoint == Components::NedoCheckpointId::Checkpoint20261208);
        const Up::Result res = Up::simulate(s, newer);
        WriteBakeDirectory(s, res, meta, outputDir, newer);

        summary.Success = true;
        summary.UsedFp32 = s.fp32;
        summary.Frames = s.frames;
        summary.Vertices = s.stride / 3;
        summary.Triangles = s.faces;
        summary.Fps = s.fps;
        summary.SetupSeconds = res.setup;
        summary.SimSeconds = res.seconds;
        summary.FirstFrameSeconds = res.first;
        summary.MaxPinDriftMm = res.pinMM;
        summary.AdapterName = res.adapter;
        summary.ParametersJson = FormatParametersJson(s).dump(2);
    }
    catch (const std::exception& ex)
    {
        summary.Success = false;
        summary.Error = ex.what();
    }
    return summary;
}

NedoAnalysisSummary NedoBakerService::AnalyzeBake(Components::NedoPresetId preset,
                                                  const std::filesystem::path& customScenePath,
                                                  const std::filesystem::path& bakeDir)
{
    NedoAnalysisSummary out;
    try
    {
        Json meta;
        Up::Scene s = LoadPresetScene(preset, customScenePath, meta);
        s.topology();
        Up::Bake bake(bakeDir);
        std::ostringstream captured;
        auto* prevBuf = std::cout.rdbuf(captured.rdbuf());
        int code = 0;
        try
        {
            code = Up::analyze(s, bake, {"--analyze", customScenePath.string(), bakeDir.string()});
        }
        catch (...)
        {
            std::cout.rdbuf(prevBuf);
            throw;
        }
        std::cout.rdbuf(prevBuf);
        out.Success = true;
        out.ExitCode = code;
        out.ReportJson = captured.str();
    }
    catch (const std::exception& ex)
    {
        out.Success = false;
        out.Error = ex.what();
    }
    return out;
}

NedoAnalysisSummary NedoBakerService::CompareBakes(const std::filesystem::path& bakeDirA,
                                                   const std::filesystem::path& bakeDirB)
{
    NedoAnalysisSummary out;
    try
    {
        std::ostringstream captured;
        auto* prevBuf = std::cout.rdbuf(captured.rdbuf());
        int code = 0;
        try
        {
            code = Up::compareBakes({"--compare", bakeDirA.string(), bakeDirB.string()});
        }
        catch (...)
        {
            std::cout.rdbuf(prevBuf);
            throw;
        }
        std::cout.rdbuf(prevBuf);
        out.Success = true;
        out.ExitCode = code;
        out.ReportJson = captured.str();
    }
    catch (const std::exception& ex)
    {
        out.Success = false;
        out.Error = ex.what();
    }
    return out;
}

NedoExportSummary NedoBakerService::ExportBake(Components::NedoPresetId preset,
                                               const std::filesystem::path& customScenePath,
                                               const std::filesystem::path& bakeDir,
                                               const std::filesystem::path& exportDir,
                                               std::string_view format)
{
    NedoExportSummary out;
    out.OutputDir = exportDir.string();
    try
    {
        Json meta;
        Up::Scene s = LoadPresetScene(preset, customScenePath, meta);
        s.topology();
        Up::Bake bake(bakeDir);
        if (format == "rollout" || format == "npz")
        {
            std::error_code ec;
            std::filesystem::create_directories(exportDir.parent_path(), ec);
            std::filesystem::create_directory(exportDir, ec);
            Up::exportRollout(s, bake, exportDir);
        }
        else
        {
            std::error_code ec;
            if (exportDir.has_parent_path())
                std::filesystem::create_directories(exportDir.parent_path(), ec);
            Up::exportAnimation(s, bake, {"--export", customScenePath.string(), bakeDir.string(), exportDir.string(), "--format", std::string(format)});
        }
        out.Success = true;
    }
    catch (const std::exception& ex)
    {
        out.Success = false;
        out.Error = ex.what();
    }
    return out;
}

bool NedoBakerService::LoadBakeFrameMesh(const std::filesystem::path& bakeDir,
                                         std::uint32_t frameIndex,
                                         std::vector<float>& outPositionsXyz,
                                         std::vector<std::uint32_t>& outTriangles,
                                         std::string& outError)
{
    try
    {
        std::ifstream min(bakeDir / "web-dat.json");
        if (!min.is_open())
            throw std::runtime_error("Missing web-dat.json in " + bakeDir.string());
        const Json meta = Json::parse(min);
        const std::uint32_t frames = meta.at("frames").get<std::uint32_t>();
        const std::uint32_t verts = meta.at("vertices").get<std::uint32_t>();
        if (frames == 0 || verts == 0)
            throw std::runtime_error("Empty bake metadata");
        const std::uint32_t clampedFrame = std::min(frameIndex, frames - 1u);
        std::ifstream pin(bakeDir / "web-dat.f32", std::ios::binary);
        if (!pin.is_open())
            throw std::runtime_error("Missing web-dat.f32 in " + bakeDir.string());
        const size_t strideBytes = static_cast<size_t>(verts) * 3u * sizeof(float);
        pin.seekg(static_cast<std::streamoff>(clampedFrame) * static_cast<std::streamoff>(strideBytes));
        outPositionsXyz.resize(static_cast<size_t>(verts) * 3u);
        if (!pin.read(reinterpret_cast<char*>(outPositionsXyz.data()), static_cast<std::streamsize>(strideBytes)))
            throw std::runtime_error("Truncated web-dat.f32");
        outTriangles = meta.value("triangles", std::vector<std::uint32_t>{});
        outError.clear();
        return true;
    }
    catch (const std::exception& ex)
    {
        outError = ex.what();
        return false;
    }
}

bool NedoBakerService::LoadAllBakeFrames(const std::filesystem::path& bakeDir,
                                         std::uint32_t& outFrames,
                                         std::uint32_t& outVertices,
                                         float& outFps,
                                         std::vector<float>& outAllPositionsXyz,
                                         std::vector<std::uint32_t>& outTriangles,
                                         std::string& outError)
{
    try
    {
        std::ifstream min(bakeDir / "web-dat.json");
        if (!min.is_open())
            throw std::runtime_error("Missing web-dat.json in " + bakeDir.string());
        const Json meta = Json::parse(min);
        const std::uint32_t frames = meta.at("frames").get<std::uint32_t>();
        const std::uint32_t verts = meta.at("vertices").get<std::uint32_t>();
        if (frames == 0 || verts == 0)
            throw std::runtime_error("Empty bake metadata");
        const float fps = meta.value("fps", 30.0f);
        std::ifstream pin(bakeDir / "web-dat.f32", std::ios::binary);
        if (!pin.is_open())
            throw std::runtime_error("Missing web-dat.f32 in " + bakeDir.string());
        const size_t totalFloats = static_cast<size_t>(frames) * static_cast<size_t>(verts) * 3u;
        outAllPositionsXyz.resize(totalFloats);
        if (!pin.read(reinterpret_cast<char*>(outAllPositionsXyz.data()),
                      static_cast<std::streamsize>(totalFloats * sizeof(float))))
            throw std::runtime_error("Truncated web-dat.f32");
        outFrames = frames;
        outVertices = verts;
        outFps = (std::isfinite(fps) && fps >= 1.0f) ? fps : 30.0f;
        outTriangles = meta.value("triangles", std::vector<std::uint32_t>{});
        outError.clear();
        return true;
    }
    catch (const std::exception& ex)
    {
        outError = ex.what();
        return false;
    }
}

bool NedoBakerService::LoadRestPoseMesh(Components::NedoPresetId preset,
                                        const std::filesystem::path& customScenePath,
                                        std::vector<float>& outPositionsXyz,
                                        std::vector<std::uint32_t>& outTriangles,
                                        std::string& outError)
{
    try
    {
        Json meta;
        Up::Scene s = LoadPresetScene(preset, customScenePath, meta);
        s.topology();
        outPositionsXyz.clear();
        outTriangles.clear();
        std::uint32_t vertexOffset = 0u;
        for (const auto& layer : s.cloth)
        {
            if (layer.lining)
                continue;
            const std::uint32_t layerVerts = static_cast<std::uint32_t>(layer.rest.size() / 3u);
            outPositionsXyz.insert(outPositionsXyz.end(), layer.rest.begin(), layer.rest.end());
            for (Up::U idx : layer.triangles)
                outTriangles.push_back(vertexOffset + idx);
            vertexOffset += layerVerts;
        }
        if (outPositionsXyz.empty() || outTriangles.empty())
            throw std::runtime_error("Scene preset produced empty cloth geometry");
        outError.clear();
        return true;
    }
    catch (const std::exception& ex)
    {
        outError = ex.what();
        return false;
    }
}

} // namespace GameEngine::NedoBaker
