#pragma once

#include "Graph/GraphPortedNode.h"

namespace GameEngine::Editor::LucAi
{
class LucAiGraphNode final : public GraphPortedNode
{
public:
    explicit LucAiGraphNode(std::filesystem::path projectRoot);
    bool DrawsInlinePortEditors(const Graph::Node& node) const override;
    float ReservedBlockHeight(const Graph::Node& node, bool expandedView) const override;

protected:
    void BindDetailSlot(const Graph::Node& node, GraphPortDropSlot& slot) override;

private:
    std::filesystem::path m_ProjectRoot;
    std::string m_PreviewParameter;
};
} // namespace GameEngine::Editor::LucAi
