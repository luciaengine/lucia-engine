#pragma once

#include "ProcThreeTreeTypes.h"
#include "Types/FlatMap.h"

#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#ifndef GE_PROCTHREETREE_HAS_JS_RUNTIME
#define GE_PROCTHREETREE_HAS_JS_RUNTIME 1
#endif

#if GE_PROCTHREETREE_HAS_JS_RUNTIME
namespace GameEngine::ThreeJsRuntime
{
class BrowserShims;
class QuickJsRuntime;
} // namespace GameEngine::ThreeJsRuntime
#endif

namespace GameEngine::ProcThreeTree
{

/// Process-wide thread-safe host wrapping treegen-native (C++23) + treegen_pbr on all platforms,
/// and the vendored ProcThreeTree JS bundle when GE_PROCTHREETREE_HAS_JS_RUNTIME is enabled.
class ProcThreeTreeRuntime
{
public:
    static ProcThreeTreeRuntime& Get();

    ProcThreeTreeRuntime();
    ~ProcThreeTreeRuntime();

    ProcThreeTreeRuntime(const ProcThreeTreeRuntime&) = delete;
    ProcThreeTreeRuntime& operator=(const ProcThreeTreeRuntime&) = delete;

    bool EnsureInitialized(std::string& outError);
    void Shutdown();
    bool IsInitialized() const;

    /// Overrides the bundle/model asset directory (used by unit tests before first call).
    void SetRuntimeAssetsDir(const std::filesystem::path& dir);

    std::string GetVersion(std::string& outError);
    bool GetCatalogMeta(CatalogMeta& outMeta, std::string& outError);
    bool FilterCatalog(const CatalogFilterQuery& query, CatalogFilterResult& outResult, std::string& outError);
    bool GetRecipeDefaults(std::string_view species, std::string_view overridesJson,
                           std::string& outRecipeJson, std::string& outError);
    bool ResolveRecipe(std::string_view recipeJson, std::string& outResolvedJson, std::string& outError);
    bool GetInspectorDescriptor(std::string_view recipeJson, InspectorDescriptor& outDescriptor,
                                std::string& outError);
    bool GenerateAsset(std::string_view recipeJson, const GenerationOptions& options,
                       GeneratedAsset& outAsset, std::string& outError);
    bool DescribeTree(std::string_view promptText, DescribeResult& outResult, std::string& outError);
    bool GenerateHangingPlant(std::string_view configJson, HangingPlantAsset& outAsset, std::string& outError);
    bool GenerateGrassTile(std::string_view configJson, GrassTileAsset& outAsset, std::string& outError);
    bool PlanForest(std::string_view configJson, ForestPlanResult& outPlan, std::string& outError);
    bool GetShaderPresets(std::vector<ShaderPresetInfo>& outPresets, std::string& outError);
    bool CompileShaderGraph(std::string_view graphJson, std::string& outCompiledJson, std::string& outError);
    bool CompareStudy(std::string_view recipeJson, std::string& outComparisonJson, std::string& outError);
    bool ExportAsset(std::string_view recipeJson, std::string_view format, std::string_view optionsJson,
                     ExportResult& outResult, std::string& outError);
    /// Looks up the upstream numeric catalog ID for `species`, or -1 when absent.
    int32_t FindCatalogIdBySpecies(std::string_view species);

private:
    int32_t FindCatalogIdBySpeciesLocked(std::string_view species);
#if GE_PROCTHREETREE_HAS_JS_RUNTIME
    bool EnsureInitializedLocked(std::string& outError);
    std::filesystem::path ResolveRuntimeAssetsDirLocked() const;
    bool LoadDescribeModelBytesLocked(std::vector<uint8_t>& outBytes, std::string& outError);
#endif

    mutable std::mutex m_Mutex;
    std::filesystem::path m_AssetsDirOverride;
    std::filesystem::path m_ResolvedAssetsDir;
    FlatMap<std::string, int32_t> m_SpeciesCatalogIds;
    bool m_SpeciesCatalogIdsLoaded = false;
#if GE_PROCTHREETREE_HAS_JS_RUNTIME
    std::unique_ptr<ThreeJsRuntime::QuickJsRuntime> m_Runtime;
    std::unique_ptr<ThreeJsRuntime::BrowserShims> m_Shims;
#endif
    bool m_Initialized = false;
    bool m_DescribeModelLoaded = false;
};

} // namespace GameEngine::ProcThreeTree
