#pragma once

#include "CreatorEditCommand.h"

#include <cstdint>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace GameEngine::CreatorSession
{
/// A project event keeps its causal parent separately from the active edit
/// it was made against. An alternative can revisit an old request without
/// pretending its result was tested on that old version of the game.
struct Activity
{
    std::string Id, Parent, Base;
    std::string Kind, Author, Source, Summary, Outcome;
    uint64_t Revision = 0;
    int64_t TimeMs = 0;
    nlohmann::json Details;

    /// Guest requests stay quoted as feedback on every path into a draft.
    std::string DraftText() const;

    /// The authored image, including its world position, when the edit placed a picture.
    const nlohmann::json* PlacedImage() const;
};

/// Materialized from the same append-only records as the document. Undo
/// changes the selected path. Branches and observations remain inspectable.
class CreatorTimeline
{
public:
    const std::string& Head() const { return m_Edit.Head; }
    uint64_t Version() const { return m_Version; }
    const std::vector<Activity>& Entries() const { return m_Entries; }
    const Activity* Find(const std::string& id) const;
    std::vector<const Activity*> Children(std::string_view parent) const;
    const Activity* LastRequest(const std::string& id) const;
    const Activity* AssetRequest(std::string_view jobId) const;
    void Observe(const nlohmann::json& record, uint64_t revision, const std::vector<EditCommand>& undo);

private:
    struct EditPath
    {
        std::string Head;
        std::vector<size_t> Undo, Redo;
    };
    void FinishPlay(const nlohmann::json& record);
    void Add(Activity&& item);

    std::vector<Activity> m_Entries;
    std::unordered_map<std::string, size_t> m_Index;
    std::unordered_map<std::string, std::string> m_Checkpoints, m_Proposals;
    EditPath m_Edit;
    std::optional<EditPath> m_BeforePlay;
    uint64_t m_Version = 0;
};
} // namespace GameEngine::CreatorSession
