#pragma once

#include "GameView/GameFieldEdit.h"
#include "Mathematics/Angle.h"

#include <cmath>

#include <chrono>

namespace GameEngine::Editor
{
class EditorChangeNotifications;

/// Full field of view from the corresponding perspective projection scale.
inline float FullAngleDegFromCotHalf(float cotHalfAngle)
{
    return Mathematics::ToDegrees(2.0f * std::atan(1.0f / cotHalfAngle));
}

/// The primary Game View's last declaration. A wait can retain a previous frame.
struct GameCameraFrame
{
    ECS::EntityHandleRun Run;
    ECS::EntityHandle Entity;
    uint64_t WorldGeneration = 0;
    uint64_t FrameIndex = 0;
    uint32_t ViewId = 0;
    float VerticalDegrees = 0;
    bool WaitingForExtraction = false;
    // Start of this frame's successful declaration, or zero when unavailable.
    std::chrono::steady_clock::time_point DeclarationStart{};
};

/// One interactive edit. The history target stores only the vertical angle, so
/// keeping a Play edit cannot copy a simulated pose or unrelated camera fields.
class GameCameraLens
{
public:
    using Replays = GameFieldEdit::Replays;

    /// Checks the authored identity, projection and reflected write policy.
    static bool Read(const GameCameraFrame& frame, std::string& sceneId, float& degrees, std::string& reason);

    bool Begin(const GameCameraFrame& frame, const std::string& sceneId, float before, std::string gesture,
               UndoRedoService& undo, EditorChangeNotifications* notifications, const std::shared_ptr<Replays>& replays,
               std::string title = {});
    bool Preview(float degrees);
    bool Commit();
    void Cancel();

private:
    GameCameraFrame m_Frame;
    GameFieldEdit m_Edit;
};
} // namespace GameEngine::Editor
