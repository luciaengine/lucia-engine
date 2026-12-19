#include "Engine/Rendering/MaterialBinder.h"

#include "Core/CpuProfiler.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/RenderServices.h"
#include "Logger/Logger.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Materials/MaterialBuilder.h"
#include "Rendering/Materials/Shader/ShaderMeta.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <shared_mutex>
#include <vector>

namespace GameEngine::Engine::Renderer
{
namespace
{

// Width of the per-(owner, set) warn-once bitmask. A binding at or past it is
// tracked in a set instead (ClaimFirstUnresolvedReport), so every binding warns once on each thread.
constexpr uint32_t kWarnMaskBits = 64;

// True the first time this thread reports `binding` of the owner's set unresolved. The owner is a
// material, or a set meta on the materialless path. Bindings below kWarnMaskBits use the caller's
// mask; higher bindings use a set, so no skipped draw is quiet.
bool ClaimFirstUnresolvedReport(uint64_t& warnedMask, const void* owner, uint32_t set, uint32_t binding)
{
    if (binding < kWarnMaskBits)
    {
        const uint64_t bit = 1ull << binding;
        const bool first = (warnedMask & bit) == 0;
        warnedMask |= bit;
        return first;
    }
    // Reached only on an unresolved binding: thread_local because record workers report at the same time.
    // The key is the hash of (owner, set, binding); two keys that collide share one report.
    thread_local FastHashSet<uint64_t> warnedHighBindings;
    const uint64_t ownerSet = Hashing::HashCombine(reinterpret_cast<uintptr_t>(owner), set);
    return warnedHighBindings.insert(Hashing::HashCombine(ownerSet, binding)).second;
}

// Fibonacci-hash a cache-key hash to a power-of-two L1 slot index (256 slots).
// Mirrors PipelineVariantCache.cpp / the device PipelineCache's L1IndexFor.
inline size_t PerPassL1Index(size_t keyHash) noexcept
{
    return static_cast<size_t>(
        (static_cast<uint64_t>(keyHash) * 0x9E3779B97F4A7C15ull) >> (64 - 8));
}

inline size_t SealedPassL0Index(uint64_t passStamp, uint64_t passKeywords, const void* planPtr,
                                uint64_t planId, uint32_t samplerPreset, uint32_t setIndex) noexcept
{
    using ::GameEngine::Rendering::HashUtils::HashCombine;
    uint64_t h = HashCombine(passStamp, passKeywords);
    h = HashCombine(h, reinterpret_cast<uintptr_t>(planPtr));
    h = HashCombine(h, planId);
    h = HashCombine(h, (static_cast<uint64_t>(samplerPreset) << 32) | setIndex);
    return static_cast<size_t>((h * 0x9E3779B97F4A7C15ull) >> (64 - 9));
}

// True when `draw` supplies a buffer or valid texture/sampler matching any slot in `plan`.
// Mirrors FindDrawBuffer / FindDrawTexture rules in ResolveBindings exactly.
bool DrawTouchesPlan(const DrawBindings& draw, const Rendering::DescriptorBindingPlan& plan) noexcept
{
    using Rendering::DescriptorType;
    using Rendering::PlanBloomMightContain;
    for (const auto& entry : draw.Buffers)
    {
        if (!PlanBloomMightContain(entry.Name, plan.BufferNameBloomLo, plan.BufferNameBloomHi))
            continue;
        for (const auto& slot : plan.Slots)
        {
            if ((slot.Type == DescriptorType::UniformBuffer || slot.Type == DescriptorType::StorageBuffer) &&
                slot.NameId == entry.Name)
                return true;
        }
    }
    for (const auto& entry : draw.Textures)
    {
        if (!entry.Texture.IsValid() && !entry.Sampler.IsValid())
            continue;
        if (!PlanBloomMightContain(entry.Name, plan.TextureNameBloomLo, plan.TextureNameBloomHi))
            continue;
        for (const auto& slot : plan.Slots)
        {
            if ((slot.Type == DescriptorType::Texture || slot.Type == DescriptorType::CombinedImageSampler ||
                 slot.Type == DescriptorType::Sampler) &&
                slot.NameId == entry.Name)
                return true;
        }
    }
    return false;
}

using ::GameEngine::Rendering::DescriptorBinding;
using ::GameEngine::Rendering::DescriptorBindingMeta;
using ::GameEngine::Rendering::DescriptorSetDesc;
using ::GameEngine::Rendering::DescriptorSetHandle;
using ::GameEngine::Rendering::DescriptorSetLayoutDesc;
using ::GameEngine::Rendering::DescriptorSetMeta;
using ::GameEngine::Rendering::DescriptorSetUpdate;
using ::GameEngine::Rendering::DescriptorType;

using ::GameEngine::Rendering::DescriptorBindingPlan;

// Tools and tests may construct reflection by hand. Published shader variants
// already own a plan, including the previous generation served during reload.
const std::shared_ptr<const DescriptorBindingPlan>& PlanFor(
    const DescriptorSetMeta& set, std::shared_ptr<const DescriptorBindingPlan>& scratch)
{
    if (set.BindingPlan)
        return set.BindingPlan;
    scratch = BuildDescriptorBindingPlan(set);
    return scratch;
}

// Locate the reflected set with index `setIdx`. Returns nullptr if missing.
const DescriptorSetMeta* FindSetMeta(
    const ::GameEngine::Rendering::ShaderMeta& meta, uint32_t setIdx)
{
    for (const auto& s : meta.Sets)
    {
        if (s.Set == setIdx)
            return &s;
    }
    return nullptr;
}

// Linear search over a DrawBindings buffer table by name.
const DrawBindings::BufferEntry* FindDrawBuffer(const DrawBindings& draw, StringId nameId)
{
    for (const auto& e : draw.Buffers)
    {
        if (e.Name == nameId)
            return &e;
    }
    return nullptr;
}

// Linear search over a DrawBindings texture table by name.
const DrawBindings::TextureEntry* FindDrawTexture(const DrawBindings& draw, StringId nameId)
{
    for (const auto& e : draw.Textures)
    {
        if (e.Name == nameId)
            return &e;
    }
    return nullptr;
}

// Linear search over the pass's resolved buffer table by name.
const ResolvedPassResources::BufferEntry* FindPassBuffer(
    const ResolvedPassResources& pr, StringId nameId)
{
    for (const auto& e : pr.Buffers)
    {
        if (e.Name == nameId)
            return &e;
    }
    return nullptr;
}

// Linear search over the pass's resolved texture table by name.
const ResolvedPassResources::TextureEntry* FindPassTexture(
    const ResolvedPassResources& pr, StringId nameId)
{
    for (const auto& e : pr.Textures)
    {
        if (e.Name == nameId)
            return &e;
    }
    return nullptr;
}

struct ImageDefaultBinding
{
    Rendering::TextureHandle Texture;
    Rendering::SamplerHandle Sampler;
};

ImageDefaultBinding ResolveImageDefault(RenderServices& services, DescriptorBindingPlan::ImageDefault shape,
                                        std::string_view name, Rendering::SamplerHandle sampler)
{
    using Shape = DescriptorBindingPlan::ImageDefault;
    switch (shape)
    {
        case Shape::Named2D: return {services.Textures().ResolveDefaultTexture(name), sampler};
        case Shape::ColorArray: return {services.Textures().GetDefaultWhiteArrayTexture(), sampler};
        case Shape::ColorCube: return {services.Textures().GetDefaultBlackCubeTexture(), sampler};
        case Shape::Depth2D: return {services.GetAreaShadowFallbackTexture(), services.GetCascadeShadowSampler()};
        case Shape::DepthArray: return {services.GetCascadeShadowFallbackTexture(), services.GetCascadeShadowSampler()};
        case Shape::Unavailable: return {};
    }
    return {};
}

void WarnUnresolvedPipelineBinding(const DescriptorSetMeta& set, const DescriptorBindingMeta& binding,
                                  const char* kind)
{
    thread_local std::unordered_map<const DescriptorSetMeta*, uint64_t> warnedBindings;
    if (!ClaimFirstUnresolvedReport(warnedBindings[&set], &set, set.Set, binding.Binding))
        return;
    Logger::Log::Warning("MaterialBinder.PipelineSet: set={} binding={} ('{}') {} not resolvable",
                         set.Set, binding.Binding, binding.Name, kind);
}

// The time from begin to now, in nanoseconds.
uint64_t NanosecondsSince(std::chrono::steady_clock::time_point begin)
{
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - begin).count());
}

// Add one to a set counter. The relaxed order is sufficient, because no other data depends on the counters.
void CountOne(std::atomic<uint64_t>& counter)
{
    counter.fetch_add(1, std::memory_order_relaxed);
}

} // namespace

void PassBindingContext::SealPassResources() noexcept
{
    static std::atomic<uint64_t> nextStamp{1};
    PassResourcesStamp = nextStamp.fetch_add(1, std::memory_order_relaxed);
}

uint64_t MaterialBinder::NextPerPassEpoch() noexcept
{
    static std::atomic<uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

MaterialBinder::MaterialBinder(RenderServices& services, ::GameEngine::Rendering::IDevice& device)
    : m_Services(services)
    , m_Device(device)
    , m_PerPassEpoch(NextPerPassEpoch())
{
}

MaterialBinder::~MaterialBinder() = default;

void MaterialBinder::OnBeginFrame()
{
    // Transient descriptor sets are reset by the device's per-frame pool at
    // frame boundary; clearing the cache releases the now-stale handles so
    // the next-frame lookups allocate fresh sets. Serial (frame boundary,
    // before any parallel record window opens — A2.4-D6). Move to a fresh epoch
    // so per-thread L1 slots holding last frame's (now-stale) handles are
    // retired on their next probe.
    m_PerPassHeads.clear();
    m_PerPassUsed = 0;
    m_PerPassEpoch.store(NextPerPassEpoch(), std::memory_order_release);
}

void MaterialBinder::AssertPerPassLockHeld() const noexcept
{
#if GE_DEBUG_INSTRUMENTATION
    assert(m_PerPassInsertLockHeldDebug
           && "MaterialBinder per-pass cold insert without holding "
              "m_PerPassCacheMutex exclusively (A2.4-D6).");
#endif
}

PassBindingContext MaterialBinder::BeginPass(
    ::GameEngine::Rendering::CommandList& cmd,
    ::GameEngine::Rendering::ViewId view,
    const ::GameEngine::Rendering::RenderGraph::RGContext& passCtx,
    ::GameEngine::Rendering::MaterialKeyword passKeywords,
    ResolvedPassResources resources,
    uint32_t passInstanceIndex)
{
    PassBindingContext pass{};
    pass.Cmd               = &cmd;
    pass.View              = view;
    pass.PassRG            = &passCtx;
    pass.PassKeywords      = passKeywords;
    pass.FrameSlot         = m_Device.GetFrameIndex();
    pass.Samples           = passCtx.GetCurrentSampleCount();
    pass.PassInstanceIndex = passInstanceIndex;
    pass.PassResources     = std::move(resources);
    return pass;
}

void MaterialBinder::EndPass(PassBindingContext& pass)
{
    (void)pass;
}

void MaterialBinder::InvalidateStickyBindsForPipeline(
    PassBindingContext& pass,
    std::span<const ::GameEngine::Rendering::DescriptorSetLayoutId> pipelineSetLayouts)
{
    using namespace ::GameEngine::Rendering;

    // Vulkan's pipeline-layout-compatibility rule: when a pipeline is bound
    // whose set-N layout differs from the previously bound pipeline's,
    // descriptor-set bindings at set N and all higher sets are disturbed.
    // Sets below the first incompatibility keep their bindings. Mirror that
    // on the sticky-bind tracking so the next set walk only rebinds what
    // Vulkan actually invalidated. Without precomputed layout ids we can't
    // tell — clear everything (conservative, matches pre-optimisation
    // behavior). All entity / variant-cached call sites pass precomputed
    // ids — the fallback exists for callers that don't.
    if (pipelineSetLayouts.empty())
    {
        pass.CurrentSets.fill({});
        pass.CurrentSetLayouts.fill(DescriptorSetLayoutId{});
        return;
    }

    uint32_t firstDiff = kMaxDescriptorSets;
    for (uint32_t i = 0; i < kMaxDescriptorSets; ++i)
    {
        const auto newLayout = (i < pipelineSetLayouts.size())
            ? pipelineSetLayouts[i]
            : DescriptorSetLayoutId{};
        if (newLayout != pass.CurrentSetLayouts[i])
        {
            firstDiff = i;
            break;
        }
    }
    // Clear sticky binds for the disturbed range and update layout tracking
    // for every slot so the NEXT pipeline change has correct comparison
    // material. Sets below `firstDiff` are untouched.
    for (uint32_t i = firstDiff; i < kMaxDescriptorSets; ++i)
    {
        pass.CurrentSets[i] = {};
        pass.CurrentSetLayouts[i] = (i < pipelineSetLayouts.size())
            ? pipelineSetLayouts[i]
            : DescriptorSetLayoutId{};
    }
}

DescriptorSetHandle MaterialBinder::BuildSetForBinding(
    PassBindingContext& pass,
    const Material& material,
    uint32_t setIdx,
    const DrawBindings& draw)
{
    const auto& meta = material.GetShaderMeta();
    if (!meta)
        return {};
    const auto* setMeta = FindSetMeta(*meta, setIdx);
    if (!setMeta || setMeta->Bindings.empty())
        return {};
    return BuildSetForBindingFromMeta(pass, material, *setMeta, draw);
}

MaterialBinder::SetCounters MaterialBinder::GetSetCounters()
{
    m_CountSets.store(true, std::memory_order_relaxed);
    SetCounters counters;
    counters.Requests = m_SetCounters.Requests.load(std::memory_order_relaxed);
    counters.SharedSets = m_SetCounters.SharedSets.load(std::memory_order_relaxed);
    counters.L1Hits = m_SetCounters.L1Hits.load(std::memory_order_relaxed);
    counters.SealedL0Hits = m_SetCounters.SealedL0Hits.load(std::memory_order_relaxed);
    counters.L2Hits = m_SetCounters.L2Hits.load(std::memory_order_relaxed);
    counters.CachedBuilds = m_SetCounters.CachedBuilds.load(std::memory_order_relaxed);
    counters.UncachedBuilds = m_SetCounters.UncachedBuilds.load(std::memory_order_relaxed);
    counters.BuildNs = m_SetCounters.BuildNs.load(std::memory_order_relaxed);
    counters.PrepareDrawCalls = m_SetCounters.PrepareDrawCalls.load(std::memory_order_relaxed);
    counters.PrepareDrawNs = m_SetCounters.PrepareDrawNs.load(std::memory_order_relaxed);
    return counters;
}

DescriptorSetHandle MaterialBinder::BuildSetForBindingFromMeta(
    const PassBindingContext& pass,
    const Material& material,
    const ::GameEngine::Rendering::DescriptorSetMeta& setMeta,
    const DrawBindings& draw,
    bool* outUnresolvable)
{
    if (setMeta.Bindings.empty())
        return {};

    const bool countSets = m_CountSets.load(std::memory_order_relaxed);
    if (countSets)
        CountOne(m_SetCounters.Requests);
    std::shared_ptr<const DescriptorBindingPlan> scratchPlan;
    const auto& plan = PlanFor(setMeta, scratchPlan);
    if (plan->SetSource == DescriptorBindingPlan::Source::BindlessTextures && m_Services.Textures().IsBindlessEnabled())
    {
        if (countSets)
            CountOne(m_SetCounters.SharedSets);
        return m_Services.Textures().BindlessTextureSet();
    }
    if (plan->SetSource == DescriptorBindingPlan::Source::MaterialTextures)
    {
        if (auto set = m_Services.Textures().MaterialTextureSet(material); set.IsValid())
        {
            if (countSets)
                CountOne(m_SetCounters.SharedSets);
            return set;
        }
    }

    uint64_t epoch = 0;
    const uint64_t passKeywordsBits = static_cast<uint64_t>(pass.PassKeywords);
    uint32_t samplerPreset = 0;
    SealedPassL0Slot* l0Slot = nullptr;
    if (pass.PassResourcesStamp != 0 && setMeta.BindingPlan && plan->PlanId != 0 &&
        !DrawTouchesPlan(draw, *plan))
    {
        epoch = m_PerPassEpoch.load(std::memory_order_acquire);
        samplerPreset = plan->MayUseMaterialSampler ? static_cast<uint32_t>(material.GetSamplerPreset()) : 0u;
        thread_local std::array<SealedPassL0Slot, kSealedPassL0Slots> l0{};
        l0Slot = &l0[SealedPassL0Index(pass.PassResourcesStamp, passKeywordsBits, plan.get(),
                                       plan->PlanId, samplerPreset, setMeta.Set)];
        if (l0Slot->Epoch == epoch && l0Slot->PassStamp == pass.PassResourcesStamp &&
            l0Slot->PassKeywords == passKeywordsBits && l0Slot->PlanPtr == plan.get() &&
            l0Slot->PlanId == plan->PlanId && l0Slot->SamplerPreset == samplerPreset &&
            l0Slot->SetIndex == setMeta.Set)
        {
            if (countSets)
            {
                CountOne(m_SetCounters.L1Hits);
                CountOne(m_SetCounters.SealedL0Hits);
            }
            return l0Slot->Handle;
        }
    }

    thread_local std::vector<ResolvedBinding> writes;
    const auto resolution = ResolveBindings(pass.PassResources, material, setMeta.Set, *plan, draw, writes);
    if (outUnresolvable && resolution.Unresolvable)
        *outUnresolvable = true;
    // The per-pass caches still serve a rotating set to same-frame repeats; only the
    // underlying build goes transient, because the content cache never hits twice.
    const bool rotating = resolution.RotatingBuffer;
    if (resolution.PerDraw || resolution.Unresolvable)
    {
        if (!countSets)
            return BuildSetInternal(setMeta, *plan, writes);
        const auto buildBegin = std::chrono::steady_clock::now();
        const DescriptorSetHandle handle = BuildSetInternal(setMeta, *plan, writes);
        m_SetCounters.BuildNs.fetch_add(NanosecondsSince(buildBegin), std::memory_order_relaxed);
        CountOne(m_SetCounters.UncachedBuilds);
        return handle;
    }

    using Rendering::HashUtils::HashCombine;
    uint64_t digest = setMeta.BuiltLayoutHash ? setMeta.BuiltLayoutHash : ComputeDescriptorSetLayoutHash(setMeta);
    for (const auto& write : writes)
    {
        digest = HashCombine(digest, write.Buffer.id);
        digest = HashCombine(digest, write.Offset);
        digest = HashCombine(digest, write.Range);
        digest = HashCombine(digest, write.Texture.id);
        digest = HashCombine(digest, write.Sampler.id);
        digest = HashCombine(digest, write.ArrayIndex);
    }
    const PerPassCacheKey key{static_cast<uint64_t>(pass.View), passKeywordsBits,
                              digest, setMeta.Set, pass.PassInstanceIndex};
    if (epoch == 0)
        epoch = m_PerPassEpoch.load(std::memory_order_acquire);
    const auto populateSealedL0 = [&](DescriptorSetHandle handle) noexcept {
        if (l0Slot && handle.IsValid())
            *l0Slot = {epoch, pass.PassResourcesStamp, passKeywordsBits, plan.get(),
                       plan->PlanId, samplerPreset, setMeta.Set, handle};
    };
    thread_local std::array<PerPassL1Slot, kPerPassL1Slots> l1{};
    auto& slot = l1[PerPassL1Index(PerPassCacheKeyHash{}(key))];
    if (slot.Epoch == epoch && slot.Value && slot.Key == key && slot.Value->Matches(*plan, writes))
    {
        populateSealedL0(slot.Value->Handle);
        if (countSets)
            CountOne(m_SetCounters.L1Hits);
        return slot.Value->Handle;
    }

    // unordered_multimap keeps node addresses stable across insertion and
    // rehash. OnBeginFrame retires all nodes serially, before workers run.
    {
        std::shared_lock lock(m_PerPassCacheMutex);
        if (const auto* found = FindCachedSet(key, *plan, writes))
        {
            slot = {key, found, epoch};
            populateSealedL0(found->Handle);
            if (countSets)
                CountOne(m_SetCounters.L2Hits);
            return found->Handle;
        }
    }

    const auto buildBegin = countSets ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    auto handle = rotating ? BuildSetInternal(setMeta, *plan, writes) : GetCachedSet(setMeta, *plan, writes);
    if (countSets)
    {
        m_SetCounters.BuildNs.fetch_add(NanosecondsSince(buildBegin), std::memory_order_relaxed);
        CountOne(rotating ? m_SetCounters.UncachedBuilds : m_SetCounters.CachedBuilds);
    }
    if (!handle.IsValid())
        return {};
    std::unique_lock lock(m_PerPassCacheMutex);
#if GE_DEBUG_INSTRUMENTATION
    m_PerPassInsertLockHeldDebug = true;
#endif
    AssertPerPassLockHeld();
    // A competing worker may already have published the same contents while
    // the device looked up or built our set outside the lock.
    const CachedSet* found = FindCachedSet(key, *plan, writes);
    if (!found)
    {
        const uint32_t newIndex = static_cast<uint32_t>(m_PerPassUsed);
        if (m_PerPassUsed >= m_PerPassPool.size())
            m_PerPassPool.emplace_back();
        ++m_PerPassUsed;
        CachedSet& entry = m_PerPassPool[newIndex];
        entry.Plan = plan;
        entry.Writes.assign(writes.begin(), writes.end());
        entry.Handle = handle;
        auto [headIt, inserted] = m_PerPassHeads.emplace(key, newIndex);
        if (inserted)
        {
            entry.NextIndex = UINT32_MAX;
        }
        else
        {
            entry.NextIndex = headIt->second;
            headIt->second = newIndex;
        }
        found = &entry;
    }
    slot = {key, found, epoch};
    populateSealedL0(found->Handle);
#if GE_DEBUG_INSTRUMENTATION
    m_PerPassInsertLockHeldDebug = false;
#endif
    return found->Handle;
}

bool MaterialBinder::CachedSet::Matches(const DescriptorBindingPlan& plan,
                                        const std::vector<ResolvedBinding>& writes) const
{
    return (Plan.get() == &plan || *Plan == plan) && Writes == writes;
}

const MaterialBinder::CachedSet* MaterialBinder::FindCachedSet(
    const PerPassCacheKey& key, const DescriptorBindingPlan& plan,
    const std::vector<ResolvedBinding>& writes) const
{
    const auto headIt = m_PerPassHeads.find(key);
    if (headIt == m_PerPassHeads.end())
        return nullptr;
    for (uint32_t index = headIt->second; index != UINT32_MAX; index = m_PerPassPool[index].NextIndex)
    {
        if (m_PerPassPool[index].Matches(plan, writes))
            return &m_PerPassPool[index];
    }
    return nullptr;
}

Rendering::SamplerHandle MaterialBinder::ResolveMaterialSampler(
    const Material& material, Rendering::SamplerHandle& cachedSampler)
{
    if (!cachedSampler.IsValid())
        cachedSampler = m_Services.Textures().GetSampler(material.GetSamplerPreset());
    return cachedSampler;
}

bool MaterialBinder::ShouldWarnBinding(const Material& material, uint32_t setIndex, uint32_t binding)
{
    thread_local std::unordered_map<WarnKey, uint64_t, WarnKeyHash> warnedBindings;
    return ClaimFirstUnresolvedReport(warnedBindings[WarnKey{&material, setIndex}], &material, setIndex, binding);
}

MaterialBinder::Resolution MaterialBinder::ResolveBindings(
    const ResolvedPassResources& pass, const Material& material, uint32_t setIndex,
    const DescriptorBindingPlan& plan, const DrawBindings& draw, std::vector<ResolvedBinding>& writes)
{
    using namespace ::GameEngine::Rendering;
    Resolution result{};
    writes.clear();
    writes.reserve(plan.Slots.size());
    SamplerHandle materialSampler{};
    for (const auto& slot : plan.Slots)
    {
        auto& write = writes.emplace_back();
        switch (slot.Type)
        {
            case DescriptorType::UniformBuffer:
            case DescriptorType::StorageBuffer:
                if (const auto* entry = FindDrawBuffer(draw, slot.NameId))
                {
                    result.PerDraw = true;
                    write.Buffer = entry->Buffer;
                    write.Offset = entry->Offset;
                    write.Range = entry->Range;
                }
                else if (const auto* passBufferEntry = FindPassBuffer(pass, slot.NameId))
                {
                    write.Buffer = passBufferEntry->Buffer;
                    write.Offset = passBufferEntry->Offset;
                    write.Range = passBufferEntry->Range;
                    result.RotatingBuffer = true;
                }
                if (!write.Buffer.IsValid())
                {
                    result.Unresolvable = true;
                    if (ShouldWarnBinding(material, setIndex, slot.Binding))
                        Logger::Log::Error("MaterialBinder: set={} binding={} ('{}') has no valid buffer — SKIPPING the draw",
                                           setIndex, slot.Binding, slot.Name);
                }
                break;

            case DescriptorType::Texture:
            case DescriptorType::CombinedImageSampler:
            {
                if (const auto* entry = FindDrawTexture(draw, slot.NameId); entry && entry->Texture.IsValid())
                {
                    result.PerDraw = true;
                    write.Texture = entry->Texture;
                    write.Sampler = entry->Sampler.IsValid()
                        ? entry->Sampler : ResolveMaterialSampler(material, materialSampler);
                    write.ArrayIndex = entry->ArrayIndex;
                }
                else if (const auto* passTextureEntry = FindPassTexture(pass, slot.NameId); passTextureEntry && passTextureEntry->Texture.IsValid())
                {
                    write.Texture = passTextureEntry->Texture;
                    if (slot.Type == DescriptorType::CombinedImageSampler)
                        write.Sampler = passTextureEntry->Sampler.IsValid()
                            ? passTextureEntry->Sampler : ResolveMaterialSampler(material, materialSampler);
                }
                else
                {
                    const auto fallback = ResolveImageDefault(
                        m_Services, slot.Fallback, slot.Name, ResolveMaterialSampler(material, materialSampler));
                    write.Texture = fallback.Texture;
                    if (slot.Type == DescriptorType::CombinedImageSampler)
                        write.Sampler = fallback.Sampler;
                    if (!write.Texture.IsValid())
                        result.Unresolvable = true;
                    if (ShouldWarnBinding(material, setIndex, slot.Binding))
                    {
                        if (write.Texture.IsValid())
                            Logger::Log::Warning("MaterialBinder: set={} binding={} ('{}') texture not resolvable — bound the slot default",
                                                 setIndex, slot.Binding, slot.Name);
                        else
                            Logger::Log::Error("MaterialBinder: set={} binding={} ('{}') texture not resolvable and its shape has no slot default — SKIPPING the draw",
                                               setIndex, slot.Binding, slot.Name);
                    }
                }
                break;
            }
            case DescriptorType::Sampler:
                if (const auto* entry = FindDrawTexture(draw, slot.NameId); entry && entry->Sampler.IsValid())
                {
                    result.PerDraw = true;
                    write.Sampler = entry->Sampler;
                }
                else if (const auto* passTextureEntry = FindPassTexture(pass, slot.NameId); passTextureEntry && passTextureEntry->Sampler.IsValid())
                    write.Sampler = passTextureEntry->Sampler;
                else
                {
                    write.Sampler = ResolveMaterialSampler(material, materialSampler);
                    if (ShouldWarnBinding(material, setIndex, slot.Binding))
                        Logger::Log::Warning("MaterialBinder: set={} binding={} ('{}') sampler not resolvable — bound the material sampler",
                                             setIndex, slot.Binding, slot.Name);
                }
                break;

            case DescriptorType::AccelerationStructure:
                result.Unresolvable = true;
                if (ShouldWarnBinding(material, setIndex, slot.Binding))
                    Logger::Log::Error("MaterialBinder: set={} binding={} ('{}') has no acceleration structure provider — SKIPPING the draw",
                                       setIndex, slot.Binding, slot.Name);
                break;
            default:
                break;
        }
    }
    return result;
}

namespace
{
// Fills `layout` for a material set; false for update-after-bind bindings, which the binder does not build.
bool FillMaterialSetLayout(const ::GameEngine::Rendering::DescriptorSetMeta& setMeta,
                           ::GameEngine::Rendering::DescriptorSetLayoutDesc& layout)
{
    using namespace ::GameEngine::Rendering;
    MaterialBuilder::FillSetLayout(setMeta, layout);
    return !std::any_of(layout.bindings.begin(), layout.bindings.end(), [](const DescriptorBinding& binding) {
        return (binding.flags & kDescriptorBindingUpdateAfterBind) != 0;
    });
}
} // namespace

DescriptorSetHandle MaterialBinder::GetCachedSet(
    const DescriptorSetMeta& setMeta, const DescriptorBindingPlan& plan, std::span<const ResolvedBinding> writes)
{
    using namespace ::GameEngine::Rendering;
    // Retained across calls per worker thread so steady-state cached lookups allocate nothing.
    thread_local DescriptorSetLayoutDesc layout{};
    if (!FillMaterialSetLayout(setMeta, layout))
        return {};
    // The writes BuildSetInternal makes, as plain values: a slot with no valid resource is not written, and a
    // sampler-only slot binds its sampler at element 0.
    thread_local std::vector<DescriptorWrite> deviceWrites;
    deviceWrites.clear();
    for (size_t bindingIndex = 0; bindingIndex < writes.size(); ++bindingIndex)
    {
        const auto& slot = plan.Slots[bindingIndex];
        const auto& write = writes[bindingIndex];
        if (!write.Buffer.IsValid() && !write.Texture.IsValid() && !write.Sampler.IsValid())
            continue;
        DescriptorWrite& out = deviceWrites.emplace_back();
        out.Binding = slot.Binding;
        out.Type = slot.Type;
        if (write.Buffer.IsValid())
        {
            out.Buffer = write.Buffer;
            out.Offset = write.Offset;
            out.Range = write.Range;
        }
        else if (write.Texture.IsValid())
        {
            out.ArrayElement = write.ArrayIndex;
            out.Texture = write.Texture;
            out.Sampler = write.Sampler;
        }
        else
        {
            out.Type = DescriptorType::Sampler;
            out.Sampler = write.Sampler;
        }
    }
    return m_Device.GetOrCreateDescriptorSet(layout, deviceWrites, "MaterialBinder.Set");
}

DescriptorSetHandle MaterialBinder::BuildSetInternal(
    const DescriptorSetMeta& setMeta, const DescriptorBindingPlan& plan, std::span<const ResolvedBinding> writes)
{
    using namespace ::GameEngine::Rendering;
    DescriptorSetDesc desc{};
    if (!FillMaterialSetLayout(setMeta, desc.layout))
        return {};
    desc.transient = true;
    desc.debugName = "MaterialBinder.Set";
    const auto handle = m_Device.CreateDescriptorSet(desc);
    if (!handle.IsValid())
        return {};

    thread_local std::vector<DescriptorSetUpdate> updates;
    updates.clear();
    for (size_t bindingIndex = 0; bindingIndex < writes.size(); ++bindingIndex)
    {
        const auto& slot = plan.Slots[bindingIndex];
        const auto& write = writes[bindingIndex];
        if (write.Buffer.IsValid())
        {
            auto& update = updates.emplace_back();
            update.binding = slot.Binding;
            update.type = slot.Type;
            update.buffers = {write.Buffer};
            if (write.Offset || write.Range)
            {
                update.bufferOffsets = {static_cast<size_t>(write.Offset)};
                update.bufferRanges = {static_cast<size_t>(write.Range)};
            }
        }
        else if (write.Texture.IsValid())
        {
            if (slot.Type == DescriptorType::CombinedImageSampler && write.Sampler.IsValid())
                m_Device.UpdateCombinedImageSamplerBinding(handle, slot.Binding, write.Texture, write.Sampler, write.ArrayIndex);
            else
            {
                auto& update = updates.emplace_back();
                update.binding = slot.Binding;
                update.arrayElement = write.ArrayIndex;
                update.type = slot.Type;
                update.textures = {write.Texture};
                if (write.Sampler.IsValid())
                    update.samplers = {write.Sampler};
            }
        }
        else if (write.Sampler.IsValid())
            m_Device.UpdateSamplerBinding(handle, slot.Binding, write.Sampler);
    }
    if (!updates.empty())
        m_Device.UpdateDescriptorSetBatch(handle, updates);
    return handle;
}

namespace
{
PreparedDrawBindings MakePreparedDraw(Rendering::PipelineHandle pipeline,
                                      std::span<const Rendering::DescriptorSetLayoutId> layouts)
{
    PreparedDrawBindings result{};
    result.Pipeline = pipeline;
    result.LayoutCount = static_cast<uint32_t>(std::min(layouts.size(), result.Layouts.size()));
    std::copy_n(layouts.begin(), result.LayoutCount, result.Layouts.begin());
    return result;
}

bool ShouldBindSet(const Rendering::DescriptorSetMeta& set, uint32_t pipelineSetCount)
{
    return !set.Bindings.empty() && set.Set < kMaxDescriptorSets
        && (pipelineSetCount == 0 || set.Set < pipelineSetCount);
}

void ApplyDynamicRasterState(Rendering::CommandList& cmd, const Rendering::RenderingDeviceCapabilities& caps,
                             const Rendering::DynamicRasterState& state)
{
    if (caps.supportsDynamicRasterState)
    {
        cmd.SetCullMode(state.CullMode);
        cmd.SetFrontFace(state.Winding);
        cmd.SetDepthBiasEnable(state.DepthBiasEnable);
        if (state.DepthBiasEnable)
            cmd.SetDepthBias(state.DepthBiasConstant, state.DepthBiasClamp, state.DepthBiasSlope);
        else
            cmd.SetDepthBias(0.0f, 0.0f, 0.0f);
        if (state.HasDepthOverride)
        {
            cmd.SetDepthTestEnable(state.DepthTestEnable);
            cmd.SetDepthWriteEnable(state.DepthWriteEnable);
            cmd.SetDepthCompareOp(state.DepthCompareOp);
        }
        if (state.HasTopology)
            cmd.SetPrimitiveTopology(state.Topology);
    }
    if (caps.supportsDynamicDepthClamp)
        cmd.SetDepthClampEnable(state.DepthClampEnable);
}
} // namespace

PreparedDrawBindings MaterialBinder::PrepareMaterialForDraw(
    const PassBindingContext& pass, const Material& material, Rendering::PipelineHandle pipeline,
    const Rendering::ShaderMeta* servedMeta, const DrawBindings& draw, uint32_t pipelineSetCount,
    std::span<const Rendering::DescriptorSetLayoutId> pipelineSetLayouts)
{
    GE_CPU_PROFILE_SCOPE("MaterialBinder.PrepareMaterialForDraw");
    if (!pipeline.IsValid())
        return {};
    if (!m_CountSets.load(std::memory_order_relaxed))
        return PrepareMaterialSets(pass, material, pipeline, servedMeta, draw, pipelineSetCount, pipelineSetLayouts);
    const auto prepareBegin = std::chrono::steady_clock::now();
    PreparedDrawBindings prepared =
        PrepareMaterialSets(pass, material, pipeline, servedMeta, draw, pipelineSetCount, pipelineSetLayouts);
    m_SetCounters.PrepareDrawNs.fetch_add(NanosecondsSince(prepareBegin), std::memory_order_relaxed);
    CountOne(m_SetCounters.PrepareDrawCalls);
    return prepared;
}

PreparedDrawBindings MaterialBinder::PrepareMaterialSets(
    const PassBindingContext& pass, const Material& material, Rendering::PipelineHandle pipeline,
    const Rendering::ShaderMeta* servedMeta, const DrawBindings& draw, uint32_t pipelineSetCount,
    std::span<const Rendering::DescriptorSetLayoutId> pipelineSetLayouts)
{
    auto prepared = MakePreparedDraw(pipeline, pipelineSetLayouts);
    const auto* meta = servedMeta ? servedMeta : material.GetShaderMeta().get();
    if (meta)
    {
        for (const auto& set : meta->Sets)
        {
            if (!ShouldBindSet(set, pipelineSetCount))
                continue;
            bool unresolvable = false;
            prepared.Sets[set.Set] = BuildSetForBindingFromMeta(pass, material, set, draw, &unresolvable);
            if (unresolvable)
                return {};
        }
    }
    return prepared;
}

PreparedDrawBindings MaterialBinder::PreparePipelineForDraw(
    const PassBindingContext& pass, Rendering::PipelineHandle pipeline, const Rendering::ShaderMeta& meta,
    const DrawBindings& draw, uint32_t pipelineSetCount,
    std::span<const Rendering::DescriptorSetLayoutId> pipelineSetLayouts)
{
    using namespace ::GameEngine::Rendering;
    if (!pipeline.IsValid())
        return {};
    auto prepared = MakePreparedDraw(pipeline, pipelineSetLayouts);
    for (const auto& setMeta : meta.Sets)
    {
        if (!ShouldBindSet(setMeta, pipelineSetCount))
            continue;
        DescriptorSetHandle setHandle{};
        std::shared_ptr<const DescriptorBindingPlan> scratchPlan;
        const auto& plan = PlanFor(setMeta, scratchPlan);
        if (plan->SetSource == DescriptorBindingPlan::Source::BindlessTextures)
        {
            if (m_Services.Textures().IsBindlessEnabled())
                setHandle = m_Services.Textures().BindlessTextureSet();
        }
        else if (plan->SetSource == DescriptorBindingPlan::Source::MaterialTextures)
        {
            setHandle = m_Services.Textures().DefaultMaterialTextureSet();
        }
        if (!setHandle.IsValid())
            setHandle = BuildPipelineSet(pass, setMeta, *plan, draw);
        prepared.Sets[setMeta.Set] = setHandle;
    }
    return prepared;
}

Rendering::PipelineHandle MaterialBinder::BindPreparedForDraw(
    PassBindingContext& pass, const PreparedDrawBindings& prepared, std::span<const std::byte> pushConstants)
{
    assert(pass.Cmd && "BindPreparedForDraw requires a command list");
    if (!pass.Cmd || !prepared.Pipeline.IsValid())
        return {};
    const bool pipelineChanged = (prepared.Pipeline != pass.CurrentPipeline);
    if (pipelineChanged)
    {
        pass.Cmd->SetPipeline(prepared.Pipeline);
        pass.CurrentPipeline = prepared.Pipeline;
        ++pass.PipelineBinds;
        InvalidateStickyBindsForPipeline(pass, std::span(prepared.Layouts).first(prepared.LayoutCount));
        pass.HasCurrentRasterState = false;
    }
    if (prepared.RasterState.Active &&
        (pipelineChanged || !pass.HasCurrentRasterState || prepared.RasterState != pass.CurrentRasterState))
    {
        ApplyDynamicRasterState(*pass.Cmd, m_Device.GetCapabilities(), prepared.RasterState);
        pass.CurrentRasterState = prepared.RasterState;
        pass.HasCurrentRasterState = true;
    }
    for (uint32_t setIndex = 0; setIndex < kMaxDescriptorSets; ++setIndex)
    {
        const auto handle = prepared.Sets[setIndex];
        if (handle.IsValid() && handle != pass.CurrentSets[setIndex])
        {
            pass.Cmd->BindDescriptorSet(setIndex, handle, prepared.Pipeline);
            pass.CurrentSets[setIndex] = handle;
            ++pass.DescriptorBinds;
        }
    }
    if (!pushConstants.empty())
        pass.Cmd->SetConstants(0, 0, pushConstants.size(), pushConstants.data());
    return prepared.Pipeline;
}

::GameEngine::Rendering::DescriptorSetHandle MaterialBinder::BuildPipelineSet(
    const PassBindingContext& pass,
    const ::GameEngine::Rendering::DescriptorSetMeta& setMeta,
    const DescriptorBindingPlan& plan, const DrawBindings& draw)
{
    using namespace ::GameEngine::Rendering;

    // Kept between calls, as in BuildSetInternal. thread_local because record workers call this at the same time.
    thread_local DescriptorSetDesc dsDesc{};
    MaterialBuilder::FillSetLayout(setMeta, dsDesc.layout);

    // UAB layouts can only come from the persistent pool. The bindless
    // short-circuit upstream catches the engine's canonical case; this is a
    // defensive guard mirroring BuildSetInternal.
    const bool needsUpdateAfterBind = std::any_of(
        dsDesc.layout.bindings.begin(), dsDesc.layout.bindings.end(),
        [](const DescriptorBinding& b) {
            return (b.flags & kDescriptorBindingUpdateAfterBind) != 0;
        });
    if (needsUpdateAfterBind)
        return {};

    dsDesc.transient = true;
    dsDesc.debugName = "MaterialBinder.PipelineSet";
    dsDesc.poolFlags = DescriptorPoolFlags::None;
    auto handle = m_Device.CreateDescriptorSet(dsDesc);
    if (!handle.IsValid())
        return {};

    // Each preparation thread reuses its own descriptor-update storage.
    thread_local std::vector<DescriptorSetUpdate> updates;
    updates.clear();
    updates.reserve(setMeta.Bindings.size());

    for (size_t bindingIndex = 0; bindingIndex < plan.Slots.size(); ++bindingIndex)
    {
        const auto& binding = setMeta.Bindings[bindingIndex];
        const auto& slot = plan.Slots[bindingIndex];
        const StringId nameId = slot.NameId;
        const DescriptorType type = slot.Type;

        switch (type)
        {
            case DescriptorType::UniformBuffer:
            case DescriptorType::StorageBuffer:
            {
                if (const auto* entry = FindDrawBuffer(draw, nameId);
                    entry && entry->Buffer.IsValid())
                {
                    DescriptorSetUpdate update{};
                    update.binding = binding.Binding;
                    update.type    = type;
                    update.buffers = {entry->Buffer};
                    if (entry->Offset != 0 || entry->Range != 0)
                    {
                        update.bufferOffsets = {static_cast<size_t>(entry->Offset)};
                        update.bufferRanges  = {static_cast<size_t>(entry->Range)};
                    }
                    updates.push_back(std::move(update));
                    break;
                }
                if (const auto* entry = FindPassBuffer(pass.PassResources, nameId);
                    entry && entry->Buffer.IsValid())
                {
                    DescriptorSetUpdate update{};
                    update.binding = binding.Binding;
                    update.type    = type;
                    update.buffers = {entry->Buffer};
                    if (entry->Offset != 0 || entry->Range != 0)
                    {
                        update.bufferOffsets = {static_cast<size_t>(entry->Offset)};
                        update.bufferRanges  = {static_cast<size_t>(entry->Range)};
                    }
                    updates.push_back(std::move(update));
                    break;
                }
                WarnUnresolvedPipelineBinding(setMeta, binding, "buffer");
                break;
            }
            case DescriptorType::CombinedImageSampler:
            {
                if (const auto* entry = FindDrawTexture(draw, nameId);
                    entry && entry->Texture.IsValid() && entry->Sampler.IsValid())
                {
                    m_Device.UpdateCombinedImageSamplerBinding(
                        handle, binding.Binding, entry->Texture, entry->Sampler, entry->ArrayIndex);
                    break;
                }
                if (const auto* entry = FindPassTexture(pass.PassResources, nameId);
                    entry && entry->Texture.IsValid() && entry->Sampler.IsValid())
                {
                    m_Device.UpdateCombinedImageSamplerBinding(
                        handle, binding.Binding, entry->Texture, entry->Sampler);
                    break;
                }
                WarnUnresolvedPipelineBinding(setMeta, binding, "texture");
                break;
            }
            case DescriptorType::Texture:
            {
                if (const auto* entry = FindDrawTexture(draw, nameId); entry && entry->Texture.IsValid())
                {
                    m_Device.UpdateImageBinding(handle, binding.Binding, entry->Texture, entry->ArrayIndex);
                    break;
                }
                if (const auto* entry = FindPassTexture(pass.PassResources, nameId); entry && entry->Texture.IsValid())
                {
                    m_Device.UpdateImageBinding(handle, binding.Binding, entry->Texture);
                    break;
                }
                WarnUnresolvedPipelineBinding(setMeta, binding, "texture");
                break;
            }
            case DescriptorType::Sampler:
            {
                if (const auto* entry = FindDrawTexture(draw, nameId); entry && entry->Sampler.IsValid())
                {
                    m_Device.UpdateSamplerBinding(handle, binding.Binding, entry->Sampler);
                    break;
                }
                if (const auto* entry = FindPassTexture(pass.PassResources, nameId); entry && entry->Sampler.IsValid())
                {
                    m_Device.UpdateSamplerBinding(handle, binding.Binding, entry->Sampler);
                    break;
                }
                WarnUnresolvedPipelineBinding(setMeta, binding, "sampler");
                break;
            }
            case DescriptorType::AccelerationStructure:
                // No pipeline-set provider exists for acceleration structures.
                WarnUnresolvedPipelineBinding(setMeta, binding, "acceleration structure");
                break;
            default:
                break;
        }
    }

    if (!updates.empty())
        m_Device.UpdateDescriptorSetBatch(handle, updates);

    return handle;
}

} // namespace GameEngine::Engine::Renderer
