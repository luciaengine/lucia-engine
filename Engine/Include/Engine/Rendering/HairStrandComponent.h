#pragma once

#include "Engine/Rendering/HairStrandTypes.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"

#include <cstdint>

namespace GameEngine::Components
{

/// ECS component describing a strand-based hair/fur groom with XPBD + Marschner parameters.
struct HairStrandGroom
{
    bool Enabled = true;
    uint32_t StrandCount = 128u;
    uint32_t VerticesPerStrand = 12u;
    float StrandLength = 0.35f;
    float StrandRadius = 0.0025f;
    float RootSpreadRadius = 0.12f;
    Mathematics::Vector4 BaseColor{0.24f, 0.13f, 0.06f, 1.0f};
    Mathematics::Vector3 Absorption{0.35f, 0.72f, 1.25f};
    float LongitudinalRoughness = 0.22f;
    float AzimuthalRoughness = 0.32f;
    float CuticleTiltRadians = -0.052f;
    float Stiffness = 0.95f;
    float BendingStiffness = 0.35f;
    float Damping = 0.985f;
    float WindSensitivity = 1.0f;
    float Wetness = 0.0f;
    bool FollowWeatherWetness = true;
    Engine::Renderer::HairLodTier CurrentLod = Engine::Renderer::HairLodTier::Strands;
    float LodStrandsDistance = 8.0f;
    float LodCardsDistance = 24.0f;
    float LodMeshDistance = 60.0f;
    float LodHysteresis = 0.12f;
};

} // namespace GameEngine::Components
