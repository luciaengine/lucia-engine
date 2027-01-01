#include "GameView/GameFieldEdit.h"

#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/SkinnedMeshRenderer.h"
#include "Components/SceneEntityTag.h"
#include "Core/Engine.h"
#include "ECS/Component/ComponentFieldRegistry.h"
#include "ECS/ECSTemplates.h"
#include "EditorChangeNotifications.h"
#include "Engine/Rendering/ModelRenderSetup.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Engine/Rendering/RenderServices.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace GameEngine::Editor
{
namespace
{
using Binding = GameFieldEdit::Binding;
using Value = GameFieldEdit::Value;
using Snapshot = HistorySnapshotTarget::Snapshot;
using Registry = ECS::ComponentFieldRegistry;

bool ModelSlot(const Binding& binding)
{
    return binding.Type == ECS::GetComponentTypeId<Components::MeshRenderer>() &&
           binding.Field == "modelAssetGuid";
}

const ECS::FieldInfo* Find(const Binding& binding, Snapshot& component)
{
    auto* world = binding.World.Resolve();
    if (!world || !world->IsValid(binding.Entity))
        return nullptr;
    const auto* tag = world->GetComponent<Components::SceneEntityTag>(binding.Entity);
    if (!tag || tag->View() != binding.SceneId || !world->CaptureComponentBytes(binding.Entity, binding.Type, component))
        return nullptr;
    const auto* field = Registry::FindField(binding.Type, binding.Field);
    using Flags = ECS::FieldFlags;
    if (!field || ECS::HasAnyFlag(field->Flags, Flags::Hidden | Flags::ReadOnly | Flags::Transient) ||
        field->Offset > component.size() || field->Size == 0 || field->Size > component.size() - field->Offset ||
        static_cast<AssetType>(field->AssetCategory) != binding.Category)
        return nullptr;
    if (ModelSlot(binding))
    {
        const auto* renderer = world->GetComponent<Components::MeshRenderer>(binding.Entity);
        if (!renderer || renderer->MeshNameId || renderer->meshId || renderer->materialVariant ||
            renderer->modelAssetGuid.IsNull() || world->GetComponent<Components::SkinnedMeshRenderer>(binding.Entity))
            return nullptr;
    }
    return field;
}

std::optional<Value> Read(const Binding& binding)
{
    Snapshot component;
    const auto* field = Find(binding, component);
    if (!field)
        return std::nullopt;
    const auto* data = component.data() + field->Offset;
    if (field->Type == ECS::FieldTypeId::Float && field->Size == sizeof(float))
    {
        float value;
        std::memcpy(&value, data, sizeof(value));
        if (std::isfinite(value))
            return value;
    }
    if (field->Type == ECS::FieldTypeId::AssetGuid && field->Size == sizeof(GUID))
    {
        GUID guid;
        std::memcpy(&guid, data, sizeof(guid));
        return guid;
    }
    if (field->Type == ECS::FieldTypeId::String)
    {
        const auto* first = reinterpret_cast<const char*>(data);
        const auto* end = std::find(first, first + field->Size, '\0');
        if (end != first + field->Size)
            return std::string(first, end);
    }
    return std::nullopt;
}

// Keep the renderer's material override and render layers. Swapping the mesh
// changes its culling envelope and GPU binding, never its physics shape.
bool ReplaceModel(ECS::World& world, ECS::EntityHandle entity, const GUID& guid)
{
    namespace Renderer = Engine::Renderer;
    auto* services = EngineCore::GetInstance().GetRenderServices();
    if (!services)
        return false;
    auto updated = *world.GetComponent<Components::MeshRenderer>(entity);
    Components::LocalBounds bounds{};
    if (Renderer::PrimitiveGenerator::IsPrimitive(guid))
    {
        const auto primitive = Renderer::PrimitiveGenerator::MakePrimitiveMeshRenderer(services, guid, {});
        updated.modelAssetGuid.Set(guid);
        updated.meshGpuHandleId = primitive.meshGpuHandleId;
        bounds = Renderer::PrimitiveGenerator::MakePrimitiveLocalBounds(services, guid);
    }
    else
    {
        const auto resources = Renderer::RegisterModelRenderResourcesForSubmesh(*services, guid, 0);
        if (!resources || resources->meshHandles.empty() || resources->modelAsset->GetMeshCount() != 1)
            return false;
        const auto& mesh = resources->modelAsset->GetMesh(0);
        const auto* entry = services->GetMeshGPURegistry().Find(resources->meshHandles.front());
        if (!entry || mesh.IsSkinned() || mesh.HasMorphTargets())
            return false;
        Renderer::PopulateMeshRenderer(updated, *resources, 0);
        bounds.Box = Renderer::ModelPartBounds(*resources->modelAsset, entry->bounds);
    }
    if (!updated.meshGpuHandleId)
        return false;
    // Extraction updates the existing instance when its mesh changes. Clearing
    // the instance index here leaves the old geometry resident and visible.
    world.AddComponentImmediate(entity, updated);
    if (auto* current = world.GetComponentForWrite<Components::LocalBounds>(entity))
        current->Box = bounds.Box;
    else
        world.AddComponentImmediate(entity, bounds);
    return true;
}

bool Write(const Binding& binding, const Value& value)
{
    Snapshot component;
    const auto* field = Find(binding, component);
    if (!field || value.index() != binding.Before.index())
        return false;
    auto* world = binding.World.Resolve();
    auto* data = component.data() + field->Offset;
    if (const auto* number = std::get_if<float>(&value))
    {
        if (field->Type != ECS::FieldTypeId::Float || field->Size != sizeof(float) || !std::isfinite(*number))
            return false;
        std::memcpy(data, number, sizeof(float));
    }
    else if (const auto* guid = std::get_if<GUID>(&value))
    {
        if (field->Type != ECS::FieldTypeId::AssetGuid || field->Size != sizeof(GUID))
            return false;
        if (ModelSlot(binding))
            return ReplaceModel(*world, binding.Entity, *guid);
        std::memcpy(data, guid, sizeof(GUID));
    }
    else
    {
        const auto& text = std::get<std::string>(value);
        if (field->Type != ECS::FieldTypeId::String || text.size() >= field->Size || text.find('\0') != std::string::npos)
            return false;
        std::fill_n(data, field->Size, 0);
        std::copy(text.begin(), text.end(), data);
    }
    return world->ApplyComponentBytesImmediate(binding.Entity, binding.Type, component);
}
} // namespace

std::optional<GameFieldEdit::Binding> GameFieldEdit::Bind(ECS::World& world, ECS::EntityHandle entity,
                                                         std::string_view component, std::string_view field)
{
    if (!world.IsValid(entity))
        return std::nullopt;
    const auto* tag = world.GetComponent<Components::SceneEntityTag>(entity);
    const auto type = Registry::FindByName(component);
    const auto* info = type ? Registry::FindField(type, field) : nullptr;
    if (!info || !tag || tag->View().empty() || Registry::IsComponentDoNotSerialize(type))
        return std::nullopt;
    Binding binding{HistoryWorldRef(&world), entity, world.GetLifecycleResetGeneration(), std::string(tag->View()),
                    type, std::string(info->Name), static_cast<AssetType>(info->AssetCategory), {}};
    auto current = Read(binding);
    if (!current)
        return std::nullopt;
    binding.Before = std::move(*current);
    return binding;
}

std::optional<float> GameFieldEdit::Binding::ReadNumber(std::vector<uint8_t>& scratch) const
{
    const auto* world = World.Resolve();
    if (!world || world->GetLifecycleResetGeneration() != Generation || !world->IsValid(Entity))
        return std::nullopt;
    const auto* tag = world->GetComponent<Components::SceneEntityTag>(Entity);
    const auto* field = Registry::FindField(Type, Field);
    using Flags = ECS::FieldFlags;
    if (!tag || tag->View() != SceneId || !field || field->Type != ECS::FieldTypeId::Float ||
        field->Size != sizeof(float) || static_cast<AssetType>(field->AssetCategory) != Category ||
        ECS::HasAnyFlag(field->Flags, Flags::Hidden | Flags::ReadOnly | Flags::Transient))
        return std::nullopt;

    // Reuse the buffer across updates. Only the prefix containing the field is needed.
    const std::size_t end = static_cast<std::size_t>(field->Offset) + sizeof(float);
    scratch.resize(end);
    std::size_t size = 0;
    if (!world->ReadComponentBytes(Entity, Type, scratch.data(), scratch.size(), size) || size < end)
        return std::nullopt;
    float value;
    std::memcpy(&value, scratch.data() + field->Offset, sizeof(value));
    return std::isfinite(value) ? std::optional(value) : std::nullopt;
}

bool GameFieldEdit::Binding::Current() const
{
    const auto* world = World.Resolve();
    return world && world->GetLifecycleResetGeneration() == Generation && Read(*this) == Before;
}

GameFieldEdit::Binding* GameFieldEdit::Replays::Find(const Binding& slot)
{
    for (auto& field : Fields)
    {
        if (field.Entity == slot.Entity && field.Type == slot.Type && field.Field == slot.Field &&
            field.SceneId == slot.SceneId && field.World.Resolve() == slot.World.Resolve())
            return &field;
    }
    return nullptr;
}

struct GameFieldEdit::Target
{
    using State = std::shared_ptr<Target>;
    Binding Slot;
    Value Last;
    std::string Gesture;
    EditorChangeNotifications* Notifications;
    std::weak_ptr<Replays> Events;

    // A gesture has only two durable values. The target owns both so history
    // can restore text and typed asset references without serializing a component.
    static bool Capture(const State& state, Snapshot& snapshot)
    {
        if (Read(state->Slot) != state->Last)
            return false;
        snapshot.assign(1, state->Last == state->Slot.Before ? 0 : 1);
        return true;
    }

    static bool Restore(const State& state, const Snapshot& snapshot)
    {
        return snapshot.size() == 1 && Read(state->Slot) == state->Last &&
               Write(state->Slot, snapshot.front() ? state->Last : state->Slot.Before);
    }

    static bool Replay(const State& state, const Snapshot& expected, const Snapshot& desired)
    {
        if (expected.size() != 1 || desired.size() != 1)
            return false;
        const auto& from = expected.front() ? state->Last : state->Slot.Before;
        const auto& to = desired.front() ? state->Last : state->Slot.Before;
        const auto events = state->Events.lock();
        auto* review = events && events->Reviewing && desired.front() ? events->Find(state->Slot) : nullptr;
        const auto current = Read(state->Slot);
        if (!current || (*current != from && (!review || *current != review->Before)) || !Write(state->Slot, to))
            return false;
        std::optional<Value> rebased;
        if (review)
        {
            if (*current != from)
            {
                rebased = *current;
                state->Slot.Before = *current;
            }
            review->Before = to;
        }
        if (events)
            events->Events.push_back({state->Gesture, !desired.front(), state->Slot.Entity,
                                      state->Slot.Type, std::move(rebased)});
        return true;
    }

    static void Notify(const State& state, EditChangeKind kind)
    {
        const auto& slot = state->Slot;
        if (auto* world = slot.World.Resolve(); world && state->Notifications && world->IsValid(slot.Entity))
            state->Notifications->NotifyComponentChanged({world, slot.Entity, slot.Type, kind});
    }
};

bool GameFieldEdit::Begin(const Binding& binding, std::string title, std::string gesture, UndoRedoService& undo,
                          EditorChangeNotifications* notifications, const std::shared_ptr<Replays>& events)
{
    if (!binding.Current() || m_Edit || undo.HasOpenInteractiveEdit())
        return false;
    m_Target = std::make_shared<Target>(Target{binding, binding.Before, std::move(gesture), notifications, events});
    m_Edit = undo.BeginInteractiveEdit(std::move(title),
        HistorySnapshotTarget(m_Target, &Target::Capture, &Target::Restore, &Target::Notify,
                              nullptr, nullptr, nullptr, nullptr, &Target::Replay));
    return static_cast<bool>(m_Edit);
}

bool GameFieldEdit::MatchesPreview(const Value& expected)
{
    if (const auto* number = std::get_if<float>(&expected))
        return m_Target->Slot.ReadNumber(m_PreviewScratch) == *number;
    return Read(m_Target->Slot) == expected;
}

bool GameFieldEdit::Preview(const Value& value)
{
    if (!m_Edit || !MatchesPreview(m_Target->Last))
        return false;
    // A held control can send the same snapped value each frame and on release.
    // Check the live field first so a competing edit still breaks the gesture.
    if (std::holds_alternative<float>(value) && value == m_Target->Last)
        return true;
    bool written = false;
    m_Edit.Preview([&] {
        written = Write(m_Target->Slot, value);
        if (written)
            m_Target->Last = value;
    });
    return written && m_Edit && MatchesPreview(value);
}

bool GameFieldEdit::Commit()
{
    if (!m_Edit || !MatchesPreview(m_Target->Last))
        return false;
    if (const auto events = m_Target->Events.lock(); events && events->Playing && !events->Find(m_Target->Slot))
        events->Fields.push_back(m_Target->Slot);
    m_Edit.Commit();
    m_Target.reset();
    return true;
}

void GameFieldEdit::Cancel()
{
    m_Edit.Cancel();
    m_Target.reset();
}
} // namespace GameEngine::Editor
