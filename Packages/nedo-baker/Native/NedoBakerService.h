#pragma once

#include "NedoBakerComponent.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::NedoBaker
{

struct NedoProbeResult
{
    bool Available = false;
    bool SupportsFp16 = false;
    std::string AdapterName;
    std::string Error;
};

struct NedoBakeSummary
{
    bool Success = false;
    bool UsedFp32 = false;
    std::uint32_t Frames = 0u;
    std::uint32_t Vertices = 0u;
    std::uint32_t Triangles = 0u;
    float Fps = 30.0f;
    double SetupSeconds = 0.0;
    double SimSeconds = 0.0;
    double FirstFrameSeconds = 0.0;
    double MaxPinDriftMm = 0.0;
    std::string AdapterName;
    std::string OutputDir;
    std::string ParametersJson;
    std::string Error;
};

struct NedoAnalysisSummary
{
    bool Success = false;
    int ExitCode = 0;
    std::string ReportJson;
    std::string Error;
};

struct NedoExportSummary
{
    bool Success = false;
    std::string OutputDir;
    std::string Error;
};

class NedoBakerService
{
  public:
    static std::filesystem::path ResolvePackageRoot();
    static std::filesystem::path ResolveExamplePath(Components::NedoPresetId preset);
    static const char* PresetLabel(Components::NedoPresetId preset);

    /// Validates the scene (without requiring a GPU) and returns resolved JSON parameters.
    static bool InspectParameters(Components::NedoPresetId preset,
                                  const std::filesystem::path& customScenePath,
                                  std::string& outJson,
                                  std::string& outError);

    /// Runs upstream CPU self-tests (BVH, topology, material checks) without a GPU.
    static bool RunCpuSelfTest(std::string& outError);

    /// Probes the WebGPU adapter and FP16 shader capability.
    static NedoProbeResult ProbeGpu();

    /// Builds the built-in swatch example scene (33x25 hanging cloth, 61 frames).
    static bool WriteExampleJson(const std::filesystem::path& destPath, std::string& outError);

    /// Runs a full WebGPU cloth bake to `outputDir` (writes meta.json + frames.bin).
    static NedoBakeSummary BakeToDirectory(const Components::NedoBaker& settings,
                                           const std::filesystem::path& outputDir);

    /// Runs upstream cloth quality analysis (crossings, penetration, strain, jitter).
    static NedoAnalysisSummary AnalyzeBake(Components::NedoPresetId preset,
                                           const std::filesystem::path& customScenePath,
                                           const std::filesystem::path& bakeDir);

    /// Compares two baked output directories and returns JSON diff statistics.
    static NedoAnalysisSummary CompareBakes(const std::filesystem::path& bakeDirA,
                                            const std::filesystem::path& bakeDirB);

    /// Exports a bake directory to "obj", "pc2", or "rollout" (NPZ).
    static NedoExportSummary ExportBake(Components::NedoPresetId preset,
                                        const std::filesystem::path& customScenePath,
                                        const std::filesystem::path& bakeDir,
                                        const std::filesystem::path& exportDir,
                                        std::string_view format);

    /// Loads frame 0 (or requested frame) vertices + triangle indices from a bake directory.
    static bool LoadBakeFrameMesh(const std::filesystem::path& bakeDir,
                                  std::uint32_t frameIndex,
                                  std::vector<float>& outPositionsXyz,
                                  std::vector<std::uint32_t>& outTriangles,
                                  std::string& outError);

    /// Loads all baked frames from `bakeDir` once for smooth interpolated Scene View playback.
    static bool LoadAllBakeFrames(const std::filesystem::path& bakeDir,
                                  std::uint32_t& outFrames,
                                  std::uint32_t& outVertices,
                                  float& outFps,
                                  std::vector<float>& outAllPositionsXyz,
                                  std::vector<std::uint32_t>& outTriangles,
                                  std::string& outError);

    /// Loads the rest-pose cloth mesh for a preset without requiring a GPU bake.
    static bool LoadRestPoseMesh(Components::NedoPresetId preset,
                                 const std::filesystem::path& customScenePath,
                                 std::vector<float>& outPositionsXyz,
                                 std::vector<std::uint32_t>& outTriangles,
                                 std::string& outError);
};

} // namespace GameEngine::NedoBaker
