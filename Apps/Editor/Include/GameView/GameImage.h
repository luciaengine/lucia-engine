#pragma once

#include "GameView/GameFieldEdit.h"
#include "GameView/GamePicture.h"

namespace GameEngine::Editor
{
/// An authored image in a saved scene. The history step retains the source bindings
/// and the picked pose, never the transient play entity's rendering state.
struct GameImage
{
    GameImageFrame Frame;
    std::string Name;
    GUID Identity, Texture, Material;
    uint32_t TextureWidth = 0;

    ECS::EntityHandle Place(ECS::World& world, UndoRedoService& undo, EditorChangeNotifications* notifications,
                            const std::shared_ptr<GameFieldEdit::Replays>& events) const;
};
} // namespace GameEngine::Editor
