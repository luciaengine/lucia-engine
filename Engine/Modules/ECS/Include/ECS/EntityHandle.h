#pragma once

#include "Types.h"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>

namespace GameEngine::ECS
{

// The entity handle width is decided in this header. GE_ENTITY_HANDLE_64 (the CMake option of the same
// name) selects two 32-bit words; the default is one 32-bit word. ECS.h picks the World's slot record by
// the same switch. Other code uses EntityHandle, its Index and Version, EntityId (the packed form) and
// the limits below, never a literal width.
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

// The packed form of the null handle EntityHandle{}: all bits set in both widths.
inline constexpr EntityId kInvalidEntity = std::numeric_limits<EntityId>::max();
// An index that no slot has: World uses it for "no slot".
inline constexpr EntityIndex kInvalidEntityIndex = std::numeric_limits<EntityIndex>::max();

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

} // namespace GameEngine::ECS
