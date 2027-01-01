#pragma once

#include "AssetCandidateStore.h"
#include "CreatorImagePlacement.h"
#include "CreatorSessionState.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "GameView/GameFieldEdit.h"

#include <deque>

namespace GameEngine::CreatorSession
{
/// A valid binding must resolve to the same canonical file in both directions.
GUID RegisteredAssetId(const std::filesystem::path& path, AssetType type);

/// A job can keep its output after the destination goes away. A new review
/// binds one specific candidate to a fresh destination.
class CreatorAssetSlots
{
public:
    CreatorAssetSlots(CreatorSession& session, AssetCandidateStore& jobs);
    void Attach(const Editor::EditorHostServices& host, std::shared_ptr<Editor::GameFieldEdit::Replays> events);
    void Invalidate();
    static bool IsAssignment(const EditCommand& command);
    nlohmann::json Inspect(const nlohmann::json& request);
    nlohmann::json InspectSelection(std::string_view candidate);
    bool Preview(std::string_view candidate, const std::filesystem::path& projectRoot) const;
    bool BindJob(const nlohmann::json& request, AssetJobRecord& job, std::string& error) const;
    Editor::DeferredCommandPoll Adopt(const nlohmann::json& request, const std::filesystem::path& projectRoot);

    bool PlaceImage(ECS::World& world, const Editor::GameImage& image, const CreatorImagePlacement::Request& request,
                    const References::StoredAsset& asset, std::string& error);
    bool UndoImage();

private:
    struct Destination
    {
        std::string Id;
        std::string ReviewedCandidate;
        uint64_t Epoch;
        uint64_t Revision;
        AssetSlot Slot;
        Editor::GameFieldEdit::Binding Field;
        bool RequiresSelection = false;
        nlohmann::json Describe() const;
    };
    nlohmann::json Inspect(const nlohmann::json& request, bool requireSelection);
    struct Adoption;
    std::optional<ECS::EntityHandle> Selected() const;
    const Destination* Find(std::string_view id) const;
    bool CanEdit() const;
    bool Finish(Adoption& proposal, nlohmann::json& result);
    nlohmann::json Commit(const Destination& target, Adoption& proposal);

    CreatorSession& m_Session;
    AssetCandidateStore& m_Jobs;
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::EditorChangeNotifications* m_Notifications = nullptr;
    std::function<std::vector<uint64_t>()> m_Selection;
    std::function<bool()> m_Editing;
    std::function<bool()> m_Playing;
    Editor::UndoRedoService::NodeId m_ImageStep = 0;
    uint64_t m_ImageRevision = 0;
    std::deque<Destination> m_Targets;
    std::shared_ptr<Editor::GameFieldEdit::Replays> m_Replays;
};
} // namespace GameEngine::CreatorSession
