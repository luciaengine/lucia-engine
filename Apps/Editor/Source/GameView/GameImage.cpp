#include "GameView/GameImage.h"

#include "Components/Name.h"
#include "Components/Rendering/Sprite2D.h"
#include "Components/SceneEntityTag.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "EditorChangeNotifications.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "UndoRedo/IEditorCommand.h"

#include <cmath>

namespace GameEngine::Editor
{
namespace
{
class PlaceImageCommand final : public IEditorCommand
{
public:
    PlaceImageCommand(const GameImage& image, ECS::World& world, EditorChangeNotifications* notifications,
                      const std::shared_ptr<GameFieldEdit::Replays>& events)
        : m_Image(image), m_World(&world), m_Notifications(notifications), m_Events(events),
          m_Id(image.Identity.ToCompactString()), m_Label("Place " + image.Name)
    {
    }

    const char* GetName() const override { return m_Label.c_str(); }
    const char* GetTypeName() const override { return "PlaceImage"; }

    ECS::EntityHandle Create(ECS::World& world)
    {
        m_Entity = world.CreateEntity();
        if (m_Entity.IsValid())
            Populate(world);
        return m_Entity;
    }

    // Play review calls Do in the restored scene. Another entity may already
    // have the Play handle, so claim a fresh one with the same scene ID.
    void Do() override
    {
        if (auto* world = m_World.Resolve(); world && Create(*world).IsValid())
            Changed(*world, false);
    }

    void Undo() override { TryUndo(); }
    void Redo() override { TryRedo(); }

    ReplayResult TryUndo() override
    {
        auto* world = m_World.Resolve();
        if (!world || !world->IsValid(m_Entity))
            return ReplayResult::PassedOver;
        const auto* tag = world->GetComponent<Components::SceneEntityTag>(m_Entity);
        if (!tag || tag->View() != m_Id)
            return ReplayResult::Refused;
        world->DestroyEntityImmediatePreserveHandle(m_Entity);
        Changed(*world, true);
        return ReplayResult::Written;
    }

    ReplayResult TryRedo() override
    {
        auto* world = m_World.Resolve();
        if (!world)
            return ReplayResult::PassedOver;
        if (world->IsValid(m_Entity) || !world->ReviveEntityImmediatePreserveHandle(m_Entity))
            return ReplayResult::Refused;
        Populate(*world);
        Changed(*world, false);
        return ReplayResult::Written;
    }

private:
    void Populate(ECS::World& world) const
    {
        Components::SceneEntityTag tag{};
        CopyToFixedString(tag.value, m_Id);
        world.AddComponentImmediate(m_Entity, tag);
        world.AddComponentImmediate(m_Entity, Components::MakeName(m_Image.Name));
        const auto& frame = m_Image.Frame;
        const Vector3 scale = frame.Sprite ? Vector3{1, 1, 1} : Vector3{frame.Width, 1, frame.Height};
        world.AddComponentImmediate(m_Entity, Components::Transform::FromTRS(frame.Center, frame.Rotation, scale));
        if (frame.Sprite)
        {
            Components::Sprite2D sprite{};
            sprite.Texture.Set(m_Image.Texture);
            sprite.PixelsPerUnit = static_cast<float>(m_Image.TextureWidth) / frame.Width;
            world.AddComponentImmediate(m_Entity, sprite);
            return;
        }

        using Engine::Renderer::PrimitiveGenerator;
        const auto mesh = PrimitiveGenerator::PlaneSpriteUvGuid();
        auto& engine = EngineCore::GetInstance();
        auto* renderer = engine.IsInitialized() ? engine.GetRenderServices() : nullptr;
        world.AddComponentImmediate(m_Entity, PrimitiveGenerator::MakePrimitiveMeshRenderer(renderer, mesh, m_Image.Material));
        world.AddComponentImmediate(m_Entity, PrimitiveGenerator::MakePrimitiveLocalBounds(renderer, mesh));
    }

    void Changed(ECS::World& world, bool undo) const
    {
        if (auto events = m_Events.lock())
            events->Events.push_back({m_Id, undo, m_Entity, ECS::GetComponentTypeId<Components::Transform>(), {}});
        NotifyWorldStructure(m_Notifications, &world);
    }

    GameImage m_Image;
    HistoryWorldRef m_World;
    EditorChangeNotifications* m_Notifications;
    std::weak_ptr<GameFieldEdit::Replays> m_Events;
    std::string m_Id, m_Label;
    ECS::EntityHandle m_Entity;
};
} // namespace

ECS::EntityHandle GameImage::Place(ECS::World& world, UndoRedoService& undo, EditorChangeNotifications* notifications,
                                   const std::shared_ptr<GameFieldEdit::Replays>& events) const
{
    if (Texture.IsNull() || Identity.IsNull() || Name.empty() || !TextureWidth || !Frame.Center.IsFinite() ||
        !(Frame.Width > 0 && Frame.Height > 0) || !std::isfinite(Frame.Width) || !std::isfinite(Frame.Height) ||
        (!Frame.Sprite && Material.IsNull()) || undo.HasOpenInteractiveEdit() || undo.HasOpenCompound())
        return {};
    auto command = std::make_unique<PlaceImageCommand>(*this, world, notifications, events);
    const auto entity = command->Create(world);
    if (entity.IsValid())
        undo.CommitAlreadyApplied(std::move(command), WorldStructureNotifier(notifications, &world));
    return entity;
}
} // namespace GameEngine::Editor
