#pragma once

#include "UI/UIElement.h"
#include "UI/UIManager.h"

namespace GameEngine::Editor::LucAi
{
// The graph binds pooled nodes before attaching them, so use the panel's asset
// manager for both detached rows and attached controls. The layout supplies
// classes and children. The caller supplies the concrete root and per-item data.
class BoardLayout
{
public:
    explicit BoardLayout(UIManager* manager) : m_Manager(manager) {}

    template<class T = UIElement>
    std::unique_ptr<T> Create(const std::string& layout) const
    {
        auto root = std::make_unique<T>();
        if (!m_Manager || !m_Manager->InstantiateLayoutChildrenFromAssetPath(
                root.get(), "editor:UI/panels/LucAiCanvas/" + layout + ".uxml"))
            return {};
        return root;
    }

    // Template ids are local to the row. Clear them before the row enters the
    // panel index, where other rows would otherwise register the same ids.
    template<class T = UIElement>
    static T* Part(UIElement& row, StringId id)
    {
        auto* child = dynamic_cast<T*>(row.FindById(id));
        if (child)
            child->SetId({});
        return child;
    }

    // Keep ownership in the visual tree. The frame background belongs below
    // the graph nodes and the outlines above them.
    template<class T>
    static T* Mount(UIElement& parent, std::unique_ptr<T> child, bool behind = false)
    {
        T* item = child.get();
        if (!item)
            return nullptr;
        if (behind)
            parent.InsertChild(0, std::move(child));
        else
            parent.AddChild(std::move(child));
        return item;
    }

private:
    UIManager* m_Manager;
};
} // namespace GameEngine::Editor::LucAi
