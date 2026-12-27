#pragma once

#include "Panels/GraphPanel.h"

namespace GameEngine {

class ProceduralGraphPanel final : public GraphPanel
{
public:
    ProceduralGraphPanel();

    /** Populates the canonical Forest Mushroom Clusters sample graph with grid-aligned layout. */
    static bool BuildSampleGraph(Graph::Model& model);

private:
    void Init();
    void NotifyMatchingEntities();
};

} // namespace GameEngine
