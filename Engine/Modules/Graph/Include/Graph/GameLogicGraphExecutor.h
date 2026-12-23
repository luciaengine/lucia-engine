#pragma once

#include "Graph/GameLogicRuntime.h"
#include "Graph/GraphModel.h"

#include <string>
#include <vector>

namespace GameEngine
{

struct GameLogicExecutionTrace
{
    std::vector<std::string> ExecutedNodeIds;
    std::vector<std::string> ExecutedLinkIds;
    int StepsExecuted = 0;
    bool StepLimitReached = false;
};

class GameLogicGraphExecutor
{
public:
    static constexpr int kMaxFlowSteps = 1024;

    bool Execute(const Graph::Model& model,
                 GameLogicRuntimeContext& ctx,
                 GameLogicExecutionTrace* outTrace = nullptr) const;
};

} // namespace GameEngine
