#include "MetalPipelineRecord.h"
#include "Rendering/ShaderCache/MetalPipelineArchive.h"
#include "Types/ParseNumber.h"

#include "Types/StringUtils.h"

#include <Metal/Metal.hpp>
#include <nlohmann/json.hpp>

#include <charconv>
#include <format>

namespace GameEngine::Rendering
{

namespace
{

constexpr std::string_view kKindPrefix = "pipeline=";
constexpr std::string_view kLibrariesPrefix = "libraries=";
constexpr std::string_view kDescriptorPrefix = "descriptor=";
constexpr uint32_t kMaxColorAttachments = 8;
// Metal's vertex attribute and vertex buffer tables have 31 entries each.
constexpr uint32_t kMaxVertexAttributes = 31;
constexpr uint32_t kMaxVertexBuffers = 31;

constexpr std::string_view KindName(MetalPipelineKind kind)
{
    switch (kind)
    {
    case MetalPipelineKind::Compute: return "compute";
    case MetalPipelineKind::Render: return "render";
    case MetalPipelineKind::MeshRender: return "mesh";
    }
    return {};
}

std::optional<MetalPipelineKind> KindFromName(std::string_view name)
{
    for (const MetalPipelineKind kind :
         {MetalPipelineKind::Compute, MetalPipelineKind::Render, MetalPipelineKind::MeshRender})
    {
        if (KindName(kind) == name)
            return kind;
    }
    return std::nullopt;
}

// The pipeline-script name of the main0 function of the stage library of @p key.
std::string FunctionName(uint64_t key)
{
    return "alias:" + MetalPipelineLibraryLabel(key) + "#main0";
}

template <typename Enum>
uint64_t Raw(Enum value)
{
    return static_cast<uint64_t>(value);
}

nlohmann::json DescribeColorAttachment(const MTL::RenderPipelineColorAttachmentDescriptor& attachment)
{
    return {
        {"pixel_format", Raw(attachment.pixelFormat())},
        {"blending_enabled", attachment.isBlendingEnabled()},
        {"source_rgb_blend_factor", Raw(attachment.sourceRGBBlendFactor())},
        {"destination_rgb_blend_factor", Raw(attachment.destinationRGBBlendFactor())},
        {"rgb_blend_operation", Raw(attachment.rgbBlendOperation())},
        {"source_alpha_blend_factor", Raw(attachment.sourceAlphaBlendFactor())},
        {"destination_alpha_blend_factor", Raw(attachment.destinationAlphaBlendFactor())},
        {"alpha_blend_operation", Raw(attachment.alphaBlendOperation())},
        {"write_mask", Raw(attachment.writeMask())},
    };
}

// The color attachments up to the last one with a pixel format; the list is positional.
nlohmann::json DescribeColorAttachments(MTL::RenderPipelineColorAttachmentDescriptorArray* attachments)
{
    uint32_t count = 0;
    for (uint32_t slot = 0; slot < kMaxColorAttachments; ++slot)
    {
        if (attachments->object(slot)->pixelFormat() != MTL::PixelFormatInvalid)
            count = slot + 1;
    }
    nlohmann::json described = nlohmann::json::array();
    for (uint32_t slot = 0; slot < count; ++slot)
        described.push_back(DescribeColorAttachment(*attachments->object(slot)));
    return described;
}

// The attachment and rasterization fields that render and mesh pipelines share.
template <typename Descriptor>
void DescribeTargets(const Descriptor& descriptor, nlohmann::json& out)
{
    out["raster_sample_count"] = descriptor.rasterSampleCount();
    if (descriptor.isAlphaToCoverageEnabled())
        out["alpha_to_coverage_enabled"] = true;
    if (descriptor.isAlphaToOneEnabled())
        out["alpha_to_one_enabled"] = true;
    if (!descriptor.isRasterizationEnabled())
        out["rasterization_enabled"] = false;
    if (const nlohmann::json colors = DescribeColorAttachments(descriptor.colorAttachments()); !colors.empty())
        out["color_attachments"] = colors;
    if (descriptor.depthAttachmentPixelFormat() != MTL::PixelFormatInvalid)
        out["depth_attachment_pixel_format"] = Raw(descriptor.depthAttachmentPixelFormat());
    if (descriptor.stencilAttachmentPixelFormat() != MTL::PixelFormatInvalid)
        out["stencil_attachment_pixel_format"] = Raw(descriptor.stencilAttachmentPixelFormat());
}

// The vertex attributes and buffer layouts, positional by attribute location and buffer index. A slot
// the descriptor leaves unset is an empty object. Null when no attribute is set.
nlohmann::json DescribeVertexDescriptor(MTL::VertexDescriptor* vertex)
{
    uint32_t attributeCount = 0;
    uint32_t layoutCount = 0;
    for (uint32_t location = 0; location < kMaxVertexAttributes; ++location)
    {
        const MTL::VertexAttributeDescriptor* attribute = vertex->attributes()->object(location);
        if (attribute->format() == MTL::VertexFormatInvalid)
            continue;
        attributeCount = location + 1;
        layoutCount = std::max(layoutCount, static_cast<uint32_t>(attribute->bufferIndex()) + 1);
    }
    if (attributeCount == 0)
        return nullptr;
    nlohmann::json attributes = nlohmann::json::array();
    for (uint32_t location = 0; location < attributeCount; ++location)
    {
        const MTL::VertexAttributeDescriptor* attribute = vertex->attributes()->object(location);
        if (attribute->format() == MTL::VertexFormatInvalid)
            attributes.push_back(nlohmann::json::object());
        else
            attributes.push_back({{"format", Raw(attribute->format())},
                                  {"offset", attribute->offset()},
                                  {"buffer_index", attribute->bufferIndex()}});
    }
    nlohmann::json layouts = nlohmann::json::array();
    for (uint32_t bufferIndex = 0; bufferIndex < std::min(layoutCount, kMaxVertexBuffers); ++bufferIndex)
    {
        const MTL::VertexBufferLayoutDescriptor* layout = vertex->layouts()->object(bufferIndex);
        if (layout->stride() == 0)
            layouts.push_back(nlohmann::json::object());
        else
            layouts.push_back({{"stride", layout->stride()},
                               {"step_function", Raw(layout->stepFunction())},
                               {"step_rate", layout->stepRate()}});
    }
    return {{"attributes", std::move(attributes)}, {"layouts", std::move(layouts)}};
}

MetalPipelineRecord MakeRecord(MetalPipelineKind kind, std::vector<uint64_t> keys, const nlohmann::json& descriptor)
{
    return {kind, std::move(keys), descriptor.dump()};
}

} // namespace

std::string MetalPipelineLibraryLabel(uint64_t key)
{
    return std::format("{:016x}", key);
}

std::string FormatMetalPipelineRecord(const MetalPipelineRecord& record)
{
    std::string libraries;
    for (const uint64_t key : record.LibraryKeys)
    {
        if (!libraries.empty())
            libraries += ',';
        libraries += MetalPipelineLibraryLabel(key);
    }
    return std::format("{}{} {}{} {}{}", kKindPrefix, KindName(record.Kind), kLibrariesPrefix, libraries,
                       kDescriptorPrefix, record.Descriptor);
}

bool ParseMetalPipelineRecord(std::string_view line, MetalPipelineRecord& out)
{
    const size_t kindEnd = line.find(' ');
    const size_t librariesEnd = kindEnd == std::string_view::npos ? kindEnd : line.find(' ', kindEnd + 1);
    if (librariesEnd == std::string_view::npos)
        return false;
    const std::string_view kind = line.substr(0, kindEnd);
    const std::string_view libraries = line.substr(kindEnd + 1, librariesEnd - kindEnd - 1);
    const std::string_view descriptor = line.substr(librariesEnd + 1);
    if (!kind.starts_with(kKindPrefix) || !libraries.starts_with(kLibrariesPrefix) ||
        !descriptor.starts_with(kDescriptorPrefix))
        return false;
    const std::optional<MetalPipelineKind> parsedKind = KindFromName(kind.substr(kKindPrefix.size()));
    if (!parsedKind)
        return false;
    MetalPipelineRecord parsed{*parsedKind, {}, std::string(descriptor.substr(kDescriptorPrefix.size()))};
    for (std::string_view label : Split(libraries.substr(kLibrariesPrefix.size()), ','))
    {
        const auto key = ParseUnsigned(label, 16);
        if (label.size() != 16 || !key)
            return false;
        parsed.LibraryKeys.push_back(*key);
    }
    if (parsed.LibraryKeys.empty() || !nlohmann::json::accept(parsed.Descriptor))
        return false;
    out = std::move(parsed);
    return true;
}

bool IsMetalPipelineRecordLine(std::string_view line)
{
    MetalPipelineRecord parsed;
    return ParseMetalPipelineRecord(line, parsed);
}

std::string DefaultMetalComputePipelineRecord(uint64_t computeKey)
{
    const auto descriptor = NS::TransferPtr(MTL::ComputePipelineDescriptor::alloc()->init());
    return FormatMetalPipelineRecord(DescribeComputePipeline(*descriptor.get(), computeKey));
}

MetalPipelineRecord DescribeComputePipeline(const MTL::ComputePipelineDescriptor& descriptor, uint64_t computeKey)
{
    nlohmann::json described{{"compute_function", FunctionName(computeKey)}};
    if (descriptor.maxTotalThreadsPerThreadgroup() != 0)
        described["max_total_threads_per_threadgroup"] = descriptor.maxTotalThreadsPerThreadgroup();
    if (descriptor.threadGroupSizeIsMultipleOfThreadExecutionWidth())
        described["threadgroup_size_is_multiple_of_thread_execution_width"] = true;
    if (descriptor.supportIndirectCommandBuffers())
        described["support_indirect_command_buffers"] = true;
    return MakeRecord(MetalPipelineKind::Compute, {computeKey}, described);
}

MetalPipelineRecord DescribeRenderPipeline(const MTL::RenderPipelineDescriptor& descriptor, uint64_t vertexKey,
                                           std::optional<uint64_t> fragmentKey)
{
    nlohmann::json described{{"vertex_function", FunctionName(vertexKey)}};
    std::vector<uint64_t> keys{vertexKey};
    if (fragmentKey)
    {
        described["fragment_function"] = FunctionName(*fragmentKey);
        keys.push_back(*fragmentKey);
    }
    DescribeTargets(descriptor, described);
    if (descriptor.inputPrimitiveTopology() != MTL::PrimitiveTopologyClassUnspecified)
        described["input_primitive_topology"] = Raw(descriptor.inputPrimitiveTopology());
    if (descriptor.supportIndirectCommandBuffers())
        described["support_indirect_command_buffers"] = true;
    if (nlohmann::json vertex = DescribeVertexDescriptor(descriptor.vertexDescriptor()); !vertex.is_null())
        described["vertex_descriptor"] = std::move(vertex);
    return MakeRecord(MetalPipelineKind::Render, std::move(keys), described);
}

MetalPipelineRecord DescribeMeshRenderPipeline(const MTL::MeshRenderPipelineDescriptor& descriptor,
                                               std::optional<uint64_t> objectKey, uint64_t meshKey,
                                               std::optional<uint64_t> fragmentKey)
{
    nlohmann::json described{{"mesh_function", FunctionName(meshKey)}};
    std::vector<uint64_t> keys{meshKey};
    if (objectKey)
    {
        described["object_function"] = FunctionName(*objectKey);
        keys.push_back(*objectKey);
    }
    if (fragmentKey)
    {
        described["fragment_function"] = FunctionName(*fragmentKey);
        keys.push_back(*fragmentKey);
    }
    DescribeTargets(descriptor, described);
    if (descriptor.maxTotalThreadsPerMeshThreadgroup() != 0)
        described["max_total_threads_per_mesh_threadgroup"] = descriptor.maxTotalThreadsPerMeshThreadgroup();
    if (descriptor.maxTotalThreadsPerObjectThreadgroup() != 0)
        described["max_total_threads_per_object_threadgroup"] = descriptor.maxTotalThreadsPerObjectThreadgroup();
    return MakeRecord(MetalPipelineKind::MeshRender, std::move(keys), described);
}

} // namespace GameEngine::Rendering
