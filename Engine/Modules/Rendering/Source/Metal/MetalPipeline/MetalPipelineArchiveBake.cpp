#include "Rendering/ShaderCache/MetalPipelineArchive.h"

#include "MetalPipelineRecord.h"

#include "Types/FlatMap.h"
#include "Types/FlatSet.h"
#include "Types/ParseNumber.h"
#include "Types/StringUtils.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <optional>
#include <utility>

namespace GameEngine::Rendering
{

namespace
{

// The metal-tt GPU family of every Apple GPU in a Mac (M1 and later).
constexpr const char* kMacGpuFamily = "apple7";
// macOS version numbers go from 15 to 26: there is no macOS 16 to 25.
constexpr int kFirstYearMajorVersion = 26;
// The lines of tool output an error keeps.
constexpr size_t kErrorLines = 20;

struct OsVersion
{
    int Major = 0;
    int Minor = 0;

    auto operator<=>(const OsVersion&) const = default;
};

bool ReadVersionComponent(std::string_view& text, int& component)
{
    size_t length = text.starts_with('-') ? 1 : 0;
    while (length < text.size() && text[length] >= '0' && text[length] <= '9')
        ++length;
    const auto number = ParseInt(text.substr(0, length));
    if (!number || !std::in_range<int>(*number))
        return false;
    component = static_cast<int>(*number);
    text.remove_prefix(length);
    return true;
}

std::optional<OsVersion> ParseOsVersion(std::string_view text)
{
    text = TrimWhitespaceView(text);
    OsVersion version;
    if (!ReadVersionComponent(text, version.Major))
        return std::nullopt;
    if (text.starts_with('.'))
    {
        text.remove_prefix(1);
        ReadVersionComponent(text, version.Minor);
    }
    return version;
}

std::string FormatOsVersion(const OsVersion& version)
{
    return std::to_string(version.Major) + "." + std::to_string(version.Minor);
}

// The macOS versions to build for, oldest first: the deployment target, each major version after it up
// to the SDK's, and the SDK's own version. A GPU builds at the first version that supports it.
std::vector<std::string> DeploymentTiers(const OsVersion& deployment, const OsVersion& sdk)
{
    std::vector<OsVersion> tiers{deployment};
    for (int major = std::max(deployment.Major + 1, kFirstYearMajorVersion); major <= sdk.Major; ++major)
        tiers.push_back({major, 0});
    tiers.push_back(sdk);
    std::vector<std::string> names;
    OsVersion last = deployment;
    for (const OsVersion& tier : tiers)
    {
        if (!names.empty() && tier <= last)
            continue;
        names.push_back(FormatOsVersion(tier));
        last = tier;
    }
    return names;
}

// The GPU architectures in the commands of a `metal-tt -verbose` run: one applegpu-nt command each.
std::vector<std::string> ParseArchitectures(std::string_view verboseOutput)
{
    constexpr std::string_view kTranslator = "applegpu-nt -arch ";
    std::vector<std::string> architectures;
    for (std::string_view line : Split(verboseOutput, '\n'))
    {
        const size_t at = line.find(kTranslator);
        if (at == std::string_view::npos)
            continue;
        std::string_view rest = line.substr(at + kTranslator.size());
        const auto words = Split(rest, ' ');
        if (words.empty() || words.front().empty())
            continue;
        std::string architecture(words.front());
        if (std::ranges::find(architectures, architecture) == architectures.end())
            architectures.push_back(std::move(architecture));
    }
    return architectures;
}

std::string LastLines(std::string_view text, size_t count)
{
    size_t start = text.size();
    for (size_t lines = 0; start > 0 && lines <= count; --start)
    {
        if (text[start - 1] == '\n')
            ++lines;
    }
    return std::string(TrimWhitespaceView(text.substr(start)));
}

std::vector<uint8_t> ReadBytes(const std::filesystem::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// A pipeline script with @p pipelines, which name the functions of @p libraries by their labels.
nlohmann::json MakeScript(std::span<const MetalPipelineRecord> pipelines,
                          const FlatMap<uint64_t, std::filesystem::path>& libraries)
{
    FlatSet<uint64_t> used;
    nlohmann::json lists = nlohmann::json::object();
    for (const MetalPipelineRecord& pipeline : pipelines)
    {
        const char* list = pipeline.Kind == MetalPipelineKind::Compute  ? "compute_pipelines"
                           : pipeline.Kind == MetalPipelineKind::Render ? "render_pipelines"
                                                                        : "mesh_render_pipelines";
        lists[list].push_back(nlohmann::json::parse(pipeline.Descriptor));
        for (const uint64_t key : pipeline.LibraryKeys)
            used.Insert(key);
    }
    nlohmann::json paths = nlohmann::json::array();
    for (const uint64_t key : used)
        paths.push_back({{"label", MetalPipelineLibraryLabel(key)}, {"path", libraries.Find(key)->string()}});
    return {{"libraries", {{"paths", std::move(paths)}}}, {"pipelines", std::move(lists)}};
}

void WriteScript(const std::filesystem::path& file, const nlohmann::json& script)
{
    std::ofstream(file, std::ios::binary | std::ios::trunc) << script.dump(1);
}

} // namespace

std::filesystem::path MetalPipelineRecordFile(const std::filesystem::path& workspaceRoot)
{
    return workspaceRoot / ".Cache" / "Pipelines" / "MetalPipelines.txt";
}

MetalPipelineArchiveBake BakeMetalPipelineArchive(const std::filesystem::path& recordFile,
                                                  std::span<const MetalBakedLibrary> libraries,
                                                  const std::filesystem::path& workDir, const MetalToolRunner& run,
                                                  std::string_view targetArchitecture)
{
    MetalPipelineArchiveBake bake;
    FlatMap<uint64_t, std::filesystem::path> libraryFiles;
    for (const MetalBakedLibrary& library : libraries)
        libraryFiles.InsertOrAssign(library.Key, library.Library);

    std::vector<MetalPipelineRecord> pipelines;
    std::ifstream in(recordFile, std::ios::binary);
    MetalPipelineRecord parsed;
    for (std::string line; std::getline(in, line);)
    {
        if (!ParseMetalPipelineRecord(line, parsed))
            continue;
        ++bake.RecordedPipelines;
        if (std::ranges::all_of(parsed.LibraryKeys, [&libraryFiles](uint64_t key) { return libraryFiles.Contains(key); }))
            pipelines.push_back(std::move(parsed));
    }
    bake.ScriptedPipelines = static_cast<uint32_t>(pipelines.size());
    if (pipelines.empty())
        return bake;

    std::error_code ec;
    std::filesystem::create_directories(workDir, ec);
    const std::filesystem::path script = workDir / "MetalPipelines.mtlp-json";
    const std::filesystem::path probeScript = workDir / "ArchitectureProbe.mtlp-json";
    WriteScript(script, MakeScript(pipelines, libraryFiles));
    WriteScript(probeScript, MakeScript(std::span(pipelines).first(1), libraryFiles));

    std::string output;
    const std::string sdkArgument = "--show-sdk-version";
    const std::optional<OsVersion> sdk =
        run(std::span(&sdkArgument, 1), output) == 0 ? ParseOsVersion(output) : std::nullopt;
    const std::optional<OsVersion> deployment = ParseOsVersion(GE_METAL_DEPLOYMENT_TARGET);
    if (!sdk || !deployment)
    {
        bake.Error = "cannot read the macOS SDK version: " + LastLines(output, kErrorLines);
        return bake;
    }

    std::vector<std::filesystem::path> tierArchives;
    for (const std::string& tier : DeploymentTiers(*deployment, *sdk))
    {
        // A one-pipeline build lists the GPUs that this macOS version supports.
        output.clear();
        const std::string probeOutput = (workDir / "ArchitectureProbe.metallib").string();
        const std::vector<std::string> probe{"metal-tt", "-verbose", "-gpu-family", kMacGpuFamily,
                                             "-macos-version-min", tier, probeScript.string(), "-o", probeOutput};
        run(probe, output);
        std::vector<std::string> added;
        for (std::string& architecture : ParseArchitectures(output))
        {
            if (!targetArchitecture.empty() && architecture != targetArchitecture)
                continue;
            if (std::ranges::find(bake.Architectures, architecture) == bake.Architectures.end())
                added.push_back(std::move(architecture));
        }
        if (added.empty())
            continue;
        const std::filesystem::path tierArchive = workDir / ("MetalPipelines-" + tier + ".metallib");
        std::filesystem::remove(tierArchive, ec);
        std::vector<std::string> build{"metal-tt", "-macos-version-min", tier};
        for (const std::string& architecture : added)
        {
            build.push_back("-arch");
            build.push_back(architecture);
        }
        build.insert(build.end(), {script.string(), "-o", tierArchive.string()});
        output.clear();
        if (run(build, output) != 0)
        {
            bake.Error += "metal-tt failed for macOS " + tier + ":\n" + LastLines(output, kErrorLines) + "\n";
            continue;
        }
        tierArchives.push_back(tierArchive);
        bake.Architectures.insert(bake.Architectures.end(), added.begin(), added.end());
        if (!targetArchitecture.empty())
            break;
    }
    if (!targetArchitecture.empty() && tierArchives.empty() && bake.Error.empty())
        bake.Error = "No compiler target for " + std::string(targetArchitecture);
    if (tierArchives.size() == 1)
    {
        bake.Archive = ReadBytes(tierArchives.front());
        return bake;
    }
    if (tierArchives.empty())
        return bake;
    const std::filesystem::path merged = workDir / std::string(kMetalPipelineArchiveFileName);
    std::filesystem::remove(merged, ec);
    std::vector<std::string> merge{"metal-lipo", "-create"};
    for (const std::filesystem::path& tierArchive : tierArchives)
        merge.push_back(tierArchive.string());
    merge.insert(merge.end(), {"-output", merged.string()});
    output.clear();
    if (run(merge, output) != 0)
    {
        bake.Error += "metal-lipo failed:\n" + LastLines(output, kErrorLines);
        bake.Architectures.clear();
        return bake;
    }
    bake.Archive = ReadBytes(merged);
    return bake;
}

} // namespace GameEngine::Rendering
