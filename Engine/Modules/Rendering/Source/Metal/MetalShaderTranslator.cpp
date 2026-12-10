#include "MetalShaderTranslator.h"

#include "MetalArgumentBufferLayout.h"
#include "MetalDirectBindings.h"
#include "Rendering/Core/SpecializationConstants.h"
#include "../Materials/Shader/SpirvInstructions.h"

#include "Logger/Logger.h"
#include "Types/Fnv1a.h"
#include "Platform/Environment.h"

#include <Metal/Metal.hpp>
#include <spirv_cross/spirv_msl.hpp>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>
#include <unordered_set>

namespace GameEngine::Rendering
{

namespace
{

// On-disk cache for translated MSL. SPIRV-Cross translation is pure CPU work
// repeated identically every launch (~1.3s of the first scene frame in the
// editor); macOS's automatic shader cache only covers the Metal compiler
// stages after it. Keyed by a content hash of every translation input.
// GE_METAL_NO_MSL_CACHE=1 disables it when bisecting translator changes.
constexpr uint32_t kMslCacheVersion = 5;

// Seed of the MSL cache key. It is not the FNV-1a offset basis (one digit
// short), but the key names cache files on disk: changing it orphans every
// cached translation.
constexpr uint64_t kMslCacheKeySeed = 1469598103934665603ull;

// SPIR-V to MSL options. They are the same for every stage; ComputeMetalLibraryOptionsHash hashes them.
spirv_cross::CompilerMSL::Options MakeMslOptions(bool tier2ArgumentBuffers = true, MetalShaderStage stage = MetalShaderStage::Fragment)
{
    spirv_cross::CompilerMSL::Options options{};
#if defined(GE_PLATFORM_IOS)
    options.platform = spirv_cross::CompilerMSL::Options::iOS;
    options.set_msl_version(tier2ArgumentBuffers ? 3 : 2, tier2ArgumentBuffers ? 0 : 3);
#else
    options.platform = spirv_cross::CompilerMSL::Options::macOS;
    options.set_msl_version(3, 0);
#endif
    options.argument_buffers = tier2ArgumentBuffers;
    options.buffer_size_buffer_index = !tier2ArgumentBuffers && stage == MetalShaderStage::Vertex
        ? kMetalDirectVertexBufferSizesIndex
        : kMetalDirectBufferSizesIndex;
    options.argument_buffers_tier = tier2ArgumentBuffers
        ? spirv_cross::CompilerMSL::Options::ArgumentBuffersTier::Tier2
        : spirv_cross::CompilerMSL::Options::ArgumentBuffersTier::Tier1;
    options.force_active_argument_buffer_resources = tier2ArgumentBuffers;
    // Positional padding is load-bearing: the GPU reads the argument
    // buffer through the generated struct, so member POSITION is the
    // memory offset. Padding keeps position == [[id(n)]] for bindings a
    // stage doesn't use, matching the contiguous slot ids assigned in
    // ComputeMetalArgumentBufferLayout.
    options.pad_argument_buffer_resources = tier2ArgumentBuffers;
    options.pad_fragment_output_components = true;
    options.texture_buffer_native = true;
    // The swizzle-buffer default (30) collides with the engine's push
    // constant index; swizzling is unused but keep the index clear.
    options.swizzle_buffer_index = 26;
    return options;
}

} // namespace

uint64_t ComputeTranslationHash(const std::vector<uint8_t>& spirv, MetalShaderStage stage,
                                const std::vector<const DescriptorSetLayoutDesc*>& setLayouts,
                                const SpecializationConstants* specialization, bool tier2ArgumentBuffers)
{
    uint64_t hash = Hashing::Fnv1a64(&kMslCacheVersion, sizeof(kMslCacheVersion), Hashing::kFnv1a64OffsetBasis);
    hash = Hashing::Fnv1a64(&tier2ArgumentBuffers, sizeof(tier2ArgumentBuffers), hash);
#if defined(GE_PLATFORM_IOS)
    constexpr uint32_t platform = 1;
#else
    constexpr uint32_t platform = 0;
#endif
    hash = Hashing::Fnv1a64(&platform, sizeof(platform), hash);
    hash = Hashing::Fnv1a64(spirv.data(), spirv.size(), hash);
    const uint32_t stageValue = static_cast<uint32_t>(stage);
    hash = Hashing::Fnv1a64(&stageValue, sizeof(stageValue), hash);
    if (!tier2ArgumentBuffers && stage == MetalShaderStage::Vertex)
    {
        constexpr uint32_t kDirectVertexLayoutVersion = 2;
        hash = Hashing::Fnv1a64(&kDirectVertexLayoutVersion, sizeof(kDirectVertexLayoutVersion), hash);
    }
    for (const DescriptorSetLayoutDesc* layout : setLayouts)
    {
        const uint32_t marker = layout != nullptr ? 1u : 0u;
        hash = Hashing::Fnv1a64(&marker, sizeof(marker), hash);
        if (layout == nullptr)
        {
            continue;
        }
        for (const DescriptorBinding& binding : layout->bindings)
        {
            const uint32_t fields[5] = {binding.binding, static_cast<uint32_t>(binding.type), binding.count,
                                        binding.shaderStages, binding.flags};
            hash = Hashing::Fnv1a64(fields, sizeof(fields), hash);
        }
    }
    if (specialization == nullptr)
        return hash;
    // The entries walk in ascending id order: the key does not depend on the order of insertion.
    for (const auto& [id, entry] : specialization->GetEntries())
    {
        hash = Hashing::Fnv1a64(&id, sizeof(id), hash);
        hash = Hashing::Fnv1a64(specialization->GetDataPtr() + entry.Offset, entry.Size, hash);
    }
    return hash;
}

uint64_t ComputeMetalLibraryOptionsHash(bool fastMath)
{
    const spirv_cross::CompilerMSL::Options options = MakeMslOptions();
    const uint32_t fields[] = {kMslCacheVersion,
                               static_cast<uint32_t>(options.platform),
                               options.msl_version,
                               options.argument_buffers ? 1u : 0u,
                               static_cast<uint32_t>(options.argument_buffers_tier),
                               options.force_active_argument_buffer_resources ? 1u : 0u,
                               options.pad_argument_buffer_resources ? 1u : 0u,
                               options.pad_fragment_output_components ? 1u : 0u,
                               options.texture_buffer_native ? 1u : 0u,
                               options.swizzle_buffer_index};
    uint64_t hash = Hashing::Fnv1a64(fields, sizeof(fields), Hashing::kFnv1a64OffsetBasis);
    uint32_t invariantStages = 0;
    for (const MetalShaderStage stage : {MetalShaderStage::Vertex, MetalShaderStage::Fragment,
                                         MetalShaderStage::Compute, MetalShaderStage::Mesh, MetalShaderStage::Object})
    {
        if (MetalPreservesRasterPosition(stage))
            invariantStages |= 1u << static_cast<uint32_t>(stage);
    }
    hash = Hashing::Fnv1a64(&invariantStages, sizeof(invariantStages), hash);
    for (const std::string& flag : MetalLibraryCompileFlags(fastMath, MetalShaderStage::Vertex))
        hash = Hashing::Fnv1a64(flag.c_str(), flag.size() + 1, hash);
    return hash;
}

std::vector<std::string> MetalLibraryCompileFlags(bool fastMath, MetalShaderStage stage)
{
#if defined(GE_PLATFORM_IOS)
    constexpr const char* kDeploymentFlag = "-mios-version-min=" GE_METAL_DEPLOYMENT_TARGET;
#else
    constexpr const char* kDeploymentFlag = "-mmacosx-version-min=" GE_METAL_DEPLOYMENT_TARGET;
#endif
    std::vector<std::string> flags{
        fastMath ? "-ffast-math" : "-fno-fast-math",
        std::format("-std=metal{}.{}", kMetalLanguageMajor, kMetalLanguageMinor),
        kDeploymentFlag,
    };
    if (MetalPreservesRasterPosition(stage))
        flags.emplace_back("-fpreserve-invariance");
    return flags;
}

// Depth reuse compares positions from separate raster pipelines.
MTL::CompileOptions* MakeMetalCompileOptions(MetalShaderStage stage)
{
    MTL::CompileOptions* options = MTL::CompileOptions::alloc()->init();
    // Fast math matches the Vulkan path (MoltenVK compiles its MSL with fast math) and GLSL without precise.
    options->setFastMathEnabled(MetalFastMathEnabled());
    options->setPreserveInvariance(MetalPreservesRasterPosition(stage));
    options->setLanguageVersion(static_cast<MTL::LanguageVersion>((kMetalLanguageMajor << 16) | kMetalLanguageMinor));
    return options;
}

bool MetalFastMathEnabled()
{
    // GE_METAL_PRECISE_MATH=1 turns fast math off when bisecting NaN/precision bugs.
    static const bool kPreciseMath = []() {
        const char* env = std::getenv("GE_METAL_PRECISE_MATH");
        return env != nullptr && env[0] != '0';
    }();
    return kShippedFastMath && !kPreciseMath;
}

namespace
{

bool MslCacheEnabled()
{
    static const bool kDisabled = Platform::EnvironmentSwitchEnabled("GE_METAL_NO_MSL_CACHE", false);
    return !kDisabled;
}

std::filesystem::path MslCachePath(uint64_t hash)
{
    static const std::filesystem::path kDir = []() {
        const char* home = std::getenv("HOME");
        std::filesystem::path dir = home != nullptr
                                        ? std::filesystem::path(home) / "Library/Caches/GameEngine/MetalMSL"
                                        : std::filesystem::path("/tmp/GameEngineMetalMSL");
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        return dir;
    }();
    char name[32];
    std::snprintf(name, sizeof(name), "%016llx.metal", static_cast<unsigned long long>(hash));
    return kDir / name;
}

bool TryLoadCachedMsl(const std::filesystem::path& path, MetalShaderTranslation& outResult)
{
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open())
    {
        return false;
    }
    std::string header;
    std::getline(file, header);
    uint32_t x = 0;
    uint32_t y = 0;
    uint32_t z = 0;
    if (std::sscanf(header.c_str(), "// GE-MSL local %u %u %u", &x, &y, &z) != 3)
    {
        return false;
    }
    std::ostringstream body;
    body << file.rdbuf();
    if (body.str().empty())
    {
        return false;
    }
    outResult.Msl = body.str();
    outResult.EntryPoint = "main0";
    outResult.LocalSizeX = x;
    outResult.LocalSizeY = y;
    outResult.LocalSizeZ = z;
    outResult.Success = true;
    return true;
}

void StoreCachedMsl(const std::filesystem::path& path, const MetalShaderTranslation& result)
{
    // Unique temp + rename keeps concurrent prewarm threads from ever
    // exposing a partially written file.
    std::filesystem::path tmp = path;
    tmp += "." + std::to_string(reinterpret_cast<uintptr_t>(&path));
    {
        std::ofstream file(tmp, std::ios::binary | std::ios::trunc);
        if (!file.is_open())
        {
            return;
        }
        file << "// GE-MSL local " << result.LocalSizeX << ' ' << result.LocalSizeY << ' ' << result.LocalSizeZ
             << '\n';
        file << result.Msl;
    }
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    if (ec)
    {
        std::filesystem::remove(tmp, ec);
    }
}

spv::ExecutionModel ToExecutionModel(MetalShaderStage stage)
{
    switch (stage)
    {
    case MetalShaderStage::Vertex:   return spv::ExecutionModelVertex;
    case MetalShaderStage::Fragment: return spv::ExecutionModelFragment;
    case MetalShaderStage::Compute:  return spv::ExecutionModelGLCompute;
    case MetalShaderStage::Mesh:     return spv::ExecutionModelMeshEXT;
    case MetalShaderStage::Object:   return spv::ExecutionModelTaskEXT;
    }
    return spv::ExecutionModelVertex;
}

void AddLayoutBindings(spirv_cross::CompilerMSL& compiler, spv::ExecutionModel model,
                       const std::vector<const DescriptorSetLayoutDesc*>& setLayouts, bool tier2ArgumentBuffers)
{
    std::vector<MetalArgumentBufferLayout> layouts;
    for (const auto* layout : setLayouts)
        layouts.push_back(layout ? ComputeMetalArgumentBufferLayout(*layout) : MetalArgumentBufferLayout{});
    if (!tier2ArgumentBuffers) layouts = ComputeMetalDirectBindings(layouts);
    for (uint32_t set = 0; set < setLayouts.size(); ++set)
    {
        if (setLayouts[set] == nullptr)
        {
            continue;
        }
        const MetalArgumentBufferLayout& layout = layouts[set];
        for (const MetalArgumentSlot& slot : layout.Slots)
        {
            spirv_cross::MSLResourceBinding binding{};
            binding.stage = model;
            binding.desc_set = set;
            binding.binding = slot.Binding;
            binding.count = slot.Count;
            // pad_argument_buffer_resources requires a base type so the
            // compiler knows which argument-table id(s) the binding occupies.
            switch (slot.Type)
            {
            case DescriptorType::UniformBuffer:
            case DescriptorType::StorageBuffer:
                binding.basetype = spirv_cross::SPIRType::Void;
                break;
            case DescriptorType::Texture:
            case DescriptorType::StorageImage:
                binding.basetype = spirv_cross::SPIRType::Image;
                break;
            case DescriptorType::Sampler:
                binding.basetype = spirv_cross::SPIRType::Sampler;
                break;
            case DescriptorType::CombinedImageSampler:
                binding.basetype = spirv_cross::SPIRType::SampledImage;
                break;
            case DescriptorType::AccelerationStructure:
                // Void, not SPIRType::AccelerationStructure: the padding pass
                // rejects that base type outright ("Unexpected argument buffer
                // resource base type"), and get_metal_resource_index routes
                // everything that is not an image or a sampler through
                // msl_buffer regardless. The emitted member is still a real
                // raytracing::acceleration_structure at the requested id.
                binding.basetype = spirv_cross::SPIRType::Void;
                break;
            }
            const uint32_t bufferIndex = !tier2ArgumentBuffers && model == spv::ExecutionModelVertex
                ? slot.DirectVertexBufferId
                : slot.BufferId;
            if (bufferIndex != MetalArgumentSlot::kUnused)
            {
                binding.msl_buffer = bufferIndex;
            }
            if (slot.AccelerationStructureId != MetalArgumentSlot::kUnused)
            {
                binding.msl_buffer = slot.AccelerationStructureId;
            }
            if (slot.TextureId != MetalArgumentSlot::kUnused)
            {
                binding.msl_texture = slot.TextureId;
            }
            if (slot.SamplerId != MetalArgumentSlot::kUnused)
            {
                binding.msl_sampler = slot.SamplerId;
            }
            compiler.add_msl_resource_binding(binding);
        }

        // Shaders using runtime-array .length() make SPIRV-Cross emit a
        // buffer-size-constants member inside the set's argument buffer.
        // Without an explicit id it lands on id(0) and overlaps the first
        // resource (emitted as an invalid reinterpret_cast). Reserve the slot
        // right after the layout's resources; CreateDescriptorSet stores there
        // the address of the sizes it keeps after the set's table.
        if (!tier2ArgumentBuffers) continue;
        spirv_cross::MSLResourceBinding sizeBinding{};
        sizeBinding.stage = model;
        sizeBinding.basetype = spirv_cross::SPIRType::Void;
        sizeBinding.desc_set = set;
        sizeBinding.binding = spirv_cross::kBufferSizeBufferBinding;
        sizeBinding.count = 1;
        sizeBinding.msl_buffer = layout.SizeConstantsSlot;
        compiler.add_msl_resource_binding(sizeBinding);
    }

    // Push constants -> reserved buffer index outside the argument buffer range.
    spirv_cross::MSLResourceBinding pushConstants{};
    pushConstants.stage = model;
    pushConstants.basetype = spirv_cross::SPIRType::Void;
    pushConstants.desc_set = spirv_cross::kPushConstDescSet;
    pushConstants.binding = spirv_cross::kPushConstBinding;
    pushConstants.count = 1;
    pushConstants.msl_buffer = kMetalPushConstantBufferIndex;
    compiler.add_msl_resource_binding(pushConstants);
}

// Decorate gl_Position as invariant so separately compiled pipelines (depth
// prepass vs forward color) rasterize bit-identical depth. Metal gives that
// only for a [[position, invariant]] output compiled with preserveInvariance.
void ForceInvariantPosition(spirv_cross::CompilerMSL& compiler)
{
    for (spirv_cross::VariableID variableId : compiler.get_active_interface_variables())
    {
        // Plain `out vec4 gl_Position`-style output.
        if (compiler.has_decoration(variableId, spv::DecorationBuiltIn) &&
            compiler.get_decoration(variableId, spv::DecorationBuiltIn) == spv::BuiltInPosition)
        {
            compiler.set_decoration(variableId, spv::DecorationInvariant);
            continue;
        }
        // gl_PerVertex block: position is a struct member.
        const spirv_cross::SPIRType& type = compiler.get_type_from_variable(variableId);
        if (type.basetype != spirv_cross::SPIRType::Struct)
        {
            continue;
        }
        for (uint32_t member = 0; member < type.member_types.size(); ++member)
        {
            if (compiler.has_member_decoration(type.self, member, spv::DecorationBuiltIn) &&
                compiler.get_member_decoration(type.self, member, spv::DecorationBuiltIn) == spv::BuiltInPosition)
            {
                compiler.set_member_decoration(type.self, member, spv::DecorationInvariant);
            }
        }
    }
}

// Bakes the engine's specialization-constant values into the module and emits every
// specialization constant as a plain MSL constant, not a function constant. The offline
// pipeline compiler (metal-tt) refuses a function constant without a value. Each value
// set gives distinct MSL, which the translation key already includes.
void ApplySpecializationConstants(spirv_cross::CompilerMSL& compiler, const SpecializationConstants* specialization)
{
    for (const spirv_cross::SpecializationConstant& sc : compiler.get_specialization_constants())
    {
        compiler.unset_decoration(sc.id, spv::DecorationSpecId);
        if (specialization == nullptr)
            continue;
        const auto entry = specialization->GetEntries().find(sc.constant_id);
        if (entry == specialization->GetEntries().end() || entry->second.Size > 8)
            continue;
        uint64_t raw = 0;
        std::memcpy(&raw, specialization->GetDataPtr() + entry->second.Offset, entry->second.Size);
        auto& constant = compiler.get_constant(sc.id);
        if (entry->second.Size == 8)
            constant.m.c[0].r[0].u64 = raw;
        else
            constant.m.c[0].r[0].u32 = static_cast<uint32_t>(raw);
    }
}

bool LayoutNamesBinding(const std::vector<const DescriptorSetLayoutDesc*>& setLayouts, uint32_t set, uint32_t binding)
{
    if (set >= setLayouts.size() || setLayouts[set] == nullptr)
    {
        return false;
    }
    return std::ranges::any_of(setLayouts[set]->bindings,
                               [binding](const DescriptorBinding& named) { return named.binding == binding; });
}

// Vulkan's rule: a layout must name every resource that the stage uses. An unused resource that no
// layout names leaves its set, so force_active_argument_buffer_resources keeps it out of the argument
// buffer. Returns an error that names the first used resource that no layout names, or an empty string.
std::string LeaveOutUnnamedResources(spirv_cross::CompilerMSL& compiler,
                                     const std::vector<const DescriptorSetLayoutDesc*>& setLayouts)
{
    const std::unordered_set<spirv_cross::VariableID> used = compiler.get_active_interface_variables();
    const spirv_cross::ShaderResources resources = compiler.get_shader_resources();
    for (const auto* list : {&resources.uniform_buffers, &resources.storage_buffers, &resources.sampled_images,
                             &resources.separate_images, &resources.separate_samplers, &resources.storage_images,
                             &resources.acceleration_structures})
    {
        for (const spirv_cross::Resource& resource : *list)
        {
            if (!compiler.has_decoration(resource.id, spv::DecorationDescriptorSet))
            {
                continue;
            }
            const uint32_t set = compiler.get_decoration(resource.id, spv::DecorationDescriptorSet);
            const uint32_t binding = compiler.get_decoration(resource.id, spv::DecorationBinding);
            if (LayoutNamesBinding(setLayouts, set, binding))
            {
                continue;
            }
            if (used.contains(resource.id))
            {
                const std::string& name = compiler.get_name(resource.id);
                return std::format("set {} binding {} ({}) is used by the shader, but the pipeline layout does not "
                                   "name it: add the binding to the layout of set {}",
                                   set, binding, name.empty() ? resource.name : name, set);
            }
            compiler.unset_decoration(resource.id, spv::DecorationDescriptorSet);
        }
    }
    return {};
}

} // namespace

MetalShaderTranslation TranslateSpirvToMsl(const std::vector<uint8_t>& spirv,
                                           MetalShaderStage stage,
                                           const std::vector<const DescriptorSetLayoutDesc*>& setLayouts,
                                           const SpecializationConstants* specialization, bool tier2ArgumentBuffers)
{
    MetalShaderTranslation result{};
    if (spirv.size() < 4 || (spirv.size() % 4) != 0)
    {
        result.Error = "SPIR-V blob has invalid size";
        return result;
    }

    std::filesystem::path cachePath;
    if (MslCacheEnabled())
    {
        cachePath = MslCachePath(ComputeTranslationHash(spirv, stage, setLayouts, specialization, tier2ArgumentBuffers));
        if (TryLoadCachedMsl(cachePath, result))
        {
            return result;
        }
    }

    try
    {
        std::vector<uint32_t> words(spirv.size() / 4);
        std::memcpy(words.data(), spirv.data(), spirv.size());

        spirv_cross::CompilerMSL compiler(std::move(words));

        const spv::ExecutionModel model = ToExecutionModel(stage);
        const std::string spirvEntryName(compiler.get_entry_points_and_stages()[0].name);
        compiler.set_entry_point(spirvEntryName, model);

        compiler.set_msl_options(MakeMslOptions(tier2ArgumentBuffers, stage));

        AddLayoutBindings(compiler, model, setLayouts, tier2ArgumentBuffers);
        result.Error = LeaveOutUnnamedResources(compiler, setLayouts);
        if (!result.Error.empty())
        {
            return result;
        }
        ApplySpecializationConstants(compiler, specialization);
        if (stage == MetalShaderStage::Vertex)
        {
            ForceInvariantPosition(compiler);
        }
        if (stage == MetalShaderStage::Mesh || stage == MetalShaderStage::Object)
        {
            // glslang emits the mesh workgroup size as LocalSizeId (constant-id
            // form). SPIRV-Cross emits gl_WorkGroupSize = uint3(0,0,0) for that
            // form, and the generated vertex/primitive emit loops advance by
            // `gl_WorkGroupSize.x*y*z == 0` — an infinite loop that hangs the GPU.
            // Resolve the id constants to literals and re-state them as a plain
            // LocalSize so gl_WorkGroupSize is correct.
            uint32_t wx = 1, wy = 1, wz = 1;
            const spirv_cross::Bitset& modes = compiler.get_execution_mode_bitset();
            if (modes.get(spv::ExecutionModeLocalSizeId))
            {
                wx = compiler.evaluate_constant_u32(
                    compiler.get_execution_mode_argument(spv::ExecutionModeLocalSizeId, 0));
                wy = compiler.evaluate_constant_u32(
                    compiler.get_execution_mode_argument(spv::ExecutionModeLocalSizeId, 1));
                wz = compiler.evaluate_constant_u32(
                    compiler.get_execution_mode_argument(spv::ExecutionModeLocalSizeId, 2));
                compiler.unset_execution_mode(spv::ExecutionModeLocalSizeId);
            }
            else if (modes.get(spv::ExecutionModeLocalSize))
            {
                wx = compiler.get_execution_mode_argument(spv::ExecutionModeLocalSize, 0);
                wy = compiler.get_execution_mode_argument(spv::ExecutionModeLocalSize, 1);
                wz = compiler.get_execution_mode_argument(spv::ExecutionModeLocalSize, 2);
            }
            compiler.set_execution_mode(spv::ExecutionModeLocalSize, wx == 0 ? 1 : wx,
                                        wy == 0 ? 1 : wy, wz == 0 ? 1 : wz);
        }

        result.Msl = compiler.compile();
        result.EntryPoint = "main0";

        if (stage == MetalShaderStage::Compute || stage == MetalShaderStage::Mesh ||
            stage == MetalShaderStage::Object)
        {
            // The MSL output renames the entry to main0, but the internal
            // entry-point registry keeps the SPIR-V name. Mesh/object stages
            // carry a local workgroup size too (threads per mesh threadgroup).
            const auto& entry = compiler.get_entry_point(spirvEntryName, model);
            result.LocalSizeX = entry.workgroup_size.x;
            result.LocalSizeY = entry.workgroup_size.y;
            result.LocalSizeZ = entry.workgroup_size.z;
        }
        result.Success = true;
    }
    catch (const std::exception& e)
    {
        result.Error = e.what();
    }
    if (result.Success && !cachePath.empty())
    {
        StoreCachedMsl(cachePath, result);
    }
    return result;
}

bool SpirvFragmentMayReadTextures(const std::vector<uint8_t>& spirv)
{
    if (spirv.size() < 5 * sizeof(uint32_t) || spirv.size() % sizeof(uint32_t) != 0)
        return true;

    std::vector<uint32_t> words(spirv.size() / sizeof(uint32_t));
    std::memcpy(words.data(), spirv.data(), spirv.size());
    try
    {
        spirv_cross::Compiler compiler(std::move(words));
        const auto entries = compiler.get_entry_points_and_stages();
        if (entries.empty())
            return true;
        compiler.set_entry_point(entries.front().name, spv::ExecutionModelFragment);
        const auto resources = compiler.get_shader_resources(compiler.get_active_interface_variables());
        return !resources.sampled_images.empty() || !resources.separate_images.empty() ||
               !resources.storage_images.empty() || !resources.subpass_inputs.empty();
    }
    catch (const std::exception&)
    {
        return true;
    }
}

bool SpirvUsesDeviceAddresses(const std::vector<uint8_t>& spirv)
{
    const std::optional<std::vector<uint32_t>> words = ReadSpirvWords(spirv);
    return words.has_value() && SpirvDeclaresCapability(*words, spv::CapabilityPhysicalStorageBufferAddresses);
}

#ifndef NDEBUG
void AppendWrittenStorageBindings(const std::vector<uint8_t>& spirv, std::vector<MetalWrittenBinding>& written)
{
    if (spirv.size() < 4 || spirv.size() % 4 != 0)
    {
        return;
    }
    std::vector<uint32_t> words(spirv.size() / 4);
    std::memcpy(words.data(), spirv.data(), spirv.size());
    try
    {
        const spirv_cross::Compiler compiler(std::move(words));
        const spirv_cross::ShaderResources resources =
            compiler.get_shader_resources(compiler.get_active_interface_variables());
        // GLSL `readonly buffer` decorates either the variable or every member of the block.
        for (const spirv_cross::Resource& buffer : resources.storage_buffers)
        {
            if (!compiler.has_decoration(buffer.id, spv::DecorationNonWritable) &&
                !compiler.get_buffer_block_flags(buffer.id).get(spv::DecorationNonWritable))
            {
                written.push_back({compiler.get_decoration(buffer.id, spv::DecorationDescriptorSet),
                                   compiler.get_decoration(buffer.id, spv::DecorationBinding)});
            }
        }
        for (const spirv_cross::Resource& image : resources.storage_images)
        {
            if (!compiler.has_decoration(image.id, spv::DecorationNonWritable))
            {
                written.push_back({compiler.get_decoration(image.id, spv::DecorationDescriptorSet),
                                   compiler.get_decoration(image.id, spv::DecorationBinding)});
            }
        }
    }
    catch (const std::exception&)
    {
        // The translation of the same module reports the parse error.
    }
}
#endif

} // namespace GameEngine::Rendering
