#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace MTL
{
class ComputePipelineDescriptor;
class MeshRenderPipelineDescriptor;
class RenderPipelineDescriptor;
} // namespace MTL

namespace GameEngine::Rendering
{

// The pipeline list of a metal-tt pipeline script that holds a pipeline.
enum class MetalPipelineKind : uint8_t
{
    Compute,
    Render,
    MeshRender,
};

// One pipeline that a development run built: its kind, the translation keys of its stage libraries, and its
// descriptor as a pipeline-script object (JSON). The object names each function by its library key
// (MetalPipelineScriptFunction), so the bake can resolve the libraries.
struct MetalPipelineRecord
{
    MetalPipelineKind Kind = MetalPipelineKind::Compute;
    std::vector<uint64_t> LibraryKeys;
    std::string Descriptor;
};

// One line of the record file: "pipeline=<kind> libraries=<key>,<key> descriptor=<json>".
std::string FormatMetalPipelineRecord(const MetalPipelineRecord& record);
// The record of a line that FormatMetalPipelineRecord wrote. False for any other text.
bool ParseMetalPipelineRecord(std::string_view line, MetalPipelineRecord& out);
bool IsMetalPipelineRecordLine(std::string_view line);

// The pipeline-script library label of the stage library of @p key: the key as 16 hex digits.
std::string MetalPipelineLibraryLabel(uint64_t key);

// The record of each pipeline kind, read from the descriptor the device built the pipeline from. Only the
// fields that the descriptor sets to other than the default go in, as Metal's raw enum values: a field
// the runtime descriptor does not have makes the archive miss.
MetalPipelineRecord DescribeComputePipeline(const MTL::ComputePipelineDescriptor& descriptor, uint64_t computeKey);
MetalPipelineRecord DescribeRenderPipeline(const MTL::RenderPipelineDescriptor& descriptor, uint64_t vertexKey,
                                           std::optional<uint64_t> fragmentKey);
MetalPipelineRecord DescribeMeshRenderPipeline(const MTL::MeshRenderPipelineDescriptor& descriptor,
                                               std::optional<uint64_t> objectKey, uint64_t meshKey,
                                               std::optional<uint64_t> fragmentKey);

} // namespace GameEngine::Rendering
