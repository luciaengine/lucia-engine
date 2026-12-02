#pragma once

#include <GameSDK/System.h>
#include "Platform/TouchEvent.h"

#include <optional>

namespace GameEngine::Input { class InputSystem; }

namespace PaddleDemo
{
// Two paddles and one ball in the XY plane. The player moves the left paddle with a drag,
// the left stick of a gamepad, or W/S and the arrow keys. The right paddle follows the ball.
// The system moves the entities of Paddle.scene by their names.
struct PaddleGameSystem : ECS::SystemBase
{
    void OnStart(ECS::World& world);
    void OnUpdate(ECS::World& world, float deltaTime);

  private:
    float ReadPlayerMove(float deltaTime);
    float ReadTouchDrag(const GameEngine::Input::InputSystem& input);
    void Serve(float directionX);
    void StepBall(float deltaTime);
    void BounceFromPaddle(float paddleX, float paddleY, float directionX);

    float m_PlayerY = 0.0f;
    float m_RivalY = 0.0f;
    float m_BallX = 0.0f;
    float m_BallY = 0.0f;
    float m_BallVelocityX = 0.0f;
    float m_BallVelocityY = 0.0f;
    float m_ServeDelay = 0.0f;
    float m_PreviousPointerY = 0.0f;
    float m_PreviousTouchY = 0.0f;
    bool m_PointerWasDown = false;
    std::optional<GameEngine::Platform::TouchId> m_Touch;
    int m_PlayerScore = 0;
    int m_RivalScore = 0;
    int m_ServeCount = 0;
};
} // namespace PaddleDemo
