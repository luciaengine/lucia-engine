#include "GenerationalVector/GenerationalManager.h"

#include <stdexcept>
#include <utility>

namespace GenerationalVector {

GenerationalManager::GenerationalManager(GenerationalManager&& other) noexcept
{
    *this = std::move(other);
}

GenerationalManager& GenerationalManager::operator=(GenerationalManager&& other) noexcept
{
    if (this != &other)
    {
        m_Generations = std::move(other.m_Generations);
        m_FreeList = std::move(other.m_FreeList);
        m_NextUnusedIndex = std::exchange(other.m_NextUnusedIndex, 0);
        m_AliveCount = std::exchange(other.m_AliveCount, 0);
    }
    return *this;
}

Handle GenerationalManager::Create() {
    return PublishSlot(PrepareSlot());
}

Handle GenerationalManager::PublishSlot(Handle::IndexType index) noexcept {
    if (!m_FreeList.empty())
        m_FreeList.pop_back();
    else
        ++m_NextUnusedIndex;
    Handle::GenerationType generation = m_Generations[index].Generation;
    
    m_Generations[index].Alive = true;
    ++m_AliveCount;
    
    return Handle(index, generation);
}

void GenerationalManager::Destroy(Handle handle) {
    if (!IsAlive(handle)) {
        return; // Handle is already invalid
    }
    
    Handle::IndexType index = handle.Index();
    
    auto& slot = m_Generations[index];
    slot.Alive = false;
    if (++slot.Generation != Handle::kInvalidGeneration) {
        m_FreeList.push_back(index);
    }
    --m_AliveCount;
}

Handle GenerationalManager::HandleAt(Handle::IndexType index) const {
    if (index >= m_Generations.size() || !m_Generations[index].Alive) {
        return Handle{};
    }
    return Handle(index, m_Generations[index].Generation);
}

bool GenerationalManager::IsAlive(Handle handle) const {
    if (!handle.IsValid()) {
        return false;
    }
    
    Handle::IndexType index = handle.Index();
    if (index >= m_Generations.size()) {
        return false;
    }
    
    const SlotInfo& slot = m_Generations[index];
    return slot.Alive && slot.Generation == handle.Generation();
}

void GenerationalManager::Reserve(size_t capacity) {
    m_Generations.reserve(capacity);
    m_FreeList.reserve(capacity);
}

void GenerationalManager::Clear() {
    for (Handle::IndexType index = 0; index < m_NextUnusedIndex; ++index) {
        auto& slot = m_Generations[index];
        if (slot.Alive) {
            slot.Alive = false;
            ++slot.Generation;
        }
    }
    m_NextUnusedIndex = 0;
    m_FreeList.clear();
    m_AliveCount = 0;
}

Handle::IndexType GenerationalManager::PrepareSlot() {
    if (!m_FreeList.empty()) {
        return m_FreeList.back();
    }

    // A generation that wraps to zero retires the slot permanently.
    while (m_NextUnusedIndex < m_Generations.size()
           && m_Generations[m_NextUnusedIndex].Generation == Handle::kInvalidGeneration) {
        ++m_NextUnusedIndex;
    }
    if (m_NextUnusedIndex == Handle::kInvalidIndex) {
        throw std::length_error("GenerationalVector has no available slots");
    }
    if (m_NextUnusedIndex == m_Generations.size()) {
        m_Generations.emplace_back();
    }
    return m_NextUnusedIndex;
}

} // namespace GenerationalVector
