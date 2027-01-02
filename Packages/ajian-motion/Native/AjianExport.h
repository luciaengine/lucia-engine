#pragma once

#include "AjianMotionBridge.h"
#include "Animation/HumanBone.h"
#include "Mathematics/Vector3.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace GameEngine::AjianMotion
{

/// Single entry inside the canonical 51-joint export skeleton table.
struct AjianJointDescriptor
{
    Animation::HumanBone Bone = Animation::HumanBone::None;
    std::int32_t ParentJointIndex = -1;
    Mathematics::Vector3 RestOffsetMeters{0.0f, 0.0f, 0.0f};
};

/// Returns the deterministic 51-joint humanoid descriptor table used by BVH and JSON export.
std::span<const AjianJointDescriptor> GetAjianJointTable51();

/// Serializes an AjianMotionClip into standard BVH text (HIERARCHY + MOTION, ZXY Euler degrees).
std::string ExportClipToBvh(const AjianMotionClip& clip, float fps = 30.0f);

/// Parses a BVH text stream back into an AjianMotionClip.
bool ImportClipFromBvh(std::string_view bvhText,
                       AjianMotionClip& outClip,
                       std::string* outError = nullptr);

/// Serializes an AjianMotionClip into the 51-joint JSON schema (meters, local quaternion [x,y,z,w]).
std::string ExportClipToJson51(const AjianMotionClip& clip, float fps = 30.0f);

/// Parses a 51-joint JSON payload (Lucia json51 or upstream MIT 207-float poses track) into an AjianMotionClip.
bool ImportClipFromJson51(std::string_view jsonText,
                          AjianMotionClip& outClip,
                          std::string* outError = nullptr);

/// Loads a `.json` (51-joint) or `.bvh` motion clip from disk.
bool LoadAjianClipFromFile(const std::filesystem::path& filePath,
                           AjianMotionClip& outClip,
                           std::string* outError = nullptr);

/// Saves an AjianMotionClip as `.json` (51-joint) or `.bvh` to disk, creating parent directories.
bool SaveAjianClipToFile(const AjianMotionClip& clip,
                         const std::filesystem::path& filePath,
                         bool asJson,
                         float fps = 30.0f,
                         std::string* outError = nullptr);

} // namespace GameEngine::AjianMotion
