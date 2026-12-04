#pragma once

#include <span>
#include <unordered_map>
#include <string>
#include <vector>

#include "Rendering/Materials/Shader/ShaderMetaValidation.h"

namespace GameEngine {
struct MaterialDocument;
namespace Rendering {

struct ShaderPropertyTable;

struct MaterialValidationInput
{
    std::vector<std::string> propertyNames;
    std::vector<std::string> textureNames;
    // Optional explicit bindings (uniformName -> propertyKey).
    std::unordered_map<std::string, std::string> bindings;
    std::vector<std::string> declaredTextureNames;
    std::vector<std::string> unassignedTextureNames;
    bool usesLegacyProperties = false;
};

/// Collects authored inputs alongside the surface contract that reflection cannot express.
MaterialValidationInput MakeMaterialValidationInput(const MaterialDocument& doc,
                                                   const ShaderPropertyTable* surfaceProperties,
                                                   std::span<const std::string> declaredTextureNames);

// Validates a material's declared properties/textures against reflected ShaderMeta.
// Returns ValidationReport with:
// - unknown properties -> warning
// - missing texture bindings (by name) -> error
ValidationReport ValidateMaterialAgainstMeta(const ShaderMeta& meta,
                                            const MaterialValidationInput& input);

}} // namespace GameEngine::Rendering

