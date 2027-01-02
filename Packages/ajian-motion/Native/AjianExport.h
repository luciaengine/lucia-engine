#pragma once

#include "AjianMotionBridge.h"
#include "Animation/HumanBone.h"
#include "Mathematics/Vector3.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::AjianMotion
{

/// Metadata entry for one motion in the MIT upstream Ajian Motion library (`Motions/index.csv`).
struct AjianCatalogMotion
{
    std::string Id;           ///< e.g. "flight/RailDash"
    std::string Category;     ///< e.g. "flight"
    std::string Title;        ///< Human-readable title derived from Id suffix
    std::string Description;  ///< English description from catalog
    int FeaturedRank = 0;     ///< >0 when highlighted in the upstream featured set
    int Frames = 0;
    float DurationSeconds = 0.0f;
    std::string JsonRelPath;  ///< Relative path under Motions/, e.g. "JSON/flight/RailDash.json"
    std::string BvhRelPath;   ///< Relative path under Motions/, e.g. "BVH/flight/RailDash.bvh"
};

/// Parses upstream `Motions/index.csv` (UTF-8 BOM, RFC-4180 quotes) into catalog entries.
std::vector<AjianCatalogMotion> ParseAjianCatalogCsv(std::string_view csvText);

/// Loads and parses an upstream `Motions/index.csv` file from disk.
std::vector<AjianCatalogMotion> LoadAjianCatalogFromFile(const std::filesystem::path& path);

/// Builds the raw GitHub URL for a relative path inside upstream `Motions/`, rejecting traversal.
std::string BuildAjianUpstreamRawUrl(std::string_view relPath);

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
