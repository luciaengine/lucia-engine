#pragma once

#include "Types/ScopedSubscription.h"

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine
{

struct Mesh;
class ModelAsset;

enum class UVUnwrapChannel : uint8_t
{
    Auto = 0,
    UV0 = 1,
    UV1 = 2,
};

struct UVUnwrapOptions
{
    UVUnwrapChannel Channel = UVUnwrapChannel::Auto;
    uint32_t Resolution = 1024;
    uint32_t MarginPixels = 4;
    float StretchLimit = 4.2f;
    uint32_t RaysPerEdge = 24;
    uint32_t MaxSplitDepth = 4;
    bool FastMode = false;
    bool WeldPositions = true;
    bool RegenerateTangentsOnUV0 = true;
};

struct UVUnwrapResult
{
    UVUnwrapChannel WrittenChannel = UVUnwrapChannel::UV0;
    uint32_t ChartCount = 0;
    uint32_t OutputVertexCount = 0;
    float PackScale = 0.0f;
    double RuntimeMs = 0.0;
    std::string Error;

    bool Succeeded() const { return Error.empty(); }
};

struct UVUnwrapRawMeshInput
{
    std::span<const float> Positions;
    std::span<const uint32_t> Indices;
    std::span<const uint32_t> ForcedSeams;
    std::span<const uint32_t> FaceGroups;
};

struct UVUnwrapRawOutput
{
    std::vector<float> UVs;
    std::vector<uint32_t> FacePositions;
    std::vector<uint32_t> FaceUVs;
    uint32_t ChartCount = 0;
    float PackScale = 0.0f;
    double RuntimeMs = 0.0;
    std::string Error;
};

using MeshUVUnwrapProvider =
    std::function<bool(const UVUnwrapRawMeshInput&, const UVUnwrapOptions&, UVUnwrapRawOutput&)>;

/// Registers the active mesh UV unwrap provider until the returned handle drops.
[[nodiscard]] ScopedSubscription RegisterMeshUVUnwrapProvider(std::string_view providerName,
                                                              MeshUVUnwrapProvider provider);

bool HasMeshUVUnwrapProvider();
std::string GetMeshUVUnwrapProviderName();

/// True when `mesh` carries finite non-constant UV0 coordinates.
bool MeshHasAuthoredUV0(const Mesh& mesh);

/// Resolves Auto to UV1 when UV0 already exists, or UV0 when UV0 is absent.
UVUnwrapChannel ResolveUVUnwrapChannel(const Mesh& mesh, UVUnwrapChannel requested);

/// Rebuilds `mesh` with seam-split vertices and applies `raw` UVs onto `targetChannel`.
bool ApplyRawUVUnwrapToMesh(Mesh& mesh, const UVUnwrapRawOutput& raw, UVUnwrapChannel targetChannel,
                            bool regenerateTangentsOnUV0 = true, std::string* outError = nullptr);

/// Unwraps `mesh` through the registered UV unwrap provider and writes the resolved channel.
bool UnwrapMeshUVs(Mesh& mesh, const UVUnwrapOptions& options = {}, UVUnwrapResult* outResult = nullptr);

/// Unwraps every triangle submesh in `model` through the registered provider.
bool UnwrapModelUVs(ModelAsset& model, const UVUnwrapOptions& options = {}, std::string* outError = nullptr);

} // namespace GameEngine
