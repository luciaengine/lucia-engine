#include "GameView/GameCameraLens.h"

#include "Components/Rendering/Camera.h"
#include "Components/SceneEntityTag.h"
#include "ECS/Component/ComponentFieldRegistry.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/Camera.h"

#include <cmath>

namespace GameEngine::Editor
{
namespace
{
constexpr auto kCameraType = ECS::GetComponentTypeId<Components::Camera>();

bool WritableLens()
{
    const auto* field = ECS::ComponentFieldRegistry::FindField(kCameraType, "FovY");
    using Flags = ECS::FieldFlags;
    return field && field->Type == ECS::FieldTypeId::Float && field->Offset == offsetof(Components::Camera, FovY)
        && field->Size == sizeof(float) && !ECS::HasAnyFlag(field->Flags, Flags::Hidden | Flags::ReadOnly | Flags::Transient);
}

bool Supported(const Components::Camera& camera)
{
    return camera.Perspective && !camera.FisheyeEnabled && !camera.LensDistortionEnabled
        && std::isfinite(camera.FovY) && camera.FovY >= 0.1f && camera.FovY <= 179.0f;
}

ECS::World* Resolve(const GameCameraFrame& frame)
{
    auto* world = ECS::World::FindLiveWorld(frame.Run.WorldId);
    return world && world->GetEntityHandleRun() == frame.Run
        && world->GetLifecycleResetGeneration() == frame.WorldGeneration && world->IsValid(frame.Entity)
        ? world : nullptr;
}
} // namespace

bool GameCameraLens::Read(const GameCameraFrame& frame, std::string& sceneId, float& degrees, std::string& reason)
{
    auto* world = Resolve(frame);
    const auto* camera = world ? world->GetComponent<Components::Camera>(frame.Entity) : nullptr;
    const auto* tag = world ? world->GetComponent<Components::SceneEntityTag>(frame.Entity) : nullptr;
    if (!camera || !frame.ViewId)
        reason = "Waiting for the active Game View camera.";
    else if (!tag || tag->View().empty())
        reason = "Save the camera in the scene before tuning it.";
    else if (!Supported(*camera))
        reason = "Use a perspective camera without fisheye or lens distortion.";
    else if (!WritableLens())
        reason = "The camera field of view is unavailable or read-only.";
    else
    {
        sceneId = tag->View();
        degrees = camera->FovY;
        return true;
    }
    return false;
}

bool GameCameraLens::Begin(const GameCameraFrame& frame, const std::string& sceneId, float before, std::string gesture,
                           UndoRedoService& undo, EditorChangeNotifications* notifications,
                           const std::shared_ptr<Replays>& replays, std::string title)
{
    auto* world = Resolve(frame);
    if (!world)
        return false;
    const auto slot = GameFieldEdit::Bind(*world, frame.Entity, "Camera", "FovY");
    if (!slot || slot->SceneId != sceneId || slot->Before != GameFieldEdit::Value(before))
        return false;
    m_Frame = frame;
    if (title.empty())
        title = "Change Camera Field of View";
    return m_Edit.Begin(*slot, std::move(title), std::move(gesture), undo, notifications, replays);
}

bool GameCameraLens::Preview(float degrees)
{
    auto* world = Resolve(m_Frame);
    const auto* camera = world ? world->GetComponent<Components::Camera>(m_Frame.Entity) : nullptr;
    if (!camera || !Supported(*camera) || !WritableLens() || !std::isfinite(degrees) || degrees < 0.1f || degrees > 179)
        return false;
    const auto active = Engine::Renderer::FindActiveCamera(*world);
    return active && active->entity == m_Frame.Entity && m_Edit.Preview(degrees);
}

bool GameCameraLens::Commit()
{
    return m_Edit.Commit();
}

void GameCameraLens::Cancel()
{
    m_Edit.Cancel();
}
} // namespace GameEngine::Editor
