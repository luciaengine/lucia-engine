#include "Core/ThreeJsSceneComponent.h"

#include <atomic>
#include <mutex>
#include <unordered_map>

namespace GameEngine::ThreeJsRuntime
{
namespace
{

struct StoredSceneRecord
{
    std::string EntryScript;
    std::string ThreeRoot;
    std::string WebLibraryRoot;
    std::vector<Components::ThreeJsNodeOverrideEntry> Overrides;
};

class LocalThreeJsSceneDataStore final : public IThreeJsSceneDataStore
{
public:
    std::uint64_t Allocate() override
    {
        const std::uint64_t id = m_NextId.fetch_add(1, std::memory_order_relaxed);
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Records.emplace(id, StoredSceneRecord{});
        return id;
    }

    std::string GetEntryScript(std::uint64_t id) const override
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (const auto* rec = FindRecord(id))
            return rec->EntryScript;
        return {};
    }

    void SetEntryScript(std::uint64_t id, std::string_view value) override
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Records[id].EntryScript.assign(value);
    }

    std::string GetThreeRoot(std::uint64_t id) const override
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (const auto* rec = FindRecord(id))
            return rec->ThreeRoot;
        return {};
    }

    void SetThreeRoot(std::uint64_t id, std::string_view value) override
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Records[id].ThreeRoot.assign(value);
    }

    std::string GetWebLibraryRoot(std::uint64_t id) const override
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (const auto* rec = FindRecord(id))
            return rec->WebLibraryRoot;
        return {};
    }

    void SetWebLibraryRoot(std::uint64_t id, std::string_view value) override
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Records[id].WebLibraryRoot.assign(value);
    }

    std::uint32_t GetOverrideCount(std::uint64_t id) const override
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (const auto* rec = FindRecord(id))
            return static_cast<std::uint32_t>(rec->Overrides.size());
        return 0u;
    }

    std::vector<Components::ThreeJsNodeOverrideEntry> GetOverrides(std::uint64_t id) const override
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (const auto* rec = FindRecord(id))
            return rec->Overrides;
        return {};
    }

    std::optional<Components::ThreeJsNodeOverrideEntry> FindNodeOverride(std::uint64_t id,
                                                                         std::string_view nodePath) const override
    {
        if (nodePath.empty())
            return std::nullopt;
        std::lock_guard<std::mutex> lock(m_Mutex);
        const auto* rec = FindRecord(id);
        if (!rec)
            return std::nullopt;
        for (const auto& entry : rec->Overrides)
        {
            if (ViewFixedString(entry.NodePath, Components::ThreeJsNodeOverrideEntry::kPathCapacity) == nodePath)
                return entry;
        }
        return std::nullopt;
    }

    void UpsertNodeOverride(std::uint64_t id, std::string_view nodePath,
                            const OverrideMutator& mutator) override
    {
        if (nodePath.empty() || !mutator)
            return;
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto& overrides = m_Records[id].Overrides;
        for (auto& entry : overrides)
        {
            if (ViewFixedString(entry.NodePath, Components::ThreeJsNodeOverrideEntry::kPathCapacity) == nodePath)
            {
                mutator(entry);
                return;
            }
        }
        if (overrides.size() >= Components::ThreeJsScene::kMaxNodeOverrides)
            return;
        Components::ThreeJsNodeOverrideEntry added{};
        CopyFixedString(added.NodePath, Components::ThreeJsNodeOverrideEntry::kPathCapacity, nodePath);
        mutator(added);
        overrides.push_back(added);
    }

    void ReserveOverrides(std::uint64_t id, std::uint32_t count) override
    {
        const std::uint32_t clamped = std::min(count, Components::ThreeJsScene::kMaxNodeOverrides);
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto& overrides = m_Records[id].Overrides;
        if (overrides.size() < clamped)
            overrides.resize(clamped);
    }

    void SetIndexedNodeOverride(std::uint64_t id, std::uint32_t index,
                                const OverrideMutator& mutator) override
    {
        if (index >= Components::ThreeJsScene::kMaxNodeOverrides || !mutator)
            return;
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto& overrides = m_Records[id].Overrides;
        if (overrides.size() <= index)
            overrides.resize(static_cast<std::size_t>(index) + 1u);
        mutator(overrides[index]);
    }

    void ClearOverrides(std::uint64_t id) override
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (auto it = m_Records.find(id); it != m_Records.end())
            it->second.Overrides.clear();
    }

private:
    const StoredSceneRecord* FindRecord(std::uint64_t id) const
    {
        if (id == 0u)
            return nullptr;
        const auto it = m_Records.find(id);
        return (it != m_Records.end()) ? &it->second : nullptr;
    }

    mutable std::mutex m_Mutex;
    std::atomic<std::uint64_t> m_NextId{1u};
    std::unordered_map<std::uint64_t, StoredSceneRecord> m_Records;
};

} // namespace

IThreeJsSceneDataStore& GetLocalThreeJsSceneDataStore()
{
    static LocalThreeJsSceneDataStore store;
    return store;
}

} // namespace GameEngine::ThreeJsRuntime
