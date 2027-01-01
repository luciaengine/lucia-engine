#include "AgentReplyActions.h"

#include <utility>
#include <vector>

namespace GameEngine
{
namespace
{
std::vector<AgentReplyAction>& Actions()
{
    static std::vector<AgentReplyAction> actions;
    return actions;
}
} // namespace

AgentReplyAction AgentReplyActions::Variation()
{
    return {"variation", "Ask for variation", "Draft another take from the original request and files",
            [](const auto&, const auto&) { return AgentReplyOutcome{{}, true, true}; }, {}, false, {}};
}

void AgentReplyActions::Register(AgentReplyAction action)
{
    Actions().push_back(std::move(action));
}

std::span<const AgentReplyAction> AgentReplyActions::All()
{
    return Actions();
}
} // namespace GameEngine
