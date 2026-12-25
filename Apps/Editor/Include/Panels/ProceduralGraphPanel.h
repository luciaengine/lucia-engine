#pragma once

#include "Panels/GraphPanel.h"

namespace GameEngine {

class ProceduralGraphPanel final : public GraphPanel
{
public:
    ProceduralGraphPanel();

private:
    void Init();
    bool BuildSampleGraph(Graph::Model& model);
    void NotifyMatchingEntities();
};

} // namespace GameEngine
