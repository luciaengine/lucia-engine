#pragma once

#include "Rendering/Core/SpecializationConstants.h"

namespace GameEngine::Engine::Renderer
{

inline constexpr uint32_t kTransmissionFlag = 1u << 0;

// Keep the offline editor cook and the live material variants on identical stage keys.
inline void SetStandardPathTracingMaterial(Rendering::SpecializationConstants& constants)
{
    constants.AddConstant(0u, kTransmissionFlag);
}

inline void SetPathTracingMeshOnly(Rendering::SpecializationConstants& constants)
{
    constants.AddConstant(2u, 1u);
}

} // namespace GameEngine::Engine::Renderer
