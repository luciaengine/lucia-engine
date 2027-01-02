#pragma once

#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

struct CrayonCharacter
{
    bool Enabled = true;
    bool AnimatePreview = true;
    bool RequiresAttribution = true;
    std::uint8_t ArchetypeIndex = 0u;    // 0..4 built-in presets
    std::uint8_t SourceRestPose = 1u;    // 0=APose, 1=TPose
    std::uint8_t TargetRestPose = 1u;    // 0=APose, 1=TPose
    std::uint8_t ShadingStyle = 0u;      // 0=MatteClay, 1=ToonRim, 2=CrayonHatch
    std::uint8_t PreviewPose = 0u;       // 0..4 preview poses

    float PreviewSpeed = 1.0f;
    float HeightMeters = 1.68f;
    float HeadScale = 1.15f;
    float NeckLength = 1.0f;
    float ShoulderWidth = 0.98f;
    float ChestDepth = 1.0f;
    float WaistWidth = 1.0f;
    float HipWidth = 1.0f;
    float ArmLength = 1.0f;
    float LegLength = 1.0f;
    float LimbBulk = 1.0f;
    float HandFootScale = 1.0f;

    float RimIntensity = 0.18f;
    float HatchDensity = 8.0f;
    float ClothStiffness = 0.48f;
    float ClothDrape = 0.62f;
    float ClothDamping = 0.35f;
};

static_assert(std::is_trivially_copyable_v<CrayonCharacter>,
              "CrayonCharacter must remain trivially copyable for ECS");
static_assert(sizeof(CrayonCharacter) <= 256,
              "CrayonCharacter must stay compact (<= 256 bytes) for ECS chunks");

} // namespace GameEngine::Components
