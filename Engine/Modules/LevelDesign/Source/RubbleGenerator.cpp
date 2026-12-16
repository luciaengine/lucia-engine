// Procedural fractured rubble generator adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#include "LevelDesign/RubbleGenerator.h"

#include "LevelDesign/MeshCut.h"
#include "LevelDesign/MeshOps.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::LevelDesign
{
namespace
{

uint32 NextRand(uint32& state)
{
    state ^= state << 13u;
    state ^= state >> 17u;
    state ^= state << 5u;
    return state;
}

float32 Rand01(uint32& state)
{
    return static_cast<float32>(NextRand(state) >> 8u) / static_cast<float32>(1u << 24u);
}

} // namespace

std::vector<PolyMesh> GenerateRubblePieces(const RubbleOptions& options)
{
    std::vector<PolyMesh> pieces;
    const uint32 count = std::max(1u, options.PieceCount);
    pieces.reserve(count);

    uint32 rng = options.Seed != 0u ? options.Seed : 0x517CC1B7u;
    for (uint32 i = 0u; i < count; ++i)
    {
        const float32 rx = options.MinRadius + (options.MaxRadius - options.MinRadius) * Rand01(rng);
        const float32 ry = options.MinRadius + (options.MaxRadius - options.MinRadius) * Rand01(rng);
        const float32 rz = options.MinRadius + (options.MaxRadius - options.MinRadius) * Rand01(rng);

        PolyMesh chunk = MakeBox(Mathematics::Vector3(rx * 2.0f, ry * 1.4f, rz * 2.0f));
        chunk = SetFaceMaterial(chunk, {}, options.MaterialSlot);

        // Chisel 3 oblique fracture planes across corners for angular stone rubble.
        for (uint32 k = 0u; k < 3u; ++k)
        {
            const float32 theta = Rand01(rng) * 2.0f * std::numbers::pi_v<float32>;
            const float32 phi = (Rand01(rng) - 0.5f) * std::numbers::pi_v<float32>;
            const Mathematics::Vector3 n(std::cos(theta) * std::cos(phi), std::sin(phi),
                                           std::sin(theta) * std::cos(phi));
            CutVolume cut;
            cut.Op = CutOp::Subtract;
            cut.Shape = CutShape::Box;
            cut.Center = n * (std::max({rx, ry, rz}) * 1.15f);
            cut.HalfExtents = Mathematics::Vector3(rx * 1.5f, ry * 1.5f, rz * 1.5f);
            cut.Rotation = Mathematics::Quaternion::FromAxisAngle(
                Mathematics::Vector3::Cross(Mathematics::Vector3(0.0f, 1.0f, 0.0f), n)
                    .NormalizeOr(Mathematics::Vector3(1.0f, 0.0f, 0.0f)),
                0.6f);
            cut.CapMaterialSlot = options.MaterialSlot;
            PolyMesh chipped = ApplyMeshCut(chunk, cut);
            if (!chipped.Empty())
                chunk = std::move(chipped);
        }

        pieces.push_back(std::move(chunk));
    }
    return pieces;
}

} // namespace GameEngine::LevelDesign
