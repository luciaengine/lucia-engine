#pragma once

#include "Types/Types.h"

#include <array>
#include <vector>

namespace GameEngine
{
namespace Rendering
{

struct RoomEnvironmentDesc
{
    uint32 CubemapFaceSize = 64u;
    uint32 EquirectWidth = 256u;
    uint32 EquirectHeight = 128u;
    float32 StudioExposure = 1.0f;
};

struct RoomEnvironmentCubemap
{
    uint32 FaceSize = 64u;
    // +X, -X, +Y, -Y, +Z, -Z in RGBA32F (FaceSize * FaceSize * 4 floats per face)
    std::array<std::vector<float32>, 6> Faces;
};

struct RoomEnvironmentEquirect
{
    uint32 Width = 256u;
    uint32 Height = 128u;
    // RGBA32F row-major pixels
    std::vector<float32> Pixels;
};

/// Evaluates the procedural HDR studio room radiance (softbox overhead/key/fill panels + bounce walls)
/// along world-space unit direction `dir` (x, y, z).
void EvaluateRoomEnvironmentRadiance(float32 dirX,
                                     float32 dirY,
                                     float32 dirZ,
                                     float32 exposure,
                                     float32& outR,
                                     float32& outG,
                                     float32& outB);

/// Generates a zero-asset 6-face RGBA32F studio IBL cubemap.
RoomEnvironmentCubemap GenerateRoomEnvironmentCubemap(const RoomEnvironmentDesc& desc = {});

/// Generates a zero-asset equirectangular RGBA32F panorama from the studio room model.
RoomEnvironmentEquirect GenerateRoomEnvironmentEquirect(const RoomEnvironmentDesc& desc = {});

} // namespace Rendering
} // namespace GameEngine
