#include "SceneView/SceneViewport/SceneViewportDropRegistry.h"

#include "UI/Interaction/DropTarget.h"

namespace GameEngine::Editor
{

SceneViewportDropRegistry& SceneViewportDropRegistry::Get()
{
    static SceneViewportDropRegistry s_Registry;
    return s_Registry;
}

void SceneViewportDropRegistry::Register(UI::Interaction::PayloadTypeId payloadType,
                                         SceneViewportDropAcceptor acceptor)
{
    m_Acceptors.InsertOrAssign(payloadType, acceptor);
}

void SceneViewportDropRegistry::Unregister(UI::Interaction::PayloadTypeId payloadType)
{
    m_Acceptors.Erase(payloadType);
}

bool SceneViewportDropRegistry::Accepts(UI::Interaction::PayloadTypeId payloadType) const
{
    return m_Acceptors.Find(payloadType) != nullptr;
}

UI::Interaction::DropFeedback SceneViewportDropRegistry::CanDrop(const SceneViewportCustomDrop& drop) const
{
    const SceneViewportDropAcceptor* acceptor = m_Acceptors.Find(drop.Request.payload.TypeId);
    if (!acceptor || !acceptor->CanDrop)
        return {false, "The Scene View does not take this item."};
    return acceptor->CanDrop(drop);
}

std::vector<ECS::EntityHandle> SceneViewportDropRegistry::PerformDrop(const SceneViewportCustomDrop& drop) const
{
    const SceneViewportDropAcceptor* acceptor = m_Acceptors.Find(drop.Request.payload.TypeId);
    if (!acceptor || !acceptor->PerformDrop)
        return {};
    return acceptor->PerformDrop(drop);
}

std::filesystem::path SceneViewportDropRegistry::ResolvePreviewModelPath(
    const UI::Interaction::DragPayload& payload) const
{
    const SceneViewportDropAcceptor* acceptor = m_Acceptors.Find(payload.TypeId);
    if (!acceptor || !acceptor->ResolvePreviewModelPath)
        return {};
    return acceptor->ResolvePreviewModelPath(payload);
}

} // namespace GameEngine::Editor
