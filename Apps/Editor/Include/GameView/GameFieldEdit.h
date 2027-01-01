#pragma once

#include "AssetCore/AssetTypes.h"
#include "AssetCore/GUID.h"
#include "UndoRedo/History/HistoryWorldRef.h"
#include "UndoRedo/UndoRedoService.h"

#include <optional>
#include <variant>
#include <vector>

namespace GameEngine::Editor
{
class EditorChangeNotifications;

/// One authored field. Preview, cancellation, Undo and Play review each modify
/// only this field, even when the simulation has changed the rest of the component.
class GameFieldEdit
{
public:
    using Value = std::variant<float, GUID, std::string>;
    struct Binding
    {
        HistoryWorldRef World;
        ECS::EntityHandle Entity;
        uint64_t Generation = 0;
        std::string SceneId;
        ECS::ComponentTypeId Type{};
        std::string Field;
        AssetType Category = AssetType::Unknown;
        Value Before;
        std::optional<float> ReadNumber(std::vector<uint8_t>& scratch) const;
        bool Current() const;
    };
    struct Replay
    {
        std::string Gesture;
        bool Undo;
        ECS::EntityHandle Entity;
        ECS::ComponentTypeId Type;
        std::optional<Value> RebasedFrom;
    };
    struct Replays
    {
        std::vector<Replay> Events;
        // The first value in each Play sequence, advanced only by successful
        // review writes. Undo and Redo never rebase unrelated manual edits.
        std::vector<Binding> Fields;
        bool Playing = false;
        bool Reviewing = false;

        Binding* Find(const Binding& slot);
    };

    static std::optional<Binding> Bind(ECS::World& world, ECS::EntityHandle entity,
                                       std::string_view component, std::string_view field);
    bool Begin(const Binding& binding, std::string title, std::string gesture,
               UndoRedoService& undo, EditorChangeNotifications* notifications,
               const std::shared_ptr<Replays>& events);
    bool Preview(const Value& value);
    bool Commit();
    void Cancel();

private:
    bool MatchesPreview(const Value& expected);

    struct Target;
    std::shared_ptr<Target> m_Target;
    UndoRedoService::InteractiveEdit m_Edit;
    std::vector<uint8_t> m_PreviewScratch;
};
} // namespace GameEngine::Editor
