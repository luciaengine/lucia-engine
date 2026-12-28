#include "AI/SmartObjectRegistry.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace GameEngine::AI
{
namespace
{

constexpr float32 kDistanceTieEpsilon = 1.0e-5f;

Mathematics::Quaternion SafeNormalize(const Mathematics::Quaternion& rotation)
{
    const auto& g = rotation.GetGLM();
    const float32 lenSq = g.w * g.w + g.x * g.x + g.y * g.y + g.z * g.z;
    return (lenSq > 1.0e-12f) ? rotation.Normalized() : Mathematics::Quaternion::Identity();
}

uint32 NextGeneration(uint32 current)
{
    const uint32 next = current + 1u;
    return (next == 0u) ? 1u : next;
}

} // namespace

bool SmartObjectRegistry::ContainsTag(std::span<const SmartObjectTag> tags, SmartObjectTag tag)
{
    for (SmartObjectTag entry : tags)
    {
        if (entry == tag)
            return true;
    }
    return false;
}

bool SmartObjectRegistry::SlotMatchesQuery(const ObjectEntry& object,
                                           const SlotEntry& slot,
                                           const SmartObjectQuery& query)
{
    if (query.RequireFree && slot.State != SmartObjectSlotState::Free)
        return false;
    if (query.RequiredSlotType != kAnySmartObjectSlotType && slot.Def.SlotType != query.RequiredSlotType)
        return false;

    // Actor must possess every tag required to interact with this slot.
    for (SmartObjectTag requiredBySlot : slot.Def.InteractionTags)
    {
        if (requiredBySlot == 0u)
            continue;
        if (!ContainsTag(query.ActorTags, requiredBySlot))
            return false;
    }

    // Object or slot must provide every tag requested by the caller.
    for (SmartObjectTag requested : query.RequiredTags)
    {
        if (requested == 0u)
            continue;
        if (!ContainsTag(object.ObjectTags, requested) && !ContainsTag(slot.Def.InteractionTags, requested))
            return false;
    }
    return true;
}

void SmartObjectRegistry::TransitionAfterRelease(SlotEntry& slot, bool skipCooldown)
{
    slot.ClaimedByActorId = 0u;
    slot.Generation = NextGeneration(slot.Generation);
    if (!skipCooldown && slot.Def.EntryCooldownSeconds > 0.0f)
    {
        slot.State = SmartObjectSlotState::Cooldown;
        slot.RemainingStateTime = slot.Def.EntryCooldownSeconds;
    }
    else
    {
        slot.State = SmartObjectSlotState::Free;
        slot.RemainingStateTime = 0.0f;
    }
}

SmartObjectSlotMatch SmartObjectRegistry::MakeMatch(const ObjectEntry& object,
                                                    uint32 slotIndex,
                                                    const Mathematics::Vector3& origin)
{
    const SlotEntry& slot = object.Slots[slotIndex];
    const Mathematics::Vector3 worldPos = object.Position + object.Rotation.Rotate(slot.Def.LocalOffset);
    const Mathematics::Vector3 worldFacing = object.Rotation.Rotate(slot.Def.LocalFacing).NormalizeOr({0.0f, 0.0f, 1.0f});

    SmartObjectSlotMatch match;
    match.Handle = SmartObjectSlotHandle{object.Id, slotIndex, slot.Generation};
    match.OwnerEntityId = object.OwnerEntityId;
    match.SlotType = slot.Def.SlotType;
    match.WorldPosition = worldPos;
    match.WorldFacing = worldFacing;
    match.Distance = (worldPos - origin).Length();
    match.Priority = slot.Def.Priority;
    return match;
}

std::vector<SmartObjectSlotMatch> SmartObjectRegistry::FindSlotsLocked(const SmartObjectQuery& query) const
{
    std::vector<SmartObjectSlotMatch> matches;
    const float32 maxRadius = std::max(query.MaxRadius, 0.0f);
    const float32 maxRadiusSq = maxRadius * maxRadius;

    for (const auto& [objectId, object] : m_Objects)
    {
        for (uint32 slotIndex = 0u; slotIndex < static_cast<uint32>(object.Slots.size()); ++slotIndex)
        {
            const SlotEntry& slot = object.Slots[slotIndex];
            if (!SlotMatchesQuery(object, slot, query))
                continue;

            const Mathematics::Vector3 worldPos = object.Position + object.Rotation.Rotate(slot.Def.LocalOffset);
            const float32 distSq = (worldPos - query.Position).LengthSquared();
            if (distSq > maxRadiusSq)
                continue;

            matches.push_back(MakeMatch(object, slotIndex, query.Position));
        }
    }

    std::sort(matches.begin(), matches.end(),
              [](const SmartObjectSlotMatch& a, const SmartObjectSlotMatch& b) {
                  if (std::abs(a.Priority - b.Priority) > kDistanceTieEpsilon)
                      return a.Priority > b.Priority;
                  if (std::abs(a.Distance - b.Distance) > kDistanceTieEpsilon)
                      return a.Distance < b.Distance;
                  if (a.Handle.ObjectId != b.Handle.ObjectId)
                      return a.Handle.ObjectId < b.Handle.ObjectId;
                  return a.Handle.SlotIndex < b.Handle.SlotIndex;
              });

    if (query.MaxResults > 0u && matches.size() > query.MaxResults)
        matches.resize(query.MaxResults);

    return matches;
}

SmartObjectId SmartObjectRegistry::RegisterObject(uint64 ownerEntityId,
                                                  const Mathematics::Vector3& position,
                                                  const Mathematics::Quaternion& rotation,
                                                  std::span<const SmartObjectSlotDef> slots,
                                                  std::span<const SmartObjectTag> objectTags)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const SmartObjectId id = m_NextObjectId++;

    ObjectEntry entry;
    entry.Id = id;
    entry.OwnerEntityId = ownerEntityId;
    entry.Position = position;
    entry.Rotation = SafeNormalize(rotation);
    entry.ObjectTags.assign(objectTags.begin(), objectTags.end());
    entry.Slots.reserve(slots.size());

    for (const SmartObjectSlotDef& def : slots)
    {
        SlotEntry slot;
        slot.Def = def;
        slot.Def.EntryCooldownSeconds = std::max(slot.Def.EntryCooldownSeconds, 0.0f);
        slot.Def.ReservationTimeoutSeconds = std::max(slot.Def.ReservationTimeoutSeconds, 0.0f);
        slot.Def.MaxUseDurationSeconds = std::max(slot.Def.MaxUseDurationSeconds, 0.0f);
        slot.Generation = 1u;
        entry.Slots.push_back(std::move(slot));
    }

    m_Objects.InsertOrAssign(id, std::move(entry));
    return id;
}

bool SmartObjectRegistry::UpdateObjectTransform(SmartObjectId objectId,
                                                const Mathematics::Vector3& position,
                                                const Mathematics::Quaternion& rotation)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    ObjectEntry* object = m_Objects.Find(objectId);
    if (object == nullptr)
        return false;
    object->Position = position;
    object->Rotation = SafeNormalize(rotation);
    return true;
}

bool SmartObjectRegistry::UnregisterObject(SmartObjectId objectId)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Objects.Erase(objectId);
}

uint32 SmartObjectRegistry::UnregisterByOwner(uint64 ownerEntityId)
{
    if (ownerEntityId == 0u)
        return 0u;
    std::lock_guard<std::mutex> lock(m_Mutex);
    return static_cast<uint32>(
        m_Objects.EraseIf([ownerEntityId](SmartObjectId, const ObjectEntry& entry) {
            return entry.OwnerEntityId == ownerEntityId;
        }));
}

bool SmartObjectRegistry::IsObjectRegistered(SmartObjectId objectId) const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Objects.Contains(objectId);
}

size_t SmartObjectRegistry::GetObjectCount() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Objects.Size();
}

std::vector<SmartObjectSlotMatch> SmartObjectRegistry::FindSlots(const SmartObjectQuery& query) const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return FindSlotsLocked(query);
}

bool SmartObjectRegistry::FindBestSlot(const SmartObjectQuery& query, SmartObjectSlotMatch& outMatch) const
{
    SmartObjectQuery singleQuery = query;
    singleQuery.MaxResults = 1u;
    const std::vector<SmartObjectSlotMatch> matches = FindSlots(singleQuery);
    if (matches.empty())
        return false;
    outMatch = matches.front();
    return true;
}

bool SmartObjectRegistry::ClaimSlot(SmartObjectSlotHandle handle,
                                    uint64 actorId,
                                    SmartObjectSlotHandle& outClaimedHandle,
                                    float32 overrideTimeoutSeconds)
{
    outClaimedHandle = {};
    if (!handle.IsValid() || actorId == 0u)
        return false;

    std::lock_guard<std::mutex> lock(m_Mutex);
    ObjectEntry* object = m_Objects.Find(handle.ObjectId);
    if (object == nullptr || handle.SlotIndex >= object->Slots.size())
        return false;

    SlotEntry& slot = object->Slots[handle.SlotIndex];
    if (slot.State != SmartObjectSlotState::Free || slot.Generation != handle.Generation)
        return false;

    slot.State = SmartObjectSlotState::Reserved;
    slot.ClaimedByActorId = actorId;
    slot.Generation = NextGeneration(slot.Generation);
    slot.RemainingStateTime =
        (overrideTimeoutSeconds >= 0.0f) ? overrideTimeoutSeconds : slot.Def.ReservationTimeoutSeconds;
    outClaimedHandle = SmartObjectSlotHandle{object->Id, handle.SlotIndex, slot.Generation};
    return true;
}

bool SmartObjectRegistry::ClaimBestSlot(const SmartObjectQuery& query,
                                        uint64 actorId,
                                        SmartObjectSlotMatch& outClaimedMatch,
                                        float32 overrideTimeoutSeconds)
{
    outClaimedMatch = {};
    if (actorId == 0u)
        return false;

    std::lock_guard<std::mutex> lock(m_Mutex);
    SmartObjectQuery freeQuery = query;
    freeQuery.RequireFree = true;
    freeQuery.MaxResults = 1u;
    const std::vector<SmartObjectSlotMatch> matches = FindSlotsLocked(freeQuery);
    if (matches.empty())
        return false;

    SmartObjectSlotMatch match = matches.front();
    ObjectEntry* object = m_Objects.Find(match.Handle.ObjectId);
    if (object == nullptr || match.Handle.SlotIndex >= object->Slots.size())
        return false;

    SlotEntry& slot = object->Slots[match.Handle.SlotIndex];
    if (slot.State != SmartObjectSlotState::Free || slot.Generation != match.Handle.Generation)
        return false;

    slot.State = SmartObjectSlotState::Reserved;
    slot.ClaimedByActorId = actorId;
    slot.Generation = NextGeneration(slot.Generation);
    slot.RemainingStateTime =
        (overrideTimeoutSeconds >= 0.0f) ? overrideTimeoutSeconds : slot.Def.ReservationTimeoutSeconds;
    match.Handle.Generation = slot.Generation;
    outClaimedMatch = match;
    return true;
}

bool SmartObjectRegistry::BeginUse(SmartObjectSlotHandle claimedHandle, uint64 actorId)
{
    if (!claimedHandle.IsValid() || actorId == 0u)
        return false;

    std::lock_guard<std::mutex> lock(m_Mutex);
    ObjectEntry* object = m_Objects.Find(claimedHandle.ObjectId);
    if (object == nullptr || claimedHandle.SlotIndex >= object->Slots.size())
        return false;

    SlotEntry& slot = object->Slots[claimedHandle.SlotIndex];
    if (slot.State != SmartObjectSlotState::Reserved || slot.Generation != claimedHandle.Generation ||
        slot.ClaimedByActorId != actorId)
        return false;

    slot.State = SmartObjectSlotState::Occupied;
    slot.RemainingStateTime = slot.Def.MaxUseDurationSeconds;
    return true;
}

bool SmartObjectRegistry::ReleaseSlot(SmartObjectSlotHandle claimedHandle, uint64 actorId)
{
    if (!claimedHandle.IsValid() || actorId == 0u)
        return false;

    std::lock_guard<std::mutex> lock(m_Mutex);
    ObjectEntry* object = m_Objects.Find(claimedHandle.ObjectId);
    if (object == nullptr || claimedHandle.SlotIndex >= object->Slots.size())
        return false;

    SlotEntry& slot = object->Slots[claimedHandle.SlotIndex];
    if ((slot.State != SmartObjectSlotState::Reserved && slot.State != SmartObjectSlotState::Occupied) ||
        slot.Generation != claimedHandle.Generation || slot.ClaimedByActorId != actorId)
        return false;

    TransitionAfterRelease(slot, false);
    return true;
}

bool SmartObjectRegistry::ForceReleaseSlot(SmartObjectSlotHandle handle, bool skipCooldown)
{
    if (!handle.IsValid())
        return false;

    std::lock_guard<std::mutex> lock(m_Mutex);
    ObjectEntry* object = m_Objects.Find(handle.ObjectId);
    if (object == nullptr || handle.SlotIndex >= object->Slots.size())
        return false;

    SlotEntry& slot = object->Slots[handle.SlotIndex];
    if (slot.State == SmartObjectSlotState::Free)
        return false;

    TransitionAfterRelease(slot, skipCooldown);
    return true;
}

uint32 SmartObjectRegistry::ReleaseAllByActor(uint64 actorId)
{
    if (actorId == 0u)
        return 0u;

    std::lock_guard<std::mutex> lock(m_Mutex);
    uint32 released = 0u;
    for (auto& [objectId, object] : m_Objects)
    {
        for (SlotEntry& slot : object.Slots)
        {
            if ((slot.State == SmartObjectSlotState::Reserved || slot.State == SmartObjectSlotState::Occupied) &&
                slot.ClaimedByActorId == actorId)
            {
                TransitionAfterRelease(slot, false);
                ++released;
            }
        }
    }
    return released;
}

uint32 SmartObjectRegistry::Update(float32 deltaTime, std::vector<SmartObjectSlotHandle>* outExpired)
{
    if (outExpired != nullptr)
        outExpired->clear();

    const float32 safeDt = std::max(deltaTime, 0.0f);
    if (safeDt == 0.0f)
        return 0u;

    std::lock_guard<std::mutex> lock(m_Mutex);
    uint32 expiredCount = 0u;

    for (auto& [objectId, object] : m_Objects)
    {
        for (uint32 slotIndex = 0u; slotIndex < static_cast<uint32>(object.Slots.size()); ++slotIndex)
        {
            SlotEntry& slot = object.Slots[slotIndex];
            if (slot.State == SmartObjectSlotState::Free || slot.RemainingStateTime <= 0.0f)
                continue;

            slot.RemainingStateTime -= safeDt;
            if (slot.RemainingStateTime > 0.0f)
                continue;

            if (slot.State == SmartObjectSlotState::Cooldown)
            {
                slot.State = SmartObjectSlotState::Free;
                slot.RemainingStateTime = 0.0f;
                slot.Generation = NextGeneration(slot.Generation);
            }
            else
            {
                const SmartObjectSlotHandle expiredHandle{objectId, slotIndex, slot.Generation};
                TransitionAfterRelease(slot, false);
                ++expiredCount;
                if (outExpired != nullptr)
                    outExpired->push_back(expiredHandle);
            }
        }
    }
    return expiredCount;
}

bool SmartObjectRegistry::GetSlotStatus(SmartObjectSlotHandle handle, SmartObjectSlotStatus& outStatus) const
{
    if (!handle.IsValid())
        return false;

    std::lock_guard<std::mutex> lock(m_Mutex);
    const ObjectEntry* object = m_Objects.Find(handle.ObjectId);
    if (object == nullptr || handle.SlotIndex >= object->Slots.size())
        return false;

    const SlotEntry& slot = object->Slots[handle.SlotIndex];
    outStatus.State = slot.State;
    outStatus.ClaimedByActorId = slot.ClaimedByActorId;
    outStatus.Generation = slot.Generation;
    outStatus.RemainingStateTime = slot.RemainingStateTime;
    return true;
}

void SmartObjectRegistry::Clear()
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_Objects.Clear();
    m_NextObjectId = 1u;
}

} // namespace GameEngine::AI
