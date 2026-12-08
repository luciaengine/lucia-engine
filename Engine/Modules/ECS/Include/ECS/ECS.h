#pragma once

#include "ECS/Component/ComponentTypeName.h"
#include "JobSystem/TaskHandle.h"
#include "JobSystem/TaskTypes.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Logger/Logger.h"
#include "Types.h"

#include <algorithm>
#include <cassert>
#include <array>
#include <atomic>
#include <bit>
#include <concepts>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <ranges>
#include <shared_mutex>
#include <span>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#ifdef ECS_SIMD_ENABLED
#ifdef ECS_SIMD_ARM64
#include <arm_neon.h>
#elif defined(ECS_SIMD_X64)
#include <immintrin.h>
#endif
#endif

namespace GameEngine
{

// Use fully qualified JobSystem types to avoid conflicts

namespace ECS
{

// Forward declarations
class World;
class Archetype;
template <typename T>
class ComponentHandle;

// Concepts for component validation
template <typename T>
concept Component = std::is_trivially_copyable_v<T> &&
                    std::is_standard_layout_v<T> &&
                    !std::is_pointer_v<T>;

template <typename T>
concept System = requires(T t) {
    { t.update(std::declval<World&>(), 0.0f) } -> std::same_as<void>;
};

// Type aliases
//
// ComponentTypeId is the consteval Hash64 of the normalized type name
// (see ComponentTypeName.h). Explicit uint64_t — must not narrow to size_t,
// which is 32-bit on some ARM targets.
using ComponentTypeId = std::uint64_t;

// The entity handle width is decided here and nowhere else. GE_ENTITY_HANDLE_64 (the CMake option of
// the same name) selects two 32-bit words; the default is one 32-bit word. Code outside this header
// uses EntityHandle, its Index and Version, EntityId (the packed form) and the limits below, never a
// literal width.
#if GE_ENTITY_HANDLE_64
using EntityId = uint64;      // The packed handle: the index in the low 32 bits, the version in the high 32 bits.
using EntityIndex = uint32;
using EntityVersion = uint32;
// The indices 0 to kMaxEntities - 1. The all-ones index belongs to the null handle and is never issued.
inline constexpr std::size_t kMaxEntities = 0xFFFF'FFFFu;
// The slot record keeps bit 31 of its version word for `alive`.
inline constexpr EntityVersion kMaxEntityVersion = 0x7FFF'FFFFu;
#else
using EntityId = uint32;      // The packed handle: the index in the low 20 bits, the version in the high 12 bits.
using EntityIndex = uint32;
using EntityVersion = uint16;
inline constexpr uint32 kEntityIndexBits = 20;
// The indices 0 to kMaxEntities - 1. Slot kMaxEntities - 1 issues versions up to kMaxEntityVersion - 1,
// because its last version is the null handle.
inline constexpr std::size_t kMaxEntities = std::size_t{1} << kEntityIndexBits;
inline constexpr EntityVersion kMaxEntityVersion = 0xFFF;
#endif

// A slot issues the versions 1 to kMaxEntityVersion. After its last version the slot retires and never
// returns to the free list, so a version never wraps.
inline constexpr EntityVersion kFirstEntityVersion = 1;

// Constants
inline constexpr std::size_t kChunkSize = 16 * 1024; // 16KB chunks for cache efficiency
inline constexpr std::size_t kCacheLineSize = 64;
// The packed form of the null handle EntityHandle{}: all bits set in both widths.
inline constexpr EntityId kInvalidEntity = std::numeric_limits<EntityId>::max();
// An index that no slot has: World uses it for "no slot".
inline constexpr EntityIndex kInvalidEntityIndex = std::numeric_limits<EntityIndex>::max();

// Two-level entity location within an ArchetypeTable.
// ChunkIndex identifies the 16KB chunk; IndexInChunk is the slot within it.
struct EntityLocation
{
    uint32_t ChunkIndex = 0;
    uint32_t IndexInChunk = 0;
};

// Reference to an entity of a world: the slot index and the version of the slot that issued it.
// A raw number is not a handle: Bits() and FromBits() are the only ways across an interface.
// EntityHandle{} is the null handle; all its bits are set.
struct EntityHandle
{
#if GE_ENTITY_HANDLE_64
    EntityIndex Index = std::numeric_limits<EntityIndex>::max();     // The slot in the world's entity table.
    EntityVersion Version = std::numeric_limits<EntityVersion>::max(); // The version of the slot that issued it.
#else
    uint32 Index : kEntityIndexBits = (1u << kEntityIndexBits) - 1u;
    uint32 Version : 32 - kEntityIndexBits = kMaxEntityVersion;
#endif

    constexpr EntityHandle() = default;
    constexpr EntityHandle(EntityIndex index, EntityVersion version) : Index(index), Version(version) {}

    static constexpr EntityHandle Invalid()
    {
        return EntityHandle();
    }

    /// The packed handle, for an interface, a hash, a map key or a sort key. The order of the values is
    /// the order of the handles.
    constexpr EntityId Bits() const
    {
#if GE_ENTITY_HANDLE_64
        return EntityId{Index} | (EntityId{Version} << 32);
#else
        return EntityId{Index} | (EntityId{Version} << kEntityIndexBits);
#endif
    }

    /// The handle whose Bits() is `bits`, for a value that comes back from an interface. The result is
    /// not checked against a world: World::IsValid tells whether the entity is alive.
    static constexpr EntityHandle FromBits(EntityId bits)
    {
#if GE_ENTITY_HANDLE_64
        return EntityHandle(static_cast<EntityIndex>(bits), static_cast<EntityVersion>(bits >> 32));
#else
        return EntityHandle(bits & ((1u << kEntityIndexBits) - 1u),
                            static_cast<EntityVersion>(bits >> kEntityIndexBits));
#endif
    }

    // False only for the null handle. A valid handle can name a dead entity: see World::IsValid.
    constexpr bool IsValid() const
    {
        return Bits() != kInvalidEntity;
    }
    constexpr operator bool() const
    {
        return IsValid();
    }

    friend constexpr bool operator==(EntityHandle a, EntityHandle b)
    {
        return a.Bits() == b.Bits();
    }
    friend constexpr bool operator<(EntityHandle a, EntityHandle b)
    {
        return a.Bits() < b.Bits();
    }
};
static_assert(sizeof(EntityHandle) == sizeof(EntityId) && alignof(EntityHandle) == 4,
    "EntityHandle is one 32-bit word, or two with GE_ENTITY_HANDLE_64");
static_assert(std::endian::native == std::endian::little, "EntityHandle::Bits() reads the index in the low bits");
static_assert(!EntityHandle{}.IsValid() && EntityHandle{}.Bits() == kInvalidEntity);
static_assert(EntityHandle::FromBits(EntityHandle(kMaxEntities - 1, kMaxEntityVersion - 1).Bits())
              == EntityHandle(kMaxEntities - 1, kMaxEntityVersion - 1));

// Hash support for EntityHandle
struct EntityHandleHash
{
    std::size_t operator()(const EntityHandle& handle) const
    {
        return std::hash<EntityId>{}(handle.Bits());
    }
};

// Forward declaration so Command::addComponent can call GetComponentTypeId<T>().
// Definition is below — consteval, returns the 64-bit Hash64 of the normalized type name.
template <Component T>
consteval ComponentTypeId GetComponentTypeId();

// Small-buffer-optimized storage for command component data.
// Avoids heap allocation for components <= kInlineCapacity bytes (covers ~99% of components).
class CommandData
{
    static constexpr size_t kInlineCapacity = 64;

    alignas(16) std::byte m_Inline[kInlineCapacity];
    std::byte* m_Heap = nullptr;
    uint32_t m_Size = 0;

  public:
    CommandData() = default;
    ~CommandData() { delete[] m_Heap; }

    CommandData(CommandData&& other) noexcept
        : m_Heap(other.m_Heap), m_Size(other.m_Size)
    {
        if (other.m_Heap)
        {
            other.m_Heap = nullptr;
        }
        else
        {
            std::memcpy(m_Inline, other.m_Inline, other.m_Size);
        }
        other.m_Size = 0;
    }

    CommandData& operator=(CommandData&& other) noexcept
    {
        if (this != &other)
        {
            delete[] m_Heap;
            m_Heap = other.m_Heap;
            m_Size = other.m_Size;
            if (other.m_Heap)
            {
                other.m_Heap = nullptr;
            }
            else
            {
                std::memcpy(m_Inline, other.m_Inline, other.m_Size);
            }
            other.m_Size = 0;
        }
        return *this;
    }

    CommandData(const CommandData&) = delete;
    CommandData& operator=(const CommandData&) = delete;

    void Assign(const void* data, size_t size)
    {
        delete[] m_Heap;
        m_Heap = nullptr;
        m_Size = static_cast<uint32_t>(size);
        if (size <= kInlineCapacity)
        {
            std::memcpy(m_Inline, data, size);
        }
        else
        {
            m_Heap = new std::byte[size];
            std::memcpy(m_Heap, data, size);
        }
    }

    const std::byte* Data() const { return m_Heap ? m_Heap : m_Inline; }
    size_t Size() const { return m_Size; }
    bool Empty() const { return m_Size == 0; }
};

// Command types for deferred operations
struct Command
{
    enum Type
    {
        CREATE_ENTITY,
        DESTROY_ENTITY,
        ADD_COMPONENT,
        REMOVE_COMPONENT,
        SET_COMPONENT,
        // World::SetEntityEnabledImmediate at flush: the same single move as an
        // immediate switch, so a queued switch keeps the derived tag exactly
        // where an immediate one would (see SetEntityEnabledImmediate).
        SET_ENTITY_ENABLED,
        // World::SetComponentBytesFromScriptImmediate at flush: a script's write merges with
        // the component's value at that point, not at the time it was queued.
        SET_COMPONENT_FROM_SCRIPT
    };

    Type type;
    EntityHandle entity;
    ComponentTypeId componentType = 0;
    CommandData componentData;
    bool entityEnabled = false; // SET_ENTITY_ENABLED only

    template <Component T>
    static Command addComponent(EntityHandle entity, const T& component)
    {
        Command cmd;
        cmd.type = ADD_COMPONENT;
        cmd.entity = entity;
        cmd.componentType = GetComponentTypeId<T>();
        cmd.componentData.Assign(&component, sizeof(T));
        return cmd;
    }
};

template <Component T>
consteval ComponentTypeId GetComponentTypeId()
{
    // Compile-time 64-bit FNV-1a of the normalized type name. Cross-DLL and
    // cross-platform stable by construction (no allocator, no shared state).
    // MSVC, clang-cl and clang agree on the normalized name byte-for-byte;
    // Tests/ECS/ComponentTypeNameTest.cpp pins that equality.
    return ComponentTypeHash<T>();
}

// Archetype signature: sorted ascending list of component IDs. Sole signature
// type after Phase 1b — the pre-existing DenseSignature bitset was capped at
// 1024 IDs and is replaced by an alias to this class (below) so that 64-bit
// consteval hashes can flow through unchanged.
class ComponentSignature
{
  private:
    std::vector<ComponentTypeId> components;
    mutable std::size_t cachedHash = 0;

  public:
    void Add(ComponentTypeId id)
    {
        // Sorted insert; skip if already present.
        auto it = std::lower_bound(components.begin(), components.end(), id);
        if (it == components.end() || *it != id)
        {
            components.insert(it, id);
            cachedHash = 0;
        }
    }

    void Remove(ComponentTypeId id)
    {
        auto it = std::lower_bound(components.begin(), components.end(), id);
        if (it != components.end() && *it == id)
        {
            components.erase(it);
            cachedHash = 0;
        }
    }

    void Clear()
    {
        components.clear();
        cachedHash = 0;
    }

    bool Contains(ComponentTypeId id) const
    {
        return std::binary_search(components.begin(), components.end(), id);
    }

    // True iff every component in `required` is also in this signature.
    // Sorted-merge two-pointer: O(N + M).
    bool ContainsAll(const ComponentSignature& required) const
    {
        auto a = components.begin();
        const auto aEnd = components.end();
        for (auto id : required.components)
        {
            while (a != aEnd && *a < id) ++a;
            if (a == aEnd || *a != id) return false;
        }
        return true;
    }

    // True iff this signature and `other` share at least one component.
    // Sorted-merge two-pointer: O(N + M).
    bool Intersects(const ComponentSignature& other) const
    {
        auto a = components.begin();
        auto b = other.components.begin();
        const auto aEnd = components.end();
        const auto bEnd = other.components.end();
        while (a != aEnd && b != bEnd)
        {
            if (*a == *b) return true;
            if (*a < *b) ++a;
            else ++b;
        }
        return false;
    }

    // Add every component in `other` to this signature. Idempotent per id.
    void UnionInPlace(const ComponentSignature& other)
    {
        for (auto id : other.components) Add(id);
    }

    std::size_t Hash() const
    {
        if (cachedHash == 0)
        {
            for (auto id : components)
            {
                cachedHash ^= id + 0x9e3779b9 + (cachedHash << 6) + (cachedHash >> 2);
            }
            if (cachedHash == 0) cachedHash = 1; // reserve 0 as "uncached" sentinel
        }
        return cachedHash;
    }

    bool operator==(const ComponentSignature& other) const
    {
        return components == other.components;
    }

    bool operator!=(const ComponentSignature& other) const
    {
        return components != other.components;
    }

    const std::vector<ComponentTypeId>& GetComponents() const
    {
        return components;
    }
};

// Pre-Phase-1b code used a fixed-size 1024-bit `DenseSignature` bitset for fast
// archetype matching. That worked for allocator-assigned small IDs but cannot
// hold 64-bit consteval hashes. We retain the name as an alias to keep typed
// scheduler and hook members (`JobDesc::ReadSet`, `m_AddHookSignature`, etc.)
// and the few remaining non-renamed `DenseSignature` locals readable; new code
// should prefer `ComponentSignature` directly.
using DenseSignature = ComponentSignature;

struct ComponentSignatureHash
{
    std::size_t operator()(const ComponentSignature& sig) const
    {
        return sig.Hash();
    }
};

namespace Detail
{
template <Component... Cs>
ComponentSignature BuildSignature()
{
    ComponentSignature signature;
    (signature.Add(GetComponentTypeId<Cs>()), ...);
    // Hash() caches lazily in a mutable member. Computing it here, while the shared static is
    // built, leaves the query threads that key the World's match cache on it only reading it.
    signature.Hash();
    return signature;
}
} // namespace Detail

// The sorted id set of a component pack, built once per instantiation and
// shared by every caller that names that pack. A pack is fixed at compile time,
// so its signature is a constant: a caller holds a reference to this one instead
// of filling a fresh ComponentSignature and paying its vector growth.
template <Component... Cs>
const ComponentSignature& SignatureOf()
{
    static const ComponentSignature signature = Detail::BuildSignature<Cs...>();
    return signature;
}

// The archetype match a query resolves to. Every member points at a signature
// owned elsewhere — the per-instantiation constants a Query<Ts...> holds, or
// the shared SignatureOf<> of a filter's type pack — so building one allocates
// nothing. A null member is no filter at all.
struct ArchetypeFilter
{
    // Components an archetype must have (Read<>/Write<> parameters).
    const ComponentSignature* Required = nullptr;
    // With<>: further components an archetype must have.
    const ComponentSignature* Include = nullptr;
    // Without<>: components an archetype must not have.
    const ComponentSignature* Exclude = nullptr;
    // The enable-state tags that take an archetype out of this query: the two
    // entity-activity tags plus ComponentDisabled<T> per required T. Null when
    // the query opted in with IncludeDisabled().
    const ComponentSignature* DisabledExclude = nullptr;
    // IncludeDisabled<T...>(): the ComponentDisabled<T> ids of the types the
    // query opted back in. Entity activity is never in here, so a per-type
    // opt-in still skips inactive entities.
    const ComponentSignature* DisabledInclude = nullptr;

    // True if an archetype with `signature` belongs to the query: it contains all
    // of Required and Include, shares no component with Exclude, and carries none
    // of DisabledExclude except the tags DisabledInclude names back in.
    bool Matches(const ComponentSignature& signature) const
    {
        if (Required != nullptr && !signature.ContainsAll(*Required))
            return false;
        if (Include != nullptr && !signature.ContainsAll(*Include))
            return false;
        if (Exclude != nullptr && signature.Intersects(*Exclude))
            return false;
        return !CarriesExcludedEnableStateTag(signature);
    }

  private:
    // The enable-state half of the match. The common shape — exclude by default,
    // nothing opted back in — is one Intersects against a signature the query
    // instantiation owns; the per-type opt-in walks the (tiny) exclude set so an
    // opted-in tag stops rejecting while entity activity still does.
    bool CarriesExcludedEnableStateTag(const ComponentSignature& signature) const
    {
        if (DisabledExclude == nullptr)
            return false;
        if (DisabledInclude == nullptr)
            return signature.Intersects(*DisabledExclude);
        for (ComponentTypeId id : DisabledExclude->GetComponents())
        {
            if (signature.Contains(id) && !DisabledInclude->Contains(id))
                return true;
        }
        return false;
    }
};

// Entity metadata for efficient lookups.
// Stores a two-level {chunkIndex, indexInChunk} that locates the entity
// inside the archetype's colocated ArchetypeTable.
struct EntityMetadata
{
#if GE_ENTITY_HANDLE_64
    // A 16 KB chunk holds at most 2,048 rows of 8-byte handles; an archetype holds 524,288 chunks.
    static constexpr uint32_t kMaxChunkIndex = (1u << 19) - 1u;
    static constexpr uint32_t kMaxIndexInChunk = (1u << 12) - 1u;
    Archetype* archetype = nullptr;
    uint32_t version : 31 = 0;      // kMaxEntityVersion fits in 31 bits.
    uint32_t alive : 1 = 0;
    uint32_t chunkIndex : 19 = 0;   // Which 16KB chunk in the table
    uint32_t indexInChunk : 12 = 0; // Slot within that chunk
    uint32_t onFreeList : 1 = 0;    // The index is in World's free list
#else
    static constexpr uint32_t kMaxChunkIndex = UINT16_MAX;
    static constexpr uint32_t kMaxIndexInChunk = UINT16_MAX;
    Archetype* archetype = nullptr; // 8 bytes
    uint16_t chunkIndex = 0;       // Which 16KB chunk in the table (max 65535)
    uint16_t indexInChunk = 0;     // Slot within that chunk (max 65535, typical ~200)
    EntityVersion version = 0;     // 2 bytes
    bool alive = false;            // 1 byte
    bool onFreeList = false;       // 1 byte (16 bytes total): the index is in World's free list
#endif

    EntityLocation GetLocation() const { return {chunkIndex, indexInChunk}; }
    void SetLocation(const EntityLocation& loc)
    {
        assert(loc.ChunkIndex <= kMaxChunkIndex && "ChunkIndex overflow: the archetype exceeds its chunk limit");
        assert(loc.IndexInChunk <= kMaxIndexInChunk && "IndexInChunk overflow: the chunk exceeds its row limit");
        chunkIndex = static_cast<decltype(chunkIndex)>(loc.ChunkIndex);
        indexInChunk = static_cast<decltype(indexInChunk)>(loc.IndexInChunk);
    }
    void SetLocation(uint32_t ci, uint32_t ii)
    {
        SetLocation(EntityLocation{ci, ii});
    }
};
static_assert(sizeof(EntityMetadata) == sizeof(Archetype*) + 8, "EntityMetadata must stay pointer + 8 bytes");


} // namespace ECS
} // namespace GameEngine
