#pragma once

#include "KonstruktTypes.h"

#include <cstddef>
#include <span>
#include <string_view>

namespace GameEngine::KonstruktJs
{

std::span<const StructurePreset> GetStructureCatalog();
std::size_t GetPresetCount();
const StructurePreset& GetPreset(StructureKind kind);
const StructurePreset* FindPresetByKey(std::string_view key);
const char* GetFamilyName(StructureFamily family);
std::size_t CountPresetsInFamily(StructureFamily family);

} // namespace GameEngine::KonstruktJs
