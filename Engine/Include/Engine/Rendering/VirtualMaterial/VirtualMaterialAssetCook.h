#pragma once

#include "PageStreaming/VirtualMaterial/VirtualMaterialCooker.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialTypes.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace JobSystem
{
class WorkStealingThreadPool;
}

namespace GameEngine::ProceduralMaterial
{
struct CompiledMaterialGraph;
}

namespace GameEngine::Engine::Renderer
{

/// Input image file paths and encoding policy for cooking a virtual material bundle (`.vmat`).
struct VirtualMaterialFileCookRequest
{
    uint32_t BundleId = 0;
    std::filesystem::path AlbedoPath{};
    std::filesystem::path NormalPath{};
    std::filesystem::path OrmPath{};
    std::filesystem::path OutputVmatPath{};
    PageStreaming::VirtualMaterialEncoding Encoding =
        PageStreaming::VirtualMaterialEncoding::Bc7Bc5;
    PageStreaming::VirtualMaterialWrapMode WrapMode =
        PageStreaming::VirtualMaterialWrapMode::Clamp;
    bool FallbackToRgba8 = true;
    JobSystem::WorkStealingThreadPool* JobPool = nullptr;
    bool Parallel = true;
};

/// Decodes RGBA8 source image files (`AlbedoPath`, optional `NormalPath` and `OrmPath`),
/// resamples optional planes to match albedo dimensions, cooks all mip/page planes
/// (with BC7/BC5 -> RGBA8 fallback when `FallbackToRgba8` is set and BC7 is unavailable),
/// and writes the serialized `.vmat` bundle atomically to `OutputVmatPath`.
bool CookVirtualMaterialBundleFromFiles(const VirtualMaterialFileCookRequest& request,
                                        std::string& outError);

/// Input specification for cooking a `.vmat` bundle directly from a procedural material graph.
struct VirtualMaterialProceduralCookRequest
{
    uint32_t BundleId = 0;
    std::filesystem::path GraphJsonPath{};
    std::string GraphJsonText{}; // Used when GraphJsonPath is empty
    std::filesystem::path OutputVmatPath{};
    uint32_t SizeOverride = 0; // 0 = use graph's authored Size
    PageStreaming::VirtualMaterialEncoding Encoding =
        PageStreaming::VirtualMaterialEncoding::Bc7Bc5;
    PageStreaming::VirtualMaterialWrapMode WrapMode =
        PageStreaming::VirtualMaterialWrapMode::Repeat;
    bool FallbackToRgba8 = true;
    JobSystem::WorkStealingThreadPool* JobPool = nullptr;
    bool Parallel = true;
};

/// Evaluates an already-compiled procedural material graph directly in memory and cooks it to `.vmat`
/// with zero intermediate PNG files on disk.
bool CookVirtualMaterialBundleFromProceduralGraph(
    const ProceduralMaterial::CompiledMaterialGraph& graph,
    const VirtualMaterialProceduralCookRequest& request,
    std::string& outError);

/// Parses and compiles a procedural material graph (from `GraphJsonPath` or `GraphJsonText`) and
/// cooks all mip/page planes directly to `OutputVmatPath` atomically.
bool CookVirtualMaterialBundleFromProceduralGraphFile(
    const VirtualMaterialProceduralCookRequest& request,
    std::string& outError);

} // namespace GameEngine::Engine::Renderer
