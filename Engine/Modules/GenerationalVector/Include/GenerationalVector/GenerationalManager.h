#pragma once

#include "GenerationalHandle.h"

#include <cassert>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace GenerationalVector {

/**
 * @brief Manages generation tracking for handles
 *
 * This class tracks which slots are alive and their current generation.
 * It provides efficient allocation and validation of handles.
 */
class GenerationalManager {
public:
    GenerationalManager() = default;
    ~GenerationalManager() = default;

    // Non-copyable but movable
    GenerationalManager(const GenerationalManager&) = delete;
    GenerationalManager& operator=(const GenerationalManager&) = delete;
    GenerationalManager(GenerationalManager&& other) noexcept {
        *this = std::move(other);
    }
    GenerationalManager& operator=(GenerationalManager&& other) noexcept {
        if (this != &other) {
            m_Generations = std::move(other.m_Generations);
            m_FreeList = std::move(other.m_FreeList);
            m_NextUnusedIndex = std::exchange(other.m_NextUnusedIndex, 0);
            m_AliveCount = std::exchange(other.m_AliveCount, 0);
        }
        return *this;
    }

    /**
     * @brief Create a new handle
     * @return A new valid handle
     */
    Handle Create() {
        return PublishSlot(PrepareSlot());
    }

    /**
     * @brief Destroy a handle, making it invalid
     * @param handle The handle to destroy
     */
    void Destroy(Handle handle) {
        if (!IsAlive(handle)) {
            return;
        }
        const Handle::IndexType index = handle.Index();
        SlotInfo& slot = m_Generations[index];
        slot.Alive = false;
        --m_AliveCount;
        // Retire an exhausted slot instead of wrapping, so no generation
        // repeats on the same index.
        if (slot.Generation == std::numeric_limits<Handle::GenerationType>::max()) {
            slot.Generation = Handle::kInvalidGeneration;
        } else {
            ++slot.Generation;
            m_FreeList.push_back(index);
        }
    }

    /**
     * @brief Check if a handle is currently alive
     * @param handle The handle to check
     * @return True if the handle is valid and alive
     */
    bool IsAlive(Handle handle) const {
        if (!handle.IsValid()) {
            return false;
        }
        const Handle::IndexType index = handle.Index();
        if (index >= m_Generations.size()) {
            return false;
        }
        const SlotInfo& slot = m_Generations[index];
        return slot.Alive && slot.Generation == handle.Generation();
    }

    /**
     * @brief Get the live handle occupying a slot
     * @param index The slot index
     * @return The slot's current handle, or an invalid handle if the slot is dead
     */
    Handle HandleAt(Handle::IndexType index) const {
        if (index >= m_Generations.size() || !m_Generations[index].Alive) {
            return Handle{};
        }
        return Handle(index, m_Generations[index].Generation);
    }

    /**
     * @brief Get the current size (number of allocated slots)
     * @return Number of slots that have been allocated
     */
    size_t Size() const { return m_NextUnusedIndex; }

    /**
     * @brief Get the number of currently alive handles
     * @return Number of handles that are currently valid
     */
    size_t AliveCount() const { return m_AliveCount; }

    /**
     * @brief Reserve space for a certain number of handles
     * @param capacity The number of handles to reserve space for
     */
    void Reserve(size_t capacity) {
        m_Generations.reserve(capacity);
        m_FreeList.reserve(capacity);
    }

    /**
     * @brief Clear all handles, making them invalid
     */
    void Clear() {
        for (Handle::IndexType index = 0; index < m_NextUnusedIndex; ++index) {
            SlotInfo& slot = m_Generations[index];
            if (slot.Alive) {
                slot.Alive = false;
                if (slot.Generation == std::numeric_limits<Handle::GenerationType>::max()) {
                    slot.Generation = Handle::kInvalidGeneration;
                } else {
                    ++slot.Generation;
                }
            }
        }
        m_NextUnusedIndex = 0;
        m_FreeList.clear();
        m_AliveCount = 0;
    }

private:
    friend struct GenerationalManagerTestAccess;
    template<typename T> friend class GenerationalVector;

    struct SlotInfo {
        Handle::GenerationType Generation = Handle::kInvalidGeneration + 1; // Start at 1
        bool Alive = false;
    };

    std::vector<SlotInfo> m_Generations;
    std::vector<Handle::IndexType> m_FreeList;
    // Clear rewinds allocation but keeps the generation history of each slot.
    Handle::IndexType m_NextUnusedIndex = 0;
    size_t m_AliveCount = 0;

    Handle::IndexType PrepareSlot() {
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

    Handle PublishSlot(Handle::IndexType index) noexcept {
        if (!m_FreeList.empty()) {
            m_FreeList.pop_back();
        } else {
            ++m_NextUnusedIndex;
        }
        const Handle::GenerationType generation = m_Generations[index].Generation;
        m_Generations[index].Alive = true;
        ++m_AliveCount;
        return Handle(index, generation);
    }
};

} // namespace GenerationalVector
