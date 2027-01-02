#pragma once

// How the glTF loader opens a file and charges its animations' keys: a document passes every check below or is
// refused before any of its accessors is read. ModelAsset::LoadGLTF, the glTF clip path in AnimationClip, the
// model parser and the glTF allocation budget share these rules.

#include "AssetCore/GUID.h"
#include "Types/ByteBuffer.h"
#include "Types/Types.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

struct cgltf_buffer;
struct cgltf_data;
struct cgltf_mesh;

namespace GameEngine {

/// The UTF-8 path of the file cgltf_load_buffers opens for `buffer` of the glTF file at the UTF-8 path
/// `fullPath`: the text of `fullPath` up to its last '/' or '\', then the percent-decoded URI. Empty for a
/// data URI, a URL or no URI (the binary chunk of a .glb).
std::string ExternalGltfBufferPath(const cgltf_buffer& buffer, const std::string& fullPath);

/// True when `uri` is a data URI: the document's JSON holds its bytes, and no file is read for it.
inline bool IsDataUri(std::string_view uri)
{
    return uri.starts_with("data:");
}

/// The external buffer files a load of `bytes`, the glTF or glb at `model`, opens, by the load's own rule
/// (ExternalGltfBufferPath). Sorted, without duplicates. Empty for another format.
Vector<std::filesystem::path> ExternalGltfBufferFiles(std::span<const uint8> bytes, const std::filesystem::path& model);

/// The file a load reads for the glTF image `uri` of the model at `model`: the URI as written (UTF-8, no
/// percent-decode) relative to the model's folder. Empty for an empty URI, a data URI, a URL or a path with a root: the load
/// and an export refuse it.
std::filesystem::path ExternalGltfImageFile(const std::filesystem::path& model, std::string_view uri);

// The path by which a load's step names the buffer file at the UTF-8 path `utf8` (ModelAsset::NextLoadStep), and
// by which its decode finds the bytes: the spelling, made lexically normal, so the step reads no file.
std::filesystem::path NamedBufferPath(std::string_view utf8);

// ModelImport::FindTrackedImage for a load step: the GUID that the engine's registry holds at the path as spelled. An image
// the decode registers was read for it too, and the decode does not use those bytes.
GUID FindTrackedGltfImageWithoutDisk(const std::filesystem::path& imagePath);

// The plan of a model load whose step could not tell without the disk whether a file it reads is in the
// project: it named no file, and the decode reads its files from the disk.
struct GltfDecodeReadsTheDisk
{
};

// The files the last batch of a model load's step named, in their order.
struct GltfLoadSteps
{
    Vector<std::filesystem::path> Named;
    // The batch reads files whose prefix read failed, to their end.
    bool ReadsToTheEnd = false;
};

using GltfExternalBufferStorage = std::unordered_map<std::filesystem::path, ByteBuffer>;

/// Frees the parsed document, then the external file bytes it read from the disk for its buffers.
struct GltfDocumentRelease
{
    std::unique_ptr<GltfExternalBufferStorage> ExternalBuffers;
    void operator()(cgltf_data* document);
};

/// The deepest node hierarchy a glTF file may hold, in levels from a scene root (the root is level 1).
inline constexpr size_t kMaxGltfNodeDepth = 4096;

/// The most vertices MergeStaticPrimitivesByMaterial merges into one mesh: its indices are uint32. On a
/// 32-bit target (wasm32) the cap is size_t's maximum, which no mesh there can reach.
inline constexpr size_t kMaxMergedGltfVertices =
    static_cast<size_t>(std::min<uint64_t>(uint64_t{1} << 32, std::numeric_limits<size_t>::max()));

/// A parsed glTF document whose buffers are loaded; empty when the file was refused.
using GltfDocument = std::unique_ptr<cgltf_data, GltfDocumentRelease>;

/// Owning snapshot of glTF root humanoid extensions and node names.
/// Retained safely after OpenGltfDocument is released so WorkOutHumanoidRig can
/// dispatch VRM 1.0 / 0.x and KHR_humanoid without holding decode-scoped buffers.
struct GltfHumanoidHint
{
    struct ExtensionEntry
    {
        std::string Name;
        std::string Data;
    };

    Vector<ExtensionEntry> Extensions;
    Vector<std::string> NodeNames;
};

/**
 * @brief Opens a .gltf or .glb file for reading.
 *
 * Parses `bytes`, refuses the file when its extensionsRequired lists an extension
 * the engine does not implement or a base64 data URI buffer declares a byteLength
 * past what its payload decodes to (before cgltf would allocate it), loads its
 * buffers (external ones resolve beside `path`, and one shorter than its declared
 * byteLength is refused), refuses a buffer view whose byteStride is outside glTF's
 * 4 to 252 or that runs past its buffer, an accessor whose extent is larger than
 * a size_t holds, decodes each EXT_meshopt_compression buffer view and refuses one
 * whose stride, count, filter or compressed bytes the extension or the file does not
 * allow, or whose decoded bytes pass the file's GltfAllocationBudget, refuses an
 * accessor without a buffer view that declares more elements than the HLOD cache
 * allows a submesh (2^26, or 2^27 for one read only as primitive indices), refuses a
 * node more than kMaxGltfNodeDepth levels below its scene root, runs cgltf_validate,
 * which bounds every buffer view, every accessor that has one and every sparse block
 * by the loaded bytes, every index a buffer view holds by its primitive's vertex
 * count, and the output of every animation channel that targets a node by its
 * input's key count, and refuses a skin with fewer inverse bind matrices than
 * joints. A refused file logs one error that names `path` and the reason (kept in
 * `refusal` when set).
 *
 * Inside an asset decode, a buffer views the external file bytes the decode was handed
 * instead of copying them, so the document must not outlive the decode.
 *
 * @return The document, or an empty one when the file is refused.
 */
GltfDocument OpenGltfDocument(std::span<const uint8> bytes, const std::filesystem::path& path,
                              std::string* refusal);

struct Mesh;

/**
 * @brief Merges the static triangle meshes of a glTF model that share a material into one mesh per
 *        material, baking each source node's transform into the vertices, when the model has at
 *        least 32 such meshes and more than twice as many of them as materials.
 *
 * Skinned, morphed, non-triangle, multiply placed and LOD-chained meshes stay as they are. A
 * material's group whose merged vertex count would pass `maxMergedVertices` (the loader passes
 * kMaxMergedGltfVertices) stays unmerged, with a warning that names `modelName` and the material.
 */
void MergeStaticPrimitivesByMaterial(Vector<Mesh>& meshes, std::string_view modelName, size_t maxMergedVertices);

class GltfAllocationBudget;

/// The name a glTF import gives morph target `targetIndex` of `mesh`: the file's extras.targetNames entry
/// (cgltf's target_names), or "morph_<index>" when the file names none. The model's morph targets and the
/// clip's morph weight channels take their names from it, so a clip channel finds its target by name.
String MorphTargetName(const cgltf_mesh& mesh, size_t targetIndex);

/**
 * @brief Charges `budget` with the keys the glTF clip path sizes for animation `animationIndex` of
 *        `document`: one Animation::AnimKeyframe per element of the input of each channel with a
 *        sampler, an input, an output and a target node, times the morph target count for a weights
 *        channel (a channel the clip path skips for its path is charged too).
 *
 * @return Empty when every channel fits; otherwise the first channel that does not, described for a
 *         refusal: "channel 3 of animation 0 ('Walk') has a key time accessor " and the budget's reason.
 */
std::string ChargeAnimationKeys(const cgltf_data& document, size_t animationIndex, GltfAllocationBudget& budget);

} // namespace GameEngine
