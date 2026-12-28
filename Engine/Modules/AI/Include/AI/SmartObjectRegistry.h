#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Types/FlatMap.h"
#include "Types/StringId.h"
#include "Types/Types.h"

#include <limits>
#include <mutex>
#include <span>
#include <vector>

namespace GameEngine::AI
{

using SmartObjectId = uint64;
using SmartObjectTag = StringId;

inline constexpr SmartObjectId kInvalidSmartObjectId = 0u;
inline constexpr uint32 kAnySmartObjectSlotType = std::numeric_limits<uint32>::max();

/// Reservation lifecycle of one interaction slot on a smart object.
enum class SmartObjectSlotState : uint8
{
    Free = 0,
    Reserved = 1,
    Occupied = 2,
    Cooldown = 3,
};

/// Generational handle addressing one slot on a registered smart object.
/// Each state transition bumps Generation so stale handles cannot double-claim or release newer reservations.
struct SmartObjectSlotHandle
{
    SmartObjectId ObjectId = kInvalidSmartObjectId;
    uint32 SlotIndex = 0u;
    uint32 Generation = 0u;

    bool IsValid() const { return ObjectId != kInvalidSmartObjectId && Generation != 0u; }
    bool operator==(const SmartObjectSlotHandle& other) const = default;
};

/// Authored definition of one typed interaction slot relative to its smart object's transform.
struct SmartObjectSlotDef
{
    uint32 SlotType = 0u;
    Mathematics::Vector3 LocalOffset{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 LocalFacing{0.0f, 0.0f, 1.0f};
    /// Tags required on the actor to use this slot (empty matches any actor).
    std::vector<SmartObjectTag> InteractionTags;
    /// Delay in seconds after release or timeout before the slot returns to Free.
    float32 EntryCooldownSeconds = 0.0f;
    /// Timeout in seconds while Reserved before the claim expires (0 disables timeout).
    float32 ReservationTimeoutSeconds = 10.0f;
    /// Maximum occupation duration in seconds while Occupied (0 disables timeout).
    float32 MaxUseDurationSeconds = 0.0f;
    /// Higher priority wins over equal-distance slots during spatial lookup.
    float32 Priority = 0.0f;
};

/// Spatial query filter for finding smart object slots matching actor capabilities and desired tags.
struct SmartObjectQuery
{
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    float32 MaxRadius = 50.0f;
    /// Tags the actor possesses; every tag required by a slot's InteractionTags must appear here.
    std::span<const SmartObjectTag> ActorTags;
    /// Tags the caller requires the smart object or slot to provide.
    std::span<const SmartObjectTag> RequiredTags;
    uint32 RequiredSlotType = kAnySmartObjectSlotType;
    bool RequireFree = true;
    uint32 MaxResults = 0u; // 0 returns all matches.
};

/// World-space match returned by SmartObjectRegistry queries and atomic ClaimBestSlot.
struct SmartObjectSlotMatch
{
    SmartObjectSlotHandle Handle;
    uint64 OwnerEntityId = 0u;
    uint32 SlotType = 0u;
    Mathematics::Vector3 WorldPosition{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 WorldFacing{0.0f, 0.0f, 1.0f};
    float32 Distance = 0.0f;
    float32 Priority = 0.0f;
};

struct SmartObjectSlotStatus
{
    SmartObjectSlotState State = SmartObjectSlotState::Free;
    uint64 ClaimedByActorId = 0u;
    uint32 Generation = 0u;
    float32 RemainingStateTime = 0.0f;
};

/// Thread-safe registry of world interaction objects and atomic slot reservations.
/// All public methods synchronize access via an internal mutex so claim/release transitions are race-free.
class SmartObjectRegistry
{
public:
    SmartObjectId RegisterObject(uint64 ownerEntityId,
                                 const Mathematics::Vector3& position,
                                 const Mathematics::Quaternion& rotation,
                                 std::span<const SmartObjectSlotDef> slots,
                                 std::span<const SmartObjectTag> objectTags = {});

    bool UpdateObjectTransform(SmartObjectId objectId,
                               const Mathematics::Vector3& position,
                               const Mathematics::Quaternion& rotation);

    bool UnregisterObject(SmartObjectId objectId);
    /// Deterministically removes all objects owned by `ownerEntityId`. Returns number of objects removed.
    uint32 UnregisterByOwner(uint64 ownerEntityId);

    bool IsObjectRegistered(SmartObjectId objectId) const;
    size_t GetObjectCount() const;

    /// Returns matching slots sorted by descending priority, ascending distance, ObjectId, and SlotIndex.
    std::vector<SmartObjectSlotMatch> FindSlots(const SmartObjectQuery& query) const;
    bool FindBestSlot(const SmartObjectQuery& query, SmartObjectSlotMatch& outMatch) const;

    /// Atomically transitions a Free slot to Reserved and returns the bumped handle in `outClaimedHandle`.
    bool ClaimSlot(SmartObjectSlotHandle handle,
                   uint64 actorId,
                   SmartObjectSlotHandle& outClaimedHandle,
                   float32 overrideTimeoutSeconds = -1.0f);

    /// Atomically locates and claims the best matching Free slot under a single lock acquisition.
    bool ClaimBestSlot(const SmartObjectQuery& query,
                       uint64 actorId,
                       SmartObjectSlotMatch& outClaimedMatch,
                       float32 overrideTimeoutSeconds = -1.0f);

    /// Transitions a Reserved slot owned by `actorId` into Occupied.
    bool BeginUse(SmartObjectSlotHandle claimedHandle, uint64 actorId);

    /// Releases a Reserved or Occupied slot owned by `actorId`, entering Cooldown if configured.
    bool ReleaseSlot(SmartObjectSlotHandle claimedHandle, uint64 actorId);

    /// Forces a non-Free slot back to Free (or Cooldown if configured), bumping its generation.
    bool ForceReleaseSlot(SmartObjectSlotHandle handle, bool skipCooldown = true);

    /// Deterministically releases every slot currently claimed or occupied by `actorId`.
    uint32 ReleaseAllByActor(uint64 actorId);

    /// Advances reservation, occupation, and cooldown timers deterministically.
    /// Returns the number of slots whose reservation or occupation timed out during this step.
    uint32 Update(float32 deltaTime, std::vector<SmartObjectSlotHandle>* outExpired = nullptr);

    bool GetSlotStatus(SmartObjectSlotHandle handle, SmartObjectSlotStatus& outStatus) const;
    void Clear();

private:
    struct SlotEntry
    {
        SmartObjectSlotDef Def;
        SmartObjectSlotState State = SmartObjectSlotState::Free;
        uint64 ClaimedByActorId = 0u;
        uint32 Generation = 1u;
        float32 RemainingStateTime = 0.0f;
    };

    struct ObjectEntry
    {
        SmartObjectId Id = kInvalidSmartObjectId;
        uint64 OwnerEntityId = 0u;
        Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
        Mathematics::Quaternion Rotation;
        std::vector<SmartObjectTag> ObjectTags;
        std::vector<SlotEntry> Slots;
    };

    static bool ContainsTag(std::span<const SmartObjectTag> tags, SmartObjectTag tag);
    static bool SlotMatchesQuery(const ObjectEntry& object, const SlotEntry& slot, const SmartObjectQuery& query);
    static void TransitionAfterRelease(SlotEntry& slot, bool skipCooldown);
    static SmartObjectSlotMatch MakeMatch(const ObjectEntry& object, uint32 slotIndex, const Mathematics::Vector3& origin);
    std::vector<SmartObjectSlotMatch> FindSlotsLocked(const SmartObjectQuery& query) const;

    mutable std::mutex m_Mutex;
    SmartObjectId m_NextObjectId = 1u;
    FlatMap<SmartObjectId, ObjectEntry> m_Objects;
};

} // namespace GameEngine::AI
