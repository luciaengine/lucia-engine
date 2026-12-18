#pragma once

#include "Components/Rendering/MeshRenderer.h"
#include "Engine/Rendering/WorldDrawTypes.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3Int.h"
#include "Rendering/Core/GPUInstanceDepthClass.h"

#include <vector>

namespace GameEngine::Rendering
{
struct GPUInstance;
struct ViewDesc;
}

namespace GameEngine::Engine::Renderer
{

/// GPUInstance flag bits (layout: GPUInstanceDepthClass.h). A row casts when its Shadow Casting is not Off and its
/// LocalBounds (when it has one) casts; Shadows Only sets bit 7 with bit 0 and clears bit 6; the Scene View eye sets
/// only bit 8, which only its culls drop. The world's 16-bit key fills bits 16 to 31.
uint32 ComputeInstanceFlags(Components::ShadowCasting shadowCasting, bool boundsCastShadows, bool receiveShadows,
                            Rendering::MaterialDepthClass depthClass, bool sortedTransparent, bool giEmitter,
                            bool editorHidden, bool shadowDynamic, uint64 worldId);

/// Builds the row of an instance with sector-local `matrix` in sector (sectorX, sectorY, sectorZ); `prevMatrix` is last
/// frame's matrix in this sector (`matrix` with no history). The bounds are local; without bounds the sphere is the
/// translation with radius 1.
void BuildGpuInstancePayload(Rendering::GPUInstance& instance, const Mathematics::Matrix4x4& matrix,
                             const Mathematics::Matrix4x4& prevMatrix, bool hasBounds,
                             const Mathematics::Vector3& boundsCenter, float localBoundsRadius, uint32 mshIdx,
                             uint32 matIdx, uint32 flags, float lodBias, uint32 skinPaletteOffset, uint32 runtimeId,
                             int32 sectorX, int32 sectorY, int32 sectorZ, Rendering::RenderLayerMask renderLayers);

/// The matrix `drawn` that a row drew with last frame in sector `lastSector`, expressed in sector `sector`; `drawn`
/// itself when the sector did not change. The motion-vector source of a rebuilt row.
Mathematics::Matrix4x4 PreviousMatrixInSector(const Mathematics::Matrix4x4& drawn, const Mathematics::Vector3Int& lastSector,
                                              const Mathematics::Vector3Int& sector);

/// Whether `view` draws the world `worldId`: a view of that world, or of every world (world id 0).
bool ViewDrawsWorld(const Rendering::ViewDesc& view, uint64 worldId);

/// Appends one record per view of `matchingViews` whose active layers meet `renderLayers`.
void EmitSubmissions(std::vector<WorldSubmissionRecord>& subs, const std::vector<const Rendering::ViewDesc*>& matchingViews,
                     MeshGPUHandle meshHandle, const Material* material, uint32 instanceIndex, uint32 flags,
                     Rendering::RenderLayerMask renderLayers);

} // namespace GameEngine::Engine::Renderer
