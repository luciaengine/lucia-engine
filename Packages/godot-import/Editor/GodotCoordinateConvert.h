#pragma once

#include "GodotTypes.h"
#include "Mathematics/Matrix3x3.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace GameEngine::GodotImport
{

struct ConvertedTransform
{
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    Mathematics::Matrix3x3 Basis = Mathematics::Matrix3x3::Identity();

    bool IsDecomposable() const;
    /// Decomposes Basis into a proper-rotation quaternion and signed scale (negative sx encodes reflection).
    void Decompose(Mathematics::Quaternion& outRotation, Mathematics::Vector3& outScale) const;
};

/// Converts a Godot right-handed position (+X right, +Y up, -Z forward) to Lucia (+X right, +Y up, +Z forward).
Mathematics::Vector3 ConvertGodotPosition(const Mathematics::Vector3& godotPos);

/// Converts a Godot right-handed rotation quaternion to Lucia left-handed coordinates via S * R * S.
Mathematics::Quaternion ConvertGodotQuaternion(const Mathematics::Quaternion& godotQuat);

/// Converts Godot Euler angles (radians, default YXZ order = 2) to a Lucia left-handed quaternion.
Mathematics::Quaternion GodotEulerToLuciaQuaternion(const Mathematics::Vector3& euler, int64_t order = 2);

/// Converts a Godot row-major 3x3 basis via similarity transform B_L = S * B_G * S where S = diag(1, 1, -1).
Mathematics::Matrix3x3 ConvertGodotBasis(const GodotBasisData& godotBasis);

/// Converts a Godot Transform3D to Lucia coordinates.
ConvertedTransform ConvertGodotTransform(const GodotTransform3DData& godotTransform);

/// Reads a node's local transform from `transform`, or from `position`/`rotation`/`quaternion`/`scale`/`basis`.
GodotTransform3DData ExtractGodotNodeTransform(const GodotPropertyMap& props);

/// Composes two Godot Transform3D values (parent * child).
GodotTransform3DData MultiplyGodotTransform(const GodotTransform3DData& parent, const GodotTransform3DData& child);

/// Multiplies a converted Lucia basis on the right by R_y(180 deg) = diag(-1, 1, -1) so glTF/GLB assets
/// loaded with Lucia's default MirrorAxis={true,false,false} match Godot's S=diag(1,1,-1) frame.
Mathematics::Matrix3x3 ApplyGltfAlignment(const Mathematics::Matrix3x3& luciaBasis);

/// Converts an OBJ file from Godot right-handed Z-back to Lucia left-handed Z-forward by negating Z on
/// positions/normals and reversing face vertex winding.
bool ConvertObjFileRightToLeft(const std::filesystem::path& srcObj,
                               const std::filesystem::path& dstObj,
                               std::string* outError = nullptr);

/// Writes a triangulated cylinder (or frustum) OBJ in Lucia coordinates with outward winding.
bool WriteCylinderObj(const std::filesystem::path& dstObj,
                      float topRadius,
                      float bottomRadius,
                      float height,
                      uint32_t radialSegments,
                      bool capTop,
                      bool capBottom,
                      std::string* outError = nullptr);

/// Writes a triangulated capsule OBJ in Lucia coordinates with outward winding.
bool WriteCapsuleObj(const std::filesystem::path& dstObj,
                     float radius,
                     float totalHeight,
                     uint32_t radialSegments,
                     uint32_t rings,
                     std::string* outError = nullptr);

} // namespace GameEngine::GodotImport
