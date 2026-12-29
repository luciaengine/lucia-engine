#include "ProcThreeTreeComponent.h"

#include <nlohmann/json.hpp>

#include <atomic>
#include <mutex>
#include <unordered_map>

namespace GameEngine::ProcThreeTree
{
namespace
{

struct StoredRecord
{
    std::string RecipeJson = R"({"species":"English Oak","seed":334})";
    std::string Species = "English Oak";
    std::string Kind = "tree";
    uint64_t Revision = 1;
    bool InteractivePreview = false;
    bool PreviewAffectsTextures = true;
};

class LocalProcThreeTreeDataStore final : public IProcThreeTreeDataStore
{
public:
    uint64_t Allocate() override
    {
        const uint64_t id = m_NextId.fetch_add(1, std::memory_order_relaxed);
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Records.emplace(id, StoredRecord{});
        return id;
    }

    uint64_t GetRevision(uint64_t id) const override
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto it = m_Records.find(id);
        return it != m_Records.end() ? it->second.Revision : 0u;
    }

    std::string GetRecipeJson(uint64_t id) const override
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto it = m_Records.find(id);
        return it != m_Records.end() ? it->second.RecipeJson : std::string{};
    }

    void SetRecipeJson(uint64_t id, std::string_view json) override
    {
        std::string species;
        std::string kind;
        const nlohmann::json parsed = nlohmann::json::parse(json, nullptr, false);
        if (parsed.is_object())
        {
            if (parsed.contains("asset") && parsed["asset"].is_string())
                kind = parsed["asset"].get<std::string>();
            if (parsed.contains("species") && parsed["species"].is_string())
                species = parsed["species"].get<std::string>();
            else if (kind == "grassTile" && parsed.contains("preset") && parsed["preset"].is_string())
                species = parsed["preset"].get<std::string>();
        }

        std::lock_guard<std::mutex> lock(m_Mutex);
        StoredRecord& rec = m_Records[id];
        if (rec.RecipeJson != json)
        {
            rec.RecipeJson.assign(json);
            ++rec.Revision;
        }
        if (!species.empty())
            rec.Species = std::move(species);
        if (!kind.empty())
            rec.Kind = std::move(kind);
    }

    std::string GetSpecies(uint64_t id) const override
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto it = m_Records.find(id);
        return it != m_Records.end() ? it->second.Species : std::string{};
    }

    std::string GetKind(uint64_t id) const override
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto it = m_Records.find(id);
        return it != m_Records.end() ? it->second.Kind : std::string{};
    }

    void SetInteractivePreview(uint64_t id, bool active, bool affectsTextures) override
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        StoredRecord& rec = m_Records[id];
        rec.InteractivePreview = active;
        rec.PreviewAffectsTextures = affectsTextures;
    }

    bool IsInteractivePreview(uint64_t id, bool* outAffectsTextures) const override
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto it = m_Records.find(id);
        if (it == m_Records.end() || !it->second.InteractivePreview)
        {
            if (outAffectsTextures)
                *outAffectsTextures = true;
            return false;
        }
        if (outAffectsTextures)
            *outAffectsTextures = it->second.PreviewAffectsTextures;
        return true;
    }

private:
    std::atomic<uint64_t> m_NextId{1};
    mutable std::mutex m_Mutex;
    std::unordered_map<uint64_t, StoredRecord> m_Records;
};

} // namespace

IProcThreeTreeDataStore& GetLocalProcThreeTreeDataStore()
{
    static LocalProcThreeTreeDataStore store;
    return store;
}

} // namespace GameEngine::ProcThreeTree
