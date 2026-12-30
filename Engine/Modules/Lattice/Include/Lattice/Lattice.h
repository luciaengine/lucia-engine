// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
// Free-form deformation (FFD) lattice cage solver and presets adapted from Arakuma-Studio/JasperEngine.

#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <cstdint>
#include <vector>

namespace GameEngine::Lattice
{

enum class LatticePreset : uint8
{
    Identity = 0,
    Bend,
    Twist,
    Taper,
    SquashStretch,
    Wave,
};

struct LatticeVertex
{
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 Normal{0.0f, 1.0f, 0.0f};
};

/// Free-form deformation (FFD) control cage evaluating deformed positions and Jacobian-transformed normals.
class LatticeCage
{
  public:
    LatticeCage(int32 resX = 2,
                int32 resY = 2,
                int32 resZ = 2,
                const Mathematics::Vector3& boundsMin = Mathematics::Vector3(-1, -1, -1),
                const Mathematics::Vector3& boundsMax = Mathematics::Vector3(1, 1, 1));

    int32 ResX() const { return m_ResX; }
    int32 ResY() const { return m_ResY; }
    int32 ResZ() const { return m_ResZ; }
    size_t PointCount() const { return m_CurrentPoints.size(); }

    void ResetToRest();
    void ApplyPreset(LatticePreset preset, float32 amount = 1.0f);

    Mathematics::Vector3 GetControlPoint(int32 x, int32 y, int32 z) const;
    void SetControlPoint(int32 x, int32 y, int32 z, const Mathematics::Vector3& worldPos);

    /// Evaluates the deformed position for a point inside [BoundsMin, BoundsMax].
    Mathematics::Vector3 EvaluatePosition(const Mathematics::Vector3& restPos) const;

    /// Evaluates deformed position and normal using finite-difference Jacobian inverse-transpose.
    LatticeVertex EvaluateVertex(const LatticeVertex& restVertex) const;

    /// Steps per-control-point spring jiggle toward target offsets.
    void StepJiggle(float32 deltaSeconds, float32 stiffness = 40.0f, float32 damping = 6.0f);

    /// Bakes deformation over a mesh vertex array into a new output array.
    std::vector<LatticeVertex> BakeMesh(const std::vector<LatticeVertex>& restVertices) const;

  private:
    size_t Index(int32 x, int32 y, int32 z) const;
    Mathematics::Vector3 EvaluateNormalized(float32 u, float32 v, float32 w) const;

    int32 m_ResX = 2;
    int32 m_ResY = 2;
    int32 m_ResZ = 2;
    Mathematics::Vector3 m_BoundsMin{-1, -1, -1};
    Mathematics::Vector3 m_BoundsMax{1, 1, 1};
    std::vector<Mathematics::Vector3> m_RestPoints;
    std::vector<Mathematics::Vector3> m_TargetPoints;
    std::vector<Mathematics::Vector3> m_CurrentPoints;
    std::vector<Mathematics::Vector3> m_Velocities;
};

} // namespace GameEngine::Lattice
