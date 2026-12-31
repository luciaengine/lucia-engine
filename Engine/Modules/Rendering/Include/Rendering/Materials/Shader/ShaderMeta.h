#pragma once

#include "Rendering/Core/DescriptorType.h"
#include "Rendering/Materials/Shader/ShaderPropertyTable.h"
#include "Types/StringId.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace GameEngine { namespace Rendering {

// Forward declarations
struct TypeDesc;
struct Member;
enum class DescriptorType;

// Type system
enum class TypeKind : uint32_t { Scalar = 0, Vector = 1, Matrix = 2, Struct = 3 };
enum class BaseType : uint32_t { Unknown = 0, Float = 1, Int = 2, UInt = 3, Bool = 4 };

// The dimension recorded for a runtime (unsized) array.
inline constexpr uint32_t kRuntimeArrayDim = 0;

struct TypeDesc {
    TypeKind Kind = TypeKind::Scalar;
    BaseType Base = BaseType::Unknown;
    uint32_t Rows = 1;     // for matrices
    uint32_t Cols = 1;     // for matrices
    uint32_t VecSize = 1;  // for vectors
    std::vector<uint32_t> ArrayDims; // outer to inner, e.g. [4] or [3,2]; kRuntimeArrayDim for `[]`
    std::vector<Member> StructMembers; // if Kind == Struct
};

struct Member {
    std::string Name;
    TypeDesc Type;
    uint32_t Offset = 0;
    // Bytes the member occupies in its block. For a runtime array this is one
    // element's unpadded size, not the row stride — index rows by ArrayStride.
    uint32_t Size = 0;
    // std140/std430 element stride of an array member, sized or runtime. For a
    // nested array it is the innermost dimension's stride (a sized one's Size is
    // product(ArrayDims) * ArrayStride), not the outer row stride.
    std::optional<uint32_t> ArrayStride;
    std::optional<uint32_t> MatrixStride; // std140/std430
    bool RowMajor = false;
};

struct BlockLayout {
    uint32_t Size = 0;
    std::vector<Member> Members;
};

struct PushConstantRangeMeta {
    uint32_t Id = 0;         // stable id assigned during merge; usable for by-id access
    std::string Name;
    uint32_t Size = 0;
    uint32_t StagesMask = 0;
    BlockLayout Block;
};

// ShaderMeta binding type encoding (set by SPIR-V reflection).
namespace ShaderMetaBindingType
{
    static constexpr uint32_t kUniformBuffer        = 0;
    static constexpr uint32_t kStorageBuffer        = 1;
    static constexpr uint32_t kSampler              = 2;
    static constexpr uint32_t kSampledImage         = 3;
    static constexpr uint32_t kStorageImage         = 4;
    static constexpr uint32_t kCombinedImageSampler = 5;
    static constexpr uint32_t kAccelerationStructure = 6;
}

/// Maps reflection binding types to device descriptor types.
/// Unknown raw values resolve to UniformBuffer.
inline DescriptorType MapShaderMetaBindingType(uint32_t rawType)
{
    switch (rawType)
    {
        case ShaderMetaBindingType::kUniformBuffer:         return DescriptorType::UniformBuffer;
        case ShaderMetaBindingType::kStorageBuffer:         return DescriptorType::StorageBuffer;
        case ShaderMetaBindingType::kSampler:               return DescriptorType::Sampler;
        case ShaderMetaBindingType::kSampledImage:          return DescriptorType::Texture;
        case ShaderMetaBindingType::kStorageImage:          return DescriptorType::StorageImage;
        case ShaderMetaBindingType::kCombinedImageSampler:  return DescriptorType::CombinedImageSampler;
        case ShaderMetaBindingType::kAccelerationStructure: return DescriptorType::AccelerationStructure;
        default: return DescriptorType::UniformBuffer;
    }
}

// ShaderMeta stage-mask encoding (DescriptorBindingMeta::StagesMask and PushConstantRangeMeta::StagesMask,
// set by SPIR-V reflection): one backend-neutral bit per stage. MaterialBuilder maps it to the backend's
// stage flags.
namespace ShaderMetaStage
{
    static constexpr uint32_t kVertex                 = 1u << 0;
    static constexpr uint32_t kFragment               = 1u << 1;
    static constexpr uint32_t kCompute                = 1u << 2;
    static constexpr uint32_t kGeometry               = 1u << 3;
    static constexpr uint32_t kMesh                   = 1u << 4;
    static constexpr uint32_t kTessellationControl    = 1u << 5;
    static constexpr uint32_t kTessellationEvaluation = 1u << 6;
    static constexpr uint32_t kTask                   = 1u << 7;
}

struct DescriptorBindingMeta {
    uint32_t Binding = 0;
    std::string Name;
    // HashStringId(Name), populated by FinalizeSetLayout. Binding resolution
    // keys on this on the per-batch hot path so the string is hashed once at
    // meta load, not once per binding per draw. Read via ResolvedNameId() —
    // hand-synthesized metas that skip FinalizeSetLayout leave it 0 and fall
    // back to hashing Name.
    StringId NameId = 0;
    uint32_t Type = 0;     // ShaderMetaBindingType constant
    uint32_t Count = 1;    // array size
    uint32_t StagesMask = 0;
    std::optional<BlockLayout> Block; // for UBO/SSBO
    // SSBO declared read-only in the shader (SPIR-V NonWritable) — WebGPU
    // layouts must state ReadOnlyStorage to match the shader module.
    bool ReadOnly = false;
    // Dim keeps the historical convention (1/2/3; cube reported as 2 with
    // Cube=true). Format is the engine TextureFormat of a storage image's
    // declared texel format (0 = none declared) — WebGPU layouts require it.
    // Depth: the SPIR-V OpTypeImage depth operand. A shadow sampler translates
    // to WGSL as texture_depth_* + sampler_comparison, and a WebGPU bind group
    // layout that claims a filterable float texture instead rejects the bind.
    // Filtered: the module reaches this binding through an OpImageSample*/
    // OpImageGather — WebGPU's static-usage validation then requires the
    // layout to say Float (filterable). texelFetch-only bindings stay
    // unfiltered, which also keeps them bindable to non-filterable formats.
    struct ImageInfo { uint32_t Dim = 2; bool Arrayed = false; bool Multisample = false;
                       bool Cube = false; bool Depth = false; bool Filtered = false;
                       uint32_t Format = 0; bool UnsignedInteger = false;
                       bool operator==(const ImageInfo&) const = default; };
    std::optional<ImageInfo> Image; // for image/sampler types

    StringId ResolvedNameId() const
    {
        return NameId != 0 ? NameId : HashStringId(Name);
    }
};

/// 128-bit Bloom helpers over StringId to quickly rule out DrawBindings collisions per set plan.
inline void AddNameToPlanBloom(StringId nameId, uint64_t& lo, uint64_t& hi) noexcept
{
    lo |= uint64_t{1} << (nameId & 63u);
    hi |= uint64_t{1} << ((nameId >> 6u) & 63u);
}

inline bool PlanBloomMightContain(StringId nameId, uint64_t lo, uint64_t hi) noexcept
{
    return (lo & (uint64_t{1} << (nameId & 63u))) != 0 &&
           (hi & (uint64_t{1} << ((nameId >> 6u) & 63u))) != 0;
}

/// Binding metadata published through shared ownership of a const plan.
/// Build before sharing with render workers; create a new plan when reflection changes.
/// Descriptor caches retain plan ownership while descriptors are live.
struct DescriptorBindingPlan
{
    enum class Source { Named, BindlessTextures, MaterialTextures };
    enum class ImageDefault { Named2D, ColorArray, ColorCube, Depth2D, DepthArray, Unavailable };
    /// Selects an image fallback shape; unsupported shapes have no fallback.
    static ImageDefault DefaultFor(const std::optional<DescriptorBindingMeta::ImageInfo>& image)
    {
        if (!image)
            return ImageDefault::Named2D;
        if (image->Dim != 2 || image->Multisample || image->UnsignedInteger)
            return ImageDefault::Unavailable;
        if (image->Cube)
            return image->Depth || image->Arrayed ? ImageDefault::Unavailable : ImageDefault::ColorCube;
        if (image->Depth)
            return image->Arrayed ? ImageDefault::DepthArray : ImageDefault::Depth2D;
        return image->Arrayed ? ImageDefault::ColorArray : ImageDefault::Named2D;
    }
    struct Slot
    {
        std::string Name;
        StringId NameId;
        DescriptorType Type;
        uint32_t Binding;
        uint32_t Count;
        uint32_t StagesMask;
        bool ReadOnly;
        std::optional<DescriptorBindingMeta::ImageInfo> Image;
        ImageDefault Fallback;
        bool operator==(const Slot& other) const
        {
            return Binding == other.Binding && Type == other.Type && NameId == other.NameId &&
                   Count == other.Count && StagesMask == other.StagesMask && ReadOnly == other.ReadOnly &&
                   Fallback == other.Fallback && Image == other.Image && Name == other.Name;
        }
    };

    Source SetSource = Source::Named;
    std::vector<Slot> Slots;

    // Derived immutable metadata populated by BuildDescriptorBindingPlan (excluded from structural equality
    // except ContentHash fast-reject).
    uint64_t PlanId = 0;
    uint64_t ContentHash = 0;
    uint64_t BufferNameBloomLo = 0;
    uint64_t BufferNameBloomHi = 0;
    uint64_t TextureNameBloomLo = 0;
    uint64_t TextureNameBloomHi = 0;
    bool MayUseMaterialSampler = false;

    bool operator==(const DescriptorBindingPlan& other) const
    {
        if (ContentHash != 0 && other.ContentHash != 0 && ContentHash != other.ContentHash)
            return false;
        return SetSource == other.SetSource && Slots == other.Slots;
    }
};

struct DescriptorSetMeta {
    uint32_t Set = 0;
    std::vector<DescriptorBindingMeta> Bindings;

    // Derived fields are rebuilt after merge or deserialization. Hand-built
    // reflection can omit them; callers compile a temporary plan on demand.
    uint64_t BuiltLayoutHash = 0;
    std::shared_ptr<const DescriptorBindingPlan> BindingPlan{};
};

// Structural digest for descriptor cache lookup. Provider names, image shape,
// storage access and resolved writes are compared separately on a hit.
inline uint64_t ComputeDescriptorSetLayoutHash(const DescriptorSetMeta& sm) noexcept
{
    uint64_t h = 1469598103934665603ull;  // FNV-1a offset basis
    const auto mix = [&](uint64_t x) noexcept { h ^= x; h *= 1099511628211ull; };
    mix(sm.Bindings.size());
    for (const auto& b : sm.Bindings)
    {
        mix(uint64_t(b.Binding));
        mix(uint64_t(b.Type));
        mix(uint64_t(b.Count));
        mix(uint64_t(b.StagesMask));
    }
    // Distinguish "empty / not-yet-built" (hash of zero bindings) from a
    // deliberately-empty layout. We never produce raw zero on a real meta
    // because the FNV mixing of size=0 yields a nonzero seed.
    return h != 0 ? h : 1ull;
}

/// Builds an immutable plan from a stable reflection snapshot.
/// The caller protects snapshot access and rebuilds the plan when bindings change.
inline std::shared_ptr<const DescriptorBindingPlan> BuildDescriptorBindingPlan(const DescriptorSetMeta& setMeta)
{
    static std::atomic<uint64_t> nextPlanId{1};
    auto plan = std::make_shared<DescriptorBindingPlan>();
    plan->PlanId = nextPlanId.fetch_add(1, std::memory_order_relaxed);
    plan->Slots.reserve(setMeta.Bindings.size());

    uint64_t h = 14695981039346656037ull;
    const auto mix = [&](uint64_t x) noexcept { h ^= x; h *= 1099511628211ull; };

    for (const auto& binding : setMeta.Bindings)
    {
        const DescriptorType type = MapShaderMetaBindingType(binding.Type);
        const StringId nameId = binding.ResolvedNameId();
        const DescriptorBindingPlan::ImageDefault fallback = DescriptorBindingPlan::DefaultFor(binding.Image);
        plan->Slots.push_back({binding.Name, nameId, type, binding.Binding, binding.Count,
                              binding.StagesMask, binding.ReadOnly, binding.Image, fallback});

        if (type == DescriptorType::UniformBuffer || type == DescriptorType::StorageBuffer)
        {
            AddNameToPlanBloom(nameId, plan->BufferNameBloomLo, plan->BufferNameBloomHi);
        }
        else if (type == DescriptorType::Texture || type == DescriptorType::CombinedImageSampler ||
                 type == DescriptorType::Sampler)
        {
            AddNameToPlanBloom(nameId, plan->TextureNameBloomLo, plan->TextureNameBloomHi);
            plan->MayUseMaterialSampler = true;
        }

        if (binding.Binding == 0 && (type == DescriptorType::Texture || type == DescriptorType::CombinedImageSampler))
        {
            if (binding.Name == "ge_BindlessTextures")
                plan->SetSource = DescriptorBindingPlan::Source::BindlessTextures;
            else if (binding.Name == "ge_MaterialTextures0")
                plan->SetSource = DescriptorBindingPlan::Source::MaterialTextures;
        }

        mix(nameId);
        mix(static_cast<uint64_t>(type));
        mix(static_cast<uint64_t>(binding.Binding));
        mix(static_cast<uint64_t>(binding.Count));
        mix(static_cast<uint64_t>(binding.StagesMask));
        mix(static_cast<uint64_t>(binding.ReadOnly));
        mix(static_cast<uint64_t>(fallback));
        if (binding.Image)
        {
            mix(1ull);
            mix(static_cast<uint64_t>(binding.Image->Dim));
            mix(static_cast<uint64_t>(binding.Image->Arrayed));
            mix(static_cast<uint64_t>(binding.Image->Multisample));
            mix(static_cast<uint64_t>(binding.Image->Cube));
            mix(static_cast<uint64_t>(binding.Image->Depth));
            mix(static_cast<uint64_t>(binding.Image->Filtered));
            mix(static_cast<uint64_t>(binding.Image->Format));
            mix(static_cast<uint64_t>(binding.Image->UnsignedInteger));
        }
        else
        {
            mix(0ull);
        }
    }
    mix(static_cast<uint64_t>(plan->SetSource));
    plan->ContentHash = h != 0 ? h : 1ull;
    return plan;
}

/// Rebuilds derived binding data after reflection merge or decode.
/// Requires exclusive access; finalize each changed snapshot before publication.
inline void FinalizeSetLayout(DescriptorSetMeta& setMeta)
{
    setMeta.BuiltLayoutHash = ComputeDescriptorSetLayoutHash(setMeta);
    for (auto& binding : setMeta.Bindings)
        binding.NameId = HashStringId(binding.Name);
    setMeta.BindingPlan = BuildDescriptorBindingPlan(setMeta);
}

struct StageIO {
    uint32_t Location = 0;
    // First 32-bit component of the location this variable occupies (SPIR-V
    // `Component` decoration). Several narrow variables may share one location
    // as long as their component spans are disjoint, so location alone does not
    // identify an interface slot.
    uint32_t Component = 0;
    std::string Name;
    TypeDesc Type;
    std::optional<std::string> Builtin; // if a builtin variable
};

struct StageMeta {
    std::vector<StageIO> Inputs;
    std::vector<StageIO> Outputs;
    struct LocalSize { uint32_t X=1, Y=1, Z=1; };
    std::optional<LocalSize> ComputeLocalSize;
    std::optional<LocalSize> MeshLocalSize;
    std::string EntryPoint = "main";
};

struct SpecConstantMeta {
    uint32_t Id = 0;
    std::string Name;
    TypeDesc Type;
    std::optional<std::string> DefaultValue; // textual repr
};

// Generated only by the shader compiler for a verified stock mask. Older
// packages load normally and omit it.
inline constexpr char kStockMaskCoverageDefine[] = "GE_STOCK_MASK_COVERAGE_V2";

struct ShaderMeta {
    uint32_t Version = 1;
    std::unordered_map<std::string, std::string> EntryPoints; // stage -> name
    std::vector<PushConstantRangeMeta> PushConstants;
    std::vector<DescriptorSetMeta> Sets;
    std::unordered_map<std::string, StageMeta> Stages; // "vs","fs","cs","ms","gs"
    std::vector<SpecConstantMeta> SpecConstants;
    std::vector<std::string> Requirements; // features/extensions implied
    std::vector<std::string> RequiredDefines; // variant defines
    // The program's `// @property` declarations with their packed lanes — what
    // the composed GE_Props block reads. Empty for a program that composes no
    // declared surface (compute, post-process, packaged shaders).
    std::vector<ShaderProperty> DeclaredProperties;
};

// The index and the reflected type of the set 0 binding that has this name. False when set 0
// does not declare it.
inline bool TryGetSet0BindingByName(const ShaderMeta& meta, std::string_view name, uint32_t& outBinding,
                                    DescriptorType& outType)
{
    for (const DescriptorSetMeta& set : meta.Sets)
    {
        if (set.Set != 0)
            continue;
        for (const DescriptorBindingMeta& binding : set.Bindings)
        {
            if (binding.Name == name)
            {
                outBinding = binding.Binding;
                outType = MapShaderMetaBindingType(binding.Type);
                return true;
            }
        }
        return false;
    }
    return false;
}

}} // namespace GameEngine::Rendering
