#pragma once

#include "AnimaJsTypes.h"

#include <span>
#include <string_view>
#include <vector>

namespace GameEngine::AnimaJs
{

std::span<const PackInfo> GetPacks() noexcept;
std::span<const SpeciesInfo> GetSpeciesCatalog() noexcept;
std::size_t GetSpeciesCount() noexcept;

const PackInfo& GetPackInfo(AnimalPack pack) noexcept;
const SpeciesInfo& GetSpeciesByIndex(uint16_t index) noexcept;
const SpeciesInfo* FindSpeciesByKey(std::string_view key) noexcept;
int32_t FindSpeciesIndexByKey(std::string_view key) noexcept;

const HabitatRule& GetHabitatRule(uint16_t speciesIndex) noexcept;

struct ActivityCheckResult
{
    bool Active = false;
    const char* Reason = "";
    HabitatLayer Layer = HabitatLayer::None;
};

ActivityCheckResult EvaluateSpeciesActivity(uint16_t speciesIndex, const BiomeQuery& query) noexcept;
std::vector<uint16_t> SelectSpeciesForBiome(const BiomeQuery& query);

ArchetypeProportions GetArchetypeProportions(uint16_t speciesIndex) noexcept;
ArchetypeProportions GetArchetypeProportions(const SpeciesInfo& species) noexcept;

} // namespace GameEngine::AnimaJs
