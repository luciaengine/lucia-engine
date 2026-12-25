#pragma once

#include "ECS/Entity.h"
#include "Mathematics/WorldPosition.h"
#include "Types/FlatMap.h"
#include "UI/Interaction/Types.h"

#include <vector>

namespace GameEngine
{
struct EditorContext;
struct SceneViewportBinding;
} // namespace GameEngine

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::UI::Interaction
{
struct DropFeedback;
struct DropRequest;
} // namespace GameEngine::UI::Interaction

namespace GameEngine::Editor
{

struct SceneViewportCustomDrop
{
    const UI::Interaction::DropRequest& Request;
    ECS::World* World = nullptr;
    const EditorContext* EditorCtx = nullptr;
    Mathematics::WorldPosition DropPosition{};
    const SceneViewportBinding* Binding = nullptr;
};

struct SceneViewportDropAcceptor
{
    UI::Interaction::DropFeedback (*CanDrop)(const SceneViewportCustomDrop& drop) = nullptr;
    std::vector<ECS::EntityHandle> (*PerformDrop)(const SceneViewportCustomDrop& drop) = nullptr;
};

class SceneViewportDropRegistry
{
public:
    static SceneViewportDropRegistry& Get();

    void Register(UI::Interaction::PayloadTypeId payloadType, SceneViewportDropAcceptor acceptor);
    void Unregister(UI::Interaction::PayloadTypeId payloadType);

    bool Accepts(UI::Interaction::PayloadTypeId payloadType) const;
    UI::Interaction::DropFeedback CanDrop(const SceneViewportCustomDrop& drop) const;
    std::vector<ECS::EntityHandle> PerformDrop(const SceneViewportCustomDrop& drop) const;

private:
    FlatMap<UI::Interaction::PayloadTypeId, SceneViewportDropAcceptor> m_Acceptors;
};

} // namespace GameEngine::Editor
