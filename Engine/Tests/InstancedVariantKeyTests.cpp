// Unit tests for PipelineVariantCache::InstancedVariantKey and SharedDepthPipelineKey equality, ordering, and hashing.

#include "Engine/Rendering/MaterialBinder.h"
#include "Engine/Rendering/PassBindingContext.h"
#include "Engine/Rendering/PipelineVariantCache.h"
#include "Engine/Rendering/RenderServices.h"
#include "Rendering/Core/CommandList.h"
#include "TestDeviceHelper.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <algorithm>
#include <array>
#include <compare>
#include <concepts>
#include <cstdint>
#include <functional>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

#include <gtest/gtest.h>

namespace GameEngine::Engine::Renderer
{
struct PipelineVariantCacheTestAccess
{
    using SharedDepthKey = PipelineVariantCache::SharedDepthPipelineKey;
    using SharedDepthKeyHash = PipelineVariantCache::SharedDepthPipelineKeyHash;
    static SharedDepthKey CanonicalizeSharedDepthKey(SharedDepthKey key, bool dynamicRasterState,
                                                     bool dynamicDepthClamp) noexcept
    {
        return PipelineVariantCache::CanonicalizeSharedDepthKey(key, dynamicRasterState, dynamicDepthClamp);
    }
};
} // namespace GameEngine::Engine::Renderer

namespace
{

using GameEngine::FastHashMap;
using GameEngine::FlatMap;
using GameEngine::Engine::Renderer::ColorDepthTest;
using GameEngine::Engine::Renderer::Material;
using GameEngine::Engine::Renderer::PipelineVariantCache;
namespace CullModeFlagBits = GameEngine::Rendering::CullModeFlagBits;
using GameEngine::Rendering::FrontFace;
using GameEngine::Rendering::MaterialKeyword;
using GameEngine::Rendering::PrimitiveTopology;
using GameEngine::Rendering::VertexAttributeFlags;

using Key = PipelineVariantCache::InstancedVariantKey;
using KeyHash = PipelineVariantCache::InstancedVariantKeyHash;

static_assert(std::is_aggregate_v<Key>);
static_assert(std::is_trivially_copyable_v<Key>);
static_assert(std::three_way_comparable<Key, std::strong_ordering>);
static_assert(std::strict_weak_order<std::less<Key>, const Key&, const Key&>);
static_assert(sizeof(void*) != 8 || sizeof(Key) == 48);

struct KeyFieldMutation
{
    std::string_view FieldName;
    Key Variant;
};

struct MaterialAddressPair
{
    std::array<uint64_t, 2> Storage{};

    const Material* First() const noexcept
    {
        return reinterpret_cast<const Material*>(&Storage[0]);
    }

    const Material* Second() const noexcept
    {
        return reinterpret_cast<const Material*>(&Storage[1]);
    }
};

Key MakeBaseKey(const Material* material) noexcept
{
    return Key{
        material,
        VertexAttributeFlags::HasPosition,
        1u,
        MaterialKeyword::Instanced,
        PrimitiveTopology::TriangleList,
        CullModeFlagBits::Back,
        FrontFace::CounterClockwise,
        false,
        false,
        ColorDepthTest::Material,
    };
}

std::array<KeyFieldMutation, 10> MakeSingleFieldMutations(const Key& baseKey, const Material* otherMaterial) noexcept
{
    Key differentMaterial = baseKey;
    differentMaterial.material = otherMaterial;

    Key differentVertexFlags = baseKey;
    differentVertexFlags.VertexFlags = VertexAttributeFlags::StandardMesh;

    Key differentSampleCount = baseKey;
    differentSampleCount.SampleCount = 4u;

    Key differentPassKeywords = baseKey;
    differentPassKeywords.PassKeywords = MaterialKeyword::Instanced | MaterialKeyword::Shadows;

    Key differentTopology = baseKey;
    differentTopology.Topology = PrimitiveTopology::TriangleStrip;

    Key differentCullMode = baseKey;
    differentCullMode.CullMode = CullModeFlagBits::None;

    Key differentWinding = baseKey;
    differentWinding.Winding = FrontFace::Clockwise;

    Key differentDepthBias = baseKey;
    differentDepthBias.DepthBiasEnable = true;

    Key differentDepthClamp = baseKey;
    differentDepthClamp.DepthClampEnable = true;

    Key differentDepthTest = baseKey;
    differentDepthTest.DepthTest = ColorDepthTest::EqualToPrepass;

    return {{
        {"material", differentMaterial},
        {"VertexFlags", differentVertexFlags},
        {"SampleCount", differentSampleCount},
        {"PassKeywords", differentPassKeywords},
        {"Topology", differentTopology},
        {"CullMode", differentCullMode},
        {"Winding", differentWinding},
        {"DepthBiasEnable", differentDepthBias},
        {"DepthClampEnable", differentDepthClamp},
        {"DepthTest", differentDepthTest},
    }};
}

TEST(InstancedVariantKeyTest, EveryFieldSeparatesEqualityOrderAndHash)
{
    const MaterialAddressPair materials{};
    const Key baseKey = MakeBaseKey(materials.First());
    const std::array<KeyFieldMutation, 10> mutations = MakeSingleFieldMutations(baseKey, materials.Second());
    const KeyHash hasher{};
    const std::less<Key> lessThan{};
    const size_t baseHash = hasher(baseKey);

    for (const KeyFieldMutation& mutation : mutations)
    {
        SCOPED_TRACE(mutation.FieldName);
        const Key& variant = mutation.Variant;

        EXPECT_NE(baseKey, variant);
        EXPECT_NE(variant, baseKey);
        EXPECT_FALSE(baseKey == variant);
        EXPECT_FALSE(variant == baseKey);

        const std::strong_ordering ordering = baseKey <=> variant;
        EXPECT_NE(ordering, std::strong_ordering::equal);
        EXPECT_EQ(variant <=> baseKey, 0 <=> ordering);

        const bool baseBeforeVariant = lessThan(baseKey, variant);
        const bool variantBeforeBase = lessThan(variant, baseKey);
        EXPECT_NE(baseBeforeVariant, variantBeforeBase);
        EXPECT_EQ(baseBeforeVariant, ordering == std::strong_ordering::less);
        EXPECT_EQ(variantBeforeBase, ordering == std::strong_ordering::greater);

        EXPECT_NE(baseHash, hasher(variant));
    }
}

TEST(InstancedVariantKeyTest, SingleFieldVariantsStayDistinctInOrderedAndHashedMaps)
{
    const MaterialAddressPair materials{};
    const Key baseKey = MakeBaseKey(materials.First());
    const std::array<KeyFieldMutation, 10> mutations = MakeSingleFieldMutations(baseKey, materials.Second());

    std::vector<Key> allKeys;
    allKeys.reserve(mutations.size() + 1u);
    allKeys.push_back(baseKey);
    for (const KeyFieldMutation& mutation : mutations)
        allKeys.push_back(mutation.Variant);

    FlatMap<Key, int> orderedMap;
    FastHashMap<Key, int, KeyHash> hashedMap;
    for (size_t index = 0; index < allKeys.size(); ++index)
    {
        const int token = static_cast<int>(index) + 1;
        orderedMap.InsertOrAssign(allKeys[index], token);
        hashedMap.insert_or_assign(allKeys[index], token);
    }

    ASSERT_EQ(orderedMap.Size(), allKeys.size());
    ASSERT_EQ(hashedMap.size(), allKeys.size());
    for (size_t index = 0; index < allKeys.size(); ++index)
    {
        const int expectedToken = static_cast<int>(index) + 1;
        const int* orderedValue = orderedMap.Find(allKeys[index]);
        ASSERT_NE(orderedValue, nullptr);
        EXPECT_EQ(*orderedValue, expectedToken);

        const auto hashedIterator = hashedMap.find(allKeys[index]);
        ASSERT_NE(hashedIterator, hashedMap.end());
        EXPECT_EQ(hashedIterator->second, expectedToken);
    }

    std::vector<Key> sortedKeys = allKeys;
    std::sort(sortedKeys.begin(), sortedKeys.end());
    for (size_t leftIndex = 0; leftIndex < sortedKeys.size(); ++leftIndex)
    {
        EXPECT_EQ(sortedKeys[leftIndex], sortedKeys[leftIndex]);
        EXPECT_EQ(sortedKeys[leftIndex] <=> sortedKeys[leftIndex], std::strong_ordering::equal);
        EXPECT_FALSE(sortedKeys[leftIndex] < sortedKeys[leftIndex]);

        for (size_t rightIndex = leftIndex + 1u; rightIndex < sortedKeys.size(); ++rightIndex)
        {
            EXPECT_LT(sortedKeys[leftIndex], sortedKeys[rightIndex]);
            EXPECT_FALSE(sortedKeys[rightIndex] < sortedKeys[leftIndex]);
            EXPECT_NE(sortedKeys[leftIndex], sortedKeys[rightIndex]);
        }
    }
}

TEST(InstancedVariantKeyTest, IdenticalKeysCompareEqualOrderEqualAndHashIdentically)
{
    const MaterialAddressPair materials{};
    const Key implicitDefaults{
        materials.First(),
        VertexAttributeFlags::HasPosition,
        1u,
        MaterialKeyword::Instanced,
    };
    const Key explicitDefaults = MakeBaseKey(materials.First());
    const KeyHash hasher{};

    EXPECT_EQ(implicitDefaults, explicitDefaults);
    EXPECT_EQ(implicitDefaults <=> explicitDefaults, std::strong_ordering::equal);
    EXPECT_FALSE(implicitDefaults < explicitDefaults);
    EXPECT_FALSE(explicitDefaults < implicitDefaults);
    EXPECT_EQ(hasher(implicitDefaults), hasher(explicitDefaults));
}

using SharedDepthKey = GameEngine::Engine::Renderer::PipelineVariantCacheTestAccess::SharedDepthKey;
using SharedDepthKeyHash = GameEngine::Engine::Renderer::PipelineVariantCacheTestAccess::SharedDepthKeyHash;

static_assert(std::is_aggregate_v<SharedDepthKey>);
static_assert(std::is_trivially_copyable_v<SharedDepthKey>);
static_assert(std::equality_comparable<SharedDepthKey>);

struct SharedDepthKeyFieldMutation
{
    std::string_view FieldName;
    SharedDepthKey Variant;
};

SharedDepthKey MakeBaseSharedDepthKey() noexcept
{
    return SharedDepthKey{
        VertexAttributeFlags::HasPosition,
        PrimitiveTopology::TriangleList,
        CullModeFlagBits::Back,
        false,
        false,
        FrontFace::CounterClockwise,
    };
}

std::array<SharedDepthKeyFieldMutation, 6> MakeSingleFieldSharedDepthMutations(const SharedDepthKey& baseKey) noexcept
{
    SharedDepthKey differentVertexFlags = baseKey;
    differentVertexFlags.VertexFlags = VertexAttributeFlags::StandardMesh;

    SharedDepthKey differentTopology = baseKey;
    differentTopology.Topology = PrimitiveTopology::TriangleStrip;

    SharedDepthKey differentCullMode = baseKey;
    differentCullMode.CullMode = CullModeFlagBits::None;

    SharedDepthKey differentDepthBias = baseKey;
    differentDepthBias.DepthBiasEnable = true;

    SharedDepthKey differentDepthClamp = baseKey;
    differentDepthClamp.DepthClampEnable = true;

    SharedDepthKey differentWinding = baseKey;
    differentWinding.Winding = FrontFace::Clockwise;

    return {{
        {"VertexFlags", differentVertexFlags},
        {"Topology", differentTopology},
        {"CullMode", differentCullMode},
        {"DepthBiasEnable", differentDepthBias},
        {"DepthClampEnable", differentDepthClamp},
        {"Winding", differentWinding},
    }};
}

TEST(SharedDepthPipelineKeyTest, EveryFieldSeparatesEqualityAndHash)
{
    const SharedDepthKey baseKey = MakeBaseSharedDepthKey();
    const std::array<SharedDepthKeyFieldMutation, 6> mutations = MakeSingleFieldSharedDepthMutations(baseKey);
    const SharedDepthKeyHash hasher{};
    const size_t baseHash = hasher(baseKey);

    for (const SharedDepthKeyFieldMutation& mutation : mutations)
    {
        SCOPED_TRACE(mutation.FieldName);
        const SharedDepthKey& variant = mutation.Variant;

        EXPECT_NE(baseKey, variant);
        EXPECT_NE(variant, baseKey);
        EXPECT_FALSE(baseKey == variant);
        EXPECT_FALSE(variant == baseKey);
        EXPECT_NE(baseHash, hasher(variant));
    }
}

TEST(SharedDepthPipelineKeyTest, SingleFieldVariantsStayDistinctInHashedMaps)
{
    const SharedDepthKey baseKey = MakeBaseSharedDepthKey();
    const std::array<SharedDepthKeyFieldMutation, 6> mutations = MakeSingleFieldSharedDepthMutations(baseKey);

    std::vector<SharedDepthKey> allKeys;
    allKeys.reserve(mutations.size() + 1u);
    allKeys.push_back(baseKey);
    for (const SharedDepthKeyFieldMutation& mutation : mutations)
        allKeys.push_back(mutation.Variant);

    std::unordered_map<SharedDepthKey, int, SharedDepthKeyHash> unorderedMap;
    FastHashMap<SharedDepthKey, int, SharedDepthKeyHash> fastHashMap;
    for (size_t index = 0; index < allKeys.size(); ++index)
    {
        const int token = static_cast<int>(index) + 1;
        unorderedMap.insert_or_assign(allKeys[index], token);
        fastHashMap.insert_or_assign(allKeys[index], token);
    }

    ASSERT_EQ(unorderedMap.size(), allKeys.size());
    ASSERT_EQ(fastHashMap.size(), allKeys.size());
    for (size_t index = 0; index < allKeys.size(); ++index)
    {
        const int expectedToken = static_cast<int>(index) + 1;
        const auto unorderedIterator = unorderedMap.find(allKeys[index]);
        ASSERT_NE(unorderedIterator, unorderedMap.end());
        EXPECT_EQ(unorderedIterator->second, expectedToken);

        const auto fastIterator = fastHashMap.find(allKeys[index]);
        ASSERT_NE(fastIterator, fastHashMap.end());
        EXPECT_EQ(fastIterator->second, expectedToken);
    }
}

TEST(SharedDepthPipelineKeyTest, IdenticalKeysCompareEqualAndHashIdentically)
{
    const SharedDepthKey implicitDefaults{
        VertexAttributeFlags::HasPosition,
        PrimitiveTopology::TriangleList,
        CullModeFlagBits::Back,
        false,
    };
    const SharedDepthKey explicitDefaults = MakeBaseSharedDepthKey();
    const SharedDepthKeyHash hasher{};

    EXPECT_EQ(implicitDefaults, explicitDefaults);
    EXPECT_EQ(hasher(implicitDefaults), hasher(explicitDefaults));
}

TEST(InstancedVariantKeyCanonicalizationTest, DynamicStateOffLeavesKeyUntouched)
{
    MaterialAddressPair addresses;
    const Key base = MakeBaseKey(addresses.First());
    for (const KeyFieldMutation& mutation : MakeSingleFieldMutations(base, addresses.Second()))
    {
        SCOPED_TRACE(mutation.FieldName);
        const Key canonical = PipelineVariantCache::CanonicalizeVariantKey(mutation.Variant, false, false, false);
        EXPECT_EQ(canonical, mutation.Variant);
    }
}

TEST(InstancedVariantKeyCanonicalizationTest, CollapsesRasterAndDepthDimensionsWhenDynamic)
{
    MaterialAddressPair addresses;
    const Key base = MakeBaseKey(addresses.First());

    Key varied = base;
    varied.CullMode = CullModeFlagBits::None;
    varied.Winding = FrontFace::Clockwise;
    varied.DepthBiasEnable = true;
    varied.DepthClampEnable = true;
    varied.Topology = PrimitiveTopology::TriangleStrip;
    varied.DepthTest = ColorDepthTest::EqualToPrepass;

    const Key withoutDepthClamp = PipelineVariantCache::CanonicalizeVariantKey(varied, true, false, false);
    EXPECT_EQ(withoutDepthClamp.CullMode, CullModeFlagBits::Back);
    EXPECT_EQ(withoutDepthClamp.Winding, FrontFace::CounterClockwise);
    EXPECT_FALSE(withoutDepthClamp.DepthBiasEnable);
    EXPECT_TRUE(withoutDepthClamp.DepthClampEnable);
    EXPECT_EQ(withoutDepthClamp.Topology, PrimitiveTopology::TriangleList);
    EXPECT_EQ(withoutDepthClamp.DepthTest, ColorDepthTest::Material);

    const Key withDepthClamp = PipelineVariantCache::CanonicalizeVariantKey(varied, true, true, false);
    EXPECT_FALSE(withDepthClamp.DepthClampEnable);
    EXPECT_EQ(withDepthClamp, base);

    const Key keepDepthTest = PipelineVariantCache::CanonicalizeVariantKey(varied, true, true, true);
    EXPECT_EQ(keepDepthTest.DepthTest, ColorDepthTest::EqualToPrepass);

    Key lineKey = base;
    lineKey.Topology = PrimitiveTopology::LineList;
    EXPECT_EQ(PipelineVariantCache::CanonicalizeVariantKey(lineKey, true, true, false).Topology,
              PrimitiveTopology::LineList);

    Key overridden = base;
    overridden.CullMode = CullModeFlagBits::Front;
    overridden.Winding = FrontFace::CounterClockwise;
    const Key preservedDefaults = PipelineVariantCache::CanonicalizeVariantKey(
        overridden, true, true, false, CullModeFlagBits::None, FrontFace::Clockwise);
    EXPECT_EQ(preservedDefaults.CullMode, CullModeFlagBits::None);
    EXPECT_EQ(preservedDefaults.Winding, FrontFace::Clockwise);
}

TEST(SharedDepthPipelineKeyTest, CanonicalizeCollapsesDynamicFields)
{
    SharedDepthKey varied = MakeBaseSharedDepthKey();
    varied.CullMode = CullModeFlagBits::None;
    varied.Winding = FrontFace::Clockwise;
    varied.DepthBiasEnable = true;
    varied.DepthClampEnable = true;
    varied.Topology = PrimitiveTopology::TriangleStrip;

    using Access = GameEngine::Engine::Renderer::PipelineVariantCacheTestAccess;
    EXPECT_EQ(Access::CanonicalizeSharedDepthKey(varied, false, false), varied);

    const SharedDepthKey noClamp = Access::CanonicalizeSharedDepthKey(varied, true, false);
    EXPECT_EQ(noClamp.CullMode, CullModeFlagBits::Back);
    EXPECT_EQ(noClamp.Winding, FrontFace::CounterClockwise);
    EXPECT_FALSE(noClamp.DepthBiasEnable);
    EXPECT_TRUE(noClamp.DepthClampEnable);
    EXPECT_EQ(noClamp.Topology, PrimitiveTopology::TriangleList);

    const SharedDepthKey full = Access::CanonicalizeSharedDepthKey(varied, true, true);
    EXPECT_EQ(full, MakeBaseSharedDepthKey());
}

class DynamicRasterRecordingCommandList final : public GameEngine::Rendering::CommandList
{
  public:
    uint32_t PipelineBinds = 0;
    uint32_t CullModeCalls = 0;
    uint32_t FrontFaceCalls = 0;
    uint32_t DepthBiasEnableCalls = 0;
    uint32_t DepthBiasCalls = 0;
    uint32_t DepthClampCalls = 0;
    uint32_t DepthTestCalls = 0;
    uint32_t DepthWriteCalls = 0;
    uint32_t DepthCompareCalls = 0;
    uint32_t TopologyCalls = 0;
    GameEngine::Rendering::CullModeFlags LastCullMode = GameEngine::Rendering::CullModeFlagBits::Back;
    FrontFace LastFrontFace = FrontFace::CounterClockwise;
    bool LastDepthBiasEnable = false;
    bool LastDepthClampEnable = false;
    PrimitiveTopology LastTopology = PrimitiveTopology::TriangleList;

    void Begin() override {}
    void End() override {}
    void SetPipeline(GameEngine::Rendering::PipelineHandle) override { ++PipelineBinds; }
    void SetVertexBuffer(GameEngine::Rendering::BufferHandle, uint32_t) override {}
    void SetIndexBuffer(GameEngine::Rendering::BufferHandle, GameEngine::Rendering::IndexType) override {}
    void SetConstants(uint32_t, size_t, const void*) override {}
    void SetConstants(uint32_t, uint32_t, size_t, const void*) override {}
    bool SetPushConstantsByName(const char*, const void*, size_t, uint32_t) override { return false; }
    bool SetPushConstantsById(uint32_t, const void*, size_t, uint32_t) override { return false; }
    void BindDescriptorSet(uint32_t, GameEngine::Rendering::DescriptorSetHandle,
                           GameEngine::Rendering::PipelineHandle) override {}
    void Draw(uint32_t, uint32_t) override {}
    void Draw(uint32_t, uint32_t, uint32_t, uint32_t) override {}
    void DrawIndexed(uint32_t, uint32_t) override {}
    void DrawIndexed(uint32_t, uint32_t, uint32_t, int32_t, uint32_t) override {}
    void DrawMeshTasks(uint32_t) override {}
    void DrawMeshTasksIndirect(GameEngine::Rendering::BufferHandle, size_t) override {}
    void DrawIndirect(GameEngine::Rendering::BufferHandle, uint32_t, uint32_t) override {}
    void DrawIndexedIndirect(GameEngine::Rendering::BufferHandle, uint32_t, uint32_t) override {}
    void DrawIndexedIndirectCount(GameEngine::Rendering::BufferHandle, GameEngine::Rendering::BufferHandle,
                                  uint32_t, uint32_t, size_t, size_t) override {}
    void Dispatch(uint32_t, uint32_t, uint32_t) override {}
    void DispatchIndirect(GameEngine::Rendering::BufferHandle, size_t) override {}
    void CopyBuffer(GameEngine::Rendering::BufferHandle, GameEngine::Rendering::BufferHandle,
                    size_t, size_t, size_t) override {}
    void CopyTexture(GameEngine::Rendering::TextureHandle, GameEngine::Rendering::TextureHandle) override {}
    void CopyTextureLayer(GameEngine::Rendering::TextureHandle, uint32_t,
                          GameEngine::Rendering::TextureHandle, uint32_t) override {}
    void FillBuffer(GameEngine::Rendering::BufferHandle, size_t, size_t, uint32_t) override {}
    void CopyTextureToBuffer(GameEngine::Rendering::TextureHandle, GameEngine::Rendering::BufferHandle,
                             uint32_t, uint32_t, uint32_t, uint32_t, size_t, size_t) override {}
    void CopyTextureSubresourceToBuffer(GameEngine::Rendering::TextureHandle, uint32_t, uint32_t,
                                        GameEngine::Rendering::BufferHandle, uint32_t, uint32_t,
                                        uint32_t, uint32_t, size_t, size_t, uint32_t, size_t) override {}
    void ClearColorImageSubresource(GameEngine::Rendering::TextureHandle, uint32_t, uint32_t,
                                    const GameEngine::ColorLinear&) override {}
    void CopyBufferToTextureSubresource(GameEngine::Rendering::BufferHandle, GameEngine::Rendering::TextureHandle,
                                        uint32_t, uint32_t, uint32_t, uint32_t, size_t, size_t, uint32_t,
                                        size_t, uint32_t, uint32_t,
                                        GameEngine::Rendering::ResourceState) override {}
    void BlitImageMip(GameEngine::Rendering::TextureHandle, uint32_t, uint32_t, uint32_t) override {}
    void BeginRenderPass(const GameEngine::Rendering::RenderPassDesc&) override {}
    void EndRenderPass() override {}
    void SetViewport(float, float, float, float) override {}
    void SetScissor(uint32_t, uint32_t, uint32_t, uint32_t) override {}
    void SetDepthBounds(float, float) override {}
    void Barrier(const GameEngine::Rendering::ResourceBarrier&) override {}
    void BarrierBatch(const std::vector<GameEngine::Rendering::ResourceBarrier>&) override {}
    void BeginEvent(const char*) override {}
    void EndEvent() override {}
    void SetMarker(const char*) override {}
    void GetTextureSize(GameEngine::Rendering::TextureHandle, uint32_t&, uint32_t&) override {}

    void SetCullMode(GameEngine::Rendering::CullModeFlags cullMode) override
    {
        ++CullModeCalls;
        LastCullMode = cullMode;
    }
    void SetFrontFace(FrontFace frontFace) override
    {
        ++FrontFaceCalls;
        LastFrontFace = frontFace;
    }
    void SetDepthBiasEnable(bool enable) override
    {
        ++DepthBiasEnableCalls;
        LastDepthBiasEnable = enable;
    }
    void SetDepthBias(float, float, float) override { ++DepthBiasCalls; }
    void SetDepthClampEnable(bool enable) override
    {
        ++DepthClampCalls;
        LastDepthClampEnable = enable;
    }
    void SetDepthTestEnable(bool) override { ++DepthTestCalls; }
    void SetDepthWriteEnable(bool) override { ++DepthWriteCalls; }
    void SetDepthCompareOp(GameEngine::Rendering::CompareOp) override { ++DepthCompareCalls; }
    void SetPrimitiveTopology(PrimitiveTopology topology) override
    {
        ++TopologyCalls;
        LastTopology = topology;
    }
};

TEST(MaterialBinderDynamicRasterTest, EmitsAndDeduplicatesStateAcrossDrawsSharingPipeline)
{
    GameEngine::Rendering::DeviceDesc desc{};
#if defined(__APPLE__)
    desc.preferredAPI = GameEngine::Rendering::GraphicsAPI::Metal;
    auto device = GameEngine::Rendering::DeviceFactory::CreateDevice(desc);
    if (!device || !device->Initialize(desc))
        device = CreateVulkanDeviceFast();
#else
    auto device = CreateVulkanDeviceFast();
#endif
    if (!device || !device->GetCapabilities().supportsDynamicRasterState)
        GTEST_SKIP() << "Device with supportsDynamicRasterState unavailable";

    GameEngine::Engine::Renderer::RenderServices services;
    ASSERT_TRUE(services.Initialize(device.get()));
    DynamicRasterRecordingCommandList cmd;

    GameEngine::Engine::Renderer::PassBindingContext pass{};
    pass.Cmd = &cmd;

    const GameEngine::Rendering::PipelineHandle sharedPipeline(1u, 1u);
    GameEngine::Engine::Renderer::PreparedDrawBindings drawA{};
    drawA.Pipeline = sharedPipeline;
    drawA.RasterState = GameEngine::Engine::Renderer::MakeDynamicRasterState(
        device->GetCapabilities(), CullModeFlagBits::None, FrontFace::Clockwise, PrimitiveTopology::TriangleStrip,
        true, -0.001f, -1.0f, true, true, true);

    GameEngine::Engine::Renderer::PreparedDrawBindings drawB = drawA;

    GameEngine::Engine::Renderer::PreparedDrawBindings drawC{};
    drawC.Pipeline = sharedPipeline;
    drawC.RasterState = GameEngine::Engine::Renderer::MakeDynamicRasterState(
        device->GetCapabilities(), CullModeFlagBits::Back, FrontFace::CounterClockwise,
        PrimitiveTopology::TriangleList, false, 0.0f, 0.0f, false, false, true);

    auto& binder = services.Materials().Binder();
    EXPECT_EQ(binder.BindPreparedForDraw(pass, drawA), sharedPipeline);
    EXPECT_EQ(cmd.PipelineBinds, 1u);
    EXPECT_EQ(cmd.CullModeCalls, 1u);
    EXPECT_EQ(cmd.LastCullMode, CullModeFlagBits::None);
    EXPECT_EQ(cmd.FrontFaceCalls, 1u);
    EXPECT_EQ(cmd.LastFrontFace, FrontFace::Clockwise);
    EXPECT_EQ(cmd.DepthBiasEnableCalls, 1u);
    EXPECT_TRUE(cmd.LastDepthBiasEnable);
    EXPECT_EQ(cmd.DepthBiasCalls, 1u);
    EXPECT_EQ(cmd.DepthTestCalls, 1u);
    EXPECT_EQ(cmd.DepthWriteCalls, 1u);
    EXPECT_EQ(cmd.DepthCompareCalls, 1u);
    EXPECT_EQ(cmd.TopologyCalls, 1u);
    EXPECT_EQ(cmd.LastTopology, PrimitiveTopology::TriangleStrip);

    // Identical state on the same pipeline must not re-emit dynamic state calls.
    EXPECT_EQ(binder.BindPreparedForDraw(pass, drawB), sharedPipeline);
    EXPECT_EQ(cmd.PipelineBinds, 1u);
    EXPECT_EQ(cmd.CullModeCalls, 1u);
    EXPECT_EQ(cmd.FrontFaceCalls, 1u);
    EXPECT_EQ(cmd.TopologyCalls, 1u);

    // Changed state on the same pipeline must emit the updated rasterizer state without rebinding the pipeline.
    EXPECT_EQ(binder.BindPreparedForDraw(pass, drawC), sharedPipeline);
    EXPECT_EQ(cmd.PipelineBinds, 1u);
    EXPECT_EQ(cmd.CullModeCalls, 2u);
    EXPECT_EQ(cmd.LastCullMode, CullModeFlagBits::Back);
    EXPECT_EQ(cmd.FrontFaceCalls, 2u);
    EXPECT_EQ(cmd.LastFrontFace, FrontFace::CounterClockwise);
    EXPECT_EQ(cmd.DepthBiasEnableCalls, 2u);
    EXPECT_FALSE(cmd.LastDepthBiasEnable);
    EXPECT_EQ(cmd.TopologyCalls, 2u);
    EXPECT_EQ(cmd.LastTopology, PrimitiveTopology::TriangleList);
    if (device->GetCapabilities().supportsDynamicDepthClamp)
    {
        EXPECT_EQ(cmd.DepthClampCalls, 2u);
        EXPECT_FALSE(cmd.LastDepthClampEnable);
    }

    services.Shutdown();
    device->Shutdown();
}

} // namespace
