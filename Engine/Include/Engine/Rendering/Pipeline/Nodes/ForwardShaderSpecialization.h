#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace GameEngine::Rendering
{
class SpecializationConstants;
struct ViewDesc;
struct GraphicsPipelineId;
}

namespace GameEngine::Engine::Renderer
{
class RenderServices;

inline constexpr uint32_t kForwardHexTilingConstant = 302;
inline constexpr uint32_t kForwardMaterialRowConstant = 306;
inline constexpr uint32_t kForwardAreaLightsConstant = 310;
inline constexpr uint32_t kForwardLocalShadowsConstant = 311;
inline constexpr uint32_t kForwardShadowTransmittanceConstant = 321;
inline constexpr uint32_t kForwardWeatherSnowConstant = 322;
inline constexpr uint32_t kForwardWeatherRainSkinConstant = 323;

/// Derives forward pipeline constants from live scene and material state.
class ForwardShaderSpecialization
{
  public:
    /// Resolve immutable constants during pass declaration.
    std::shared_ptr<const Rendering::SpecializationConstants> Resolve(
        RenderServices& services, const Rendering::ViewDesc& view);

    /// Match forward preparation order when warming a contributor's concrete pipeline.
    Rendering::GraphicsPipelineId ResolveWarmPipeline(
        RenderServices& services, const Rendering::ViewDesc* view, Rendering::GraphicsPipelineId base,
        const Rendering::SpecializationConstants* draw = nullptr);

  private:
    bool HasHexMaterials(RenderServices& services);

    uint64_t m_MaterialEpoch = 0;
    size_t m_MaterialCount = 0;
    bool m_HexMaterials = true;
    std::array<int32_t, 11> m_State{};
    std::shared_ptr<const Rendering::SpecializationConstants> m_Constants;
};
}
