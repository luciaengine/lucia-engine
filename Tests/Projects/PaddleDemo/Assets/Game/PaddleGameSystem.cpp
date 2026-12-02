#include "Game/PaddleGameSystem.h"

#include "Components/Name.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "Input/InputScriptApi.h"
#include "Input/InputSystem.h"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace PaddleDemo
{
namespace
{
// World units. The camera of Paddle.scene sees the whole field.
constexpr float kFieldHalfHeight = 9.0f;
constexpr float kPaddleX = 15.0f;
constexpr float kPaddleHalfHeight = 2.0f;
constexpr float kPaddleHalfWidth = 0.3f;
constexpr float kBallHalfSize = 0.35f;
constexpr float kGoalX = 17.5f;

// World units per second.
constexpr float kPlayerSpeed = 16.0f;
constexpr float kRivalSpeed = 9.0f;
constexpr float kServeSpeed = 11.0f;
constexpr float kMaxBallSpeed = 26.0f;
constexpr float kSpeedGainPerHit = 1.06f;
// The vertical speed the ball gets when it hits the end of a paddle, as a part of its speed.
constexpr float kPaddleDeflection = 0.75f;

constexpr float kServeDelaySeconds = 0.8f;
constexpr float kMaxStepSeconds = 1.0f / 30.0f;
constexpr int kWinningScore = 5;
// A drag of this many pixels moves the paddle across the whole field.
constexpr float kDragPixelsPerField = 700.0f;
constexpr float kStickDeadZone = 0.2f;

constexpr std::string_view kPlayerPipPrefix = "PlayerPip";
constexpr std::string_view kRivalPipPrefix = "RivalPip";
constexpr float kPipScale = 0.6f;

void SetPipVisible(GameEngine::Components::Transform& transform, std::string_view name, std::string_view prefix,
                   int score)
{
    const int index = name.back() - '0';
    const float scale = index < score ? kPipScale : 0.0f;
    transform.SetScale(scale, scale, scale);
}
} // namespace

void PaddleGameSystem::OnStart(ECS::World&)
{
    Serve(1.0f);
}

void PaddleGameSystem::OnUpdate(ECS::World& world, float deltaTime)
{
    const float step = std::min(deltaTime, kMaxStepSeconds);
    const float paddleLimit = kFieldHalfHeight - kPaddleHalfHeight;
    m_PlayerY = std::clamp(m_PlayerY + ReadPlayerMove(step), -paddleLimit, paddleLimit);
    const float rivalMove = std::clamp(m_BallY - m_RivalY, -kRivalSpeed * step, kRivalSpeed * step);
    m_RivalY = std::clamp(m_RivalY + rivalMove, -paddleLimit, paddleLimit);
    StepBall(step);

    world.Query<ECS::Read<GameEngine::Components::Name>, ECS::Write<GameEngine::Components::Transform>>().Each(
        [this](const GameEngine::Components::Name& entityName, GameEngine::Components::Transform& transform)
        {
            const std::string_view name = entityName.View();
            if (name == "PlayerPaddle")
                transform.Position.Y = m_PlayerY;
            else if (name == "RivalPaddle")
                transform.Position.Y = m_RivalY;
            else if (name == "Ball")
            {
                transform.Position.X = m_BallX;
                transform.Position.Y = m_BallY;
            }
            else if (name.starts_with(kPlayerPipPrefix))
                SetPipVisible(transform, name, kPlayerPipPrefix, m_PlayerScore);
            else if (name.starts_with(kRivalPipPrefix))
                SetPipVisible(transform, name, kRivalPipPrefix, m_RivalScore);
        });
}

// The paddle movement for this frame, in world units. Up is positive.
float PaddleGameSystem::ReadPlayerMove(float deltaTime)
{
    const GameEngine::Input::InputSystem* input = GameEngine::EngineCore::GetInstance().GetRuntimeInput();
    if (!input)
        return 0.0f;

    float move = 0.0f;
    if (!input->GetTouchEvents().empty() || !input->GetTouches().empty())
    {
        move += ReadTouchDrag(*input);
        m_PointerWasDown = false;
    }
    else
    {
        // Pointer Y grows down the screen.
        const float pointerY = input->GetMousePosition().y;
        const bool pointerDown = input->IsMouseButtonDown(0);
        if (pointerDown && m_PointerWasDown)
            move += (m_PreviousPointerY - pointerY) * (2.0f * kFieldHalfHeight / kDragPixelsPerField);
        m_PreviousPointerY = pointerY;
        m_PointerWasDown = pointerDown;
    }

    // The shared gamepad API reports positive stick Y up.
    const float stick = input->GetGamepadAxis(0, GameEngine::Input::GamepadAxis::LeftY);
    if (std::abs(stick) > kStickDeadZone)
        move += stick * kPlayerSpeed * deltaTime;

    using GameEngine::Input::Key;
    if (input->IsKeyDown(static_cast<int>(Key::W)) || input->IsKeyDown(static_cast<int>(Key::Up)))
        move += kPlayerSpeed * deltaTime;
    if (input->IsKeyDown(static_cast<int>(Key::S)) || input->IsKeyDown(static_cast<int>(Key::Down)))
        move -= kPlayerSpeed * deltaTime;
    return move;
}

float PaddleGameSystem::ReadTouchDrag(const GameEngine::Input::InputSystem& input)
{
    using GameEngine::Platform::TouchPhase;
    float move = 0.0f;
    for (const auto& event : input.GetTouchEvents())
    {
        if (!m_Touch && event.Phase == TouchPhase::Began)
        {
            m_Touch = event.Id;
            m_PreviousTouchY = event.Position.y;
        }
        if (m_Touch != event.Id)
            continue;
        if (event.Phase == TouchPhase::Moved || event.Phase == TouchPhase::Ended)
            move += (m_PreviousTouchY - event.Position.y) * 2.0f * kFieldHalfHeight;
        m_PreviousTouchY = event.Position.y;
        if (event.Phase == TouchPhase::Ended || event.Phase == TouchPhase::Canceled)
            m_Touch.reset();
    }
    const auto touches = input.GetTouches();
    if (!m_Touch && !touches.empty())
    {
        m_Touch = touches.front().Id;
        m_PreviousTouchY = touches.front().Position.y;
    }
    return move;
}

// Puts the ball in the center. It starts to move after kServeDelaySeconds.
void PaddleGameSystem::Serve(float directionX)
{
    // The serve goes up, then down, in turn.
    const float directionY = (m_ServeCount++ % 2 == 0) ? 0.35f : -0.35f;
    m_BallX = 0.0f;
    m_BallY = 0.0f;
    m_BallVelocityX = directionX * kServeSpeed;
    m_BallVelocityY = directionY * kServeSpeed;
    m_ServeDelay = kServeDelaySeconds;
}

void PaddleGameSystem::StepBall(float deltaTime)
{
    if (m_ServeDelay > 0.0f)
    {
        m_ServeDelay -= deltaTime;
        return;
    }
    m_BallX += m_BallVelocityX * deltaTime;
    m_BallY += m_BallVelocityY * deltaTime;

    const float wallLimit = kFieldHalfHeight - kBallHalfSize;
    if (std::abs(m_BallY) > wallLimit)
    {
        m_BallY = std::copysign(2.0f * wallLimit - std::abs(m_BallY), m_BallY);
        m_BallVelocityY = -m_BallVelocityY;
    }

    BounceFromPaddle(-kPaddleX, m_PlayerY, 1.0f);
    BounceFromPaddle(kPaddleX, m_RivalY, -1.0f);

    if (std::abs(m_BallX) < kGoalX)
        return;
    const bool playerScored = m_BallX > 0.0f;
    int& score = playerScored ? m_PlayerScore : m_RivalScore;
    if (++score > kWinningScore)
    {
        m_PlayerScore = 0;
        m_RivalScore = 0;
    }
    // The side that lost the point receives the serve.
    Serve(playerScored ? 1.0f : -1.0f);
}

// Sends the ball back along directionX when it moves into the paddle at paddleX.
void PaddleGameSystem::BounceFromPaddle(float paddleX, float paddleY, float directionX)
{
    const bool movesToPaddle = m_BallVelocityX * directionX < 0.0f;
    const bool touchesX = std::abs(m_BallX - paddleX) <= kPaddleHalfWidth + kBallHalfSize;
    const float offsetY = m_BallY - paddleY;
    if (!movesToPaddle || !touchesX || std::abs(offsetY) > kPaddleHalfHeight + kBallHalfSize)
        return;

    const float speed = std::min(std::hypot(m_BallVelocityX, m_BallVelocityY) * kSpeedGainPerHit, kMaxBallSpeed);
    const float deflection = std::clamp(offsetY / kPaddleHalfHeight, -1.0f, 1.0f) * kPaddleDeflection;
    m_BallVelocityY = speed * deflection;
    m_BallVelocityX = directionX * std::sqrt(speed * speed - m_BallVelocityY * m_BallVelocityY);
    m_BallX = paddleX + directionX * (kPaddleHalfWidth + kBallHalfSize);
    constexpr GameEngine::Input::RumbleEffect kHitPulse{0.5f, 0.25f, std::chrono::milliseconds(80)};
    if (auto* input = GameEngine::EngineCore::GetInstance().GetRuntimeInput())
        input->Rumble(kHitPulse);
}
} // namespace PaddleDemo
