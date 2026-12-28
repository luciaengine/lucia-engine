#pragma once

#include <cstdint>

namespace GameEngine::Engine::Renderer
{

// Keep the offline editor cook and the live material variants on identical stage keys.
inline constexpr uint32_t kPathTracingMaterialMaskId = 0u;
inline constexpr uint32_t kPathTracingMeshOnlyId = 2u;
inline constexpr uint32_t kTransmissionFlag = 1u << 0;

} // namespace GameEngine::Engine::Renderer
