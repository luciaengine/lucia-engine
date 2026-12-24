#pragma once

#include "ProcThreeTreeTypes.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace GameEngine::ProcThreeTree
{

/// Ensures single-threaded execution on Emscripten so no-threads Wasm builds never spawn std::async.
void EnsureNativeBackendConfigured();

/// Returns the number of species compiled into the vendored treegen-native C++23 backend.
uint32_t NativeSpeciesCount();

/// Returns true if the given English species name exists in the treegen-native catalog.
bool IsNativeSpecies(std::string_view species);

/// Runs treegen_pbr over an existing RGBA8 texture set (from either native or JS backend) to produce
/// delighted albedo, Castano coverage mips, unit normals, Toksvig roughness-from-normal-variance
/// (swizzled from treegen_pbr's (rough, AO, metal, height) to Lucia's (AO, rough, metal, height)),
/// and scatter maps.
bool FinishTextureSetWithPbr(GeneratedTextureSet& ioSet, bool isLeaf, bool isRock, bool isSoil = false);

/// Generates simplified LOD index chains into Wood/Foliage ExtraLODs when options.GenerateLODs is true.
void ApplyGeneratedLods(GeneratedAsset& asset, const GenerationOptions& options);

/// Attempts to generate an asset directly with treegen-native (C++23) + treegen_pbr.
/// Returns false when the request requires a Studio-only feature, LOD chain, branch colliders,
/// or a species not yet present in treegen-native; outFallbackReason explains why.
bool TryGenerateAssetNative(std::string_view recipeJson, const GenerationOptions& options,
                            GeneratedAsset& outAsset, std::string& outFallbackReason,
                            std::string& outError);

/// Attempts to generate a turf + PBR soil grass tile directly with treegen-native + treegen_pbr.
bool TryGenerateGrassTileNative(std::string_view configJson, GrassTileAsset& outAsset,
                                std::string& outFallbackReason);

/// Pure-C++ catalog metadata over the 1,837 treegen-native species (used when JS runtime is absent).
bool GetNativeCatalogMeta(CatalogMeta& outMeta);

/// Pure-C++ catalog search/filter/sort/slice over the 1,837 treegen-native species.
bool FilterNativeCatalog(const CatalogFilterQuery& query, CatalogFilterResult& outResult);

/// Pure-C++ recipe default builder backed by tg_recipe_create / tg_recipe_set_*.
bool GetNativeRecipeDefaults(std::string_view species, std::string_view overridesJson,
                             std::string& outRecipeJson, std::string& outError);

/// Pure-C++ recipe normalization backed by tg_recipe_create / tg_recipe_set_*.
bool ResolveNativeRecipe(std::string_view recipeJson, std::string& outResolvedJson,
                         std::string& outError);

/// Pure-C++ 4-tab inspector descriptor built directly from tg_recipe values.
bool GetNativeInspectorDescriptor(std::string_view recipeJson, InspectorDescriptor& outDescriptor,
                                  std::string& outError);

/// Pure-C++ deterministic seeded forest scatter using treegen-native tree/shrub species.
bool PlanNativeForest(std::string_view configJson, ForestPlanResult& outPlan, std::string& outError);

/// Pure-C++ asset exporter supporting json, obj/objmtl, ply, and stl formats.
bool ExportNativeAsset(std::string_view recipeJson, std::string_view format,
                       std::string_view optionsJson, ExportResult& outResult, std::string& outError);

} // namespace GameEngine::ProcThreeTree
