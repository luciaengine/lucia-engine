#include "DebugServer/DebugServerReply.h"
#include "DebugServer/EditorDebugServer.h"
#include "DebugServer/PlayModeRequest.h"

#include <algorithm>

namespace GameEngine
{
namespace
{
nlohmann::json ReviewPlayChanges(Editor::PlayModeManager* playMode, const nlohmann::json& params)
{
    using nlohmann::json;
    if (!playMode || playMode->GetState() != Editor::PlayModeState::ChangeReview ||
        !params.contains("reviewId") || params.at("reviewId") != playMode->ReviewId())
        return Editor::RefuseRequest("This review is no longer current. Read creator_list_play_changes again.");

    const auto keep = params.find("keep");
    if (keep == params.end() || !keep->is_array() || keep->empty() ||
        keep->size() != playMode->GetPendingChangeNames().size() ||
        !std::all_of(keep->begin(), keep->end(), [](const json& item) { return item.is_boolean(); }))
        return Editor::RefuseRequest("Choose true or false for every change in review order.");
    const auto choices = keep->get<std::vector<bool>>();
    const auto count = std::count(choices.begin(), choices.end(), true);
    if (count == 0)
        playMode->DiscardPendingChanges();
    else
        playMode->ApplyPendingChanges(choices);
    return {{"playMode", Editor::PlayModeStateToString(playMode->GetState())},
            {"selected", count}, {"saved", false}};
}
} // namespace

void RegisterCreatorPlayChanges(EditorDebugServer& server, Editor::PlayModeManager* playMode)
{
    using nlohmann::json;
    server.RegisterHandler("creator_list_play_changes", [playMode](const auto&) -> json {
        if (!playMode)
            return Editor::RefuseRequest("Play mode is unavailable.");
        return {{"playMode", Editor::PlayModeStateToString(playMode->GetState())},
                {"reviewId", playMode->ReviewId()}, {"changes", playMode->GetPendingChangeNames()}};
    });
    server.RegisterHandler("creator_review_play_changes", [playMode](const EditorDebugServer::RequestContext& ctx) -> json {
        return ReviewPlayChanges(playMode, ctx.params);
    });
}
} // namespace GameEngine
