#pragma once

#include "Animation/SpriteAnimGraph.h"
#include "Components/Animation/AnimatedSprite2D.h"
#include "Sprite2D/SpriteFrames.h"
#include "Sprite2D/SpritePlayback.h"

namespace GameEngine::Engine::Renderer
{

/**
 * @brief Advances a SpriteAnimGraphInstance using the current clip duration from
 * `frames` and applies the resolved state onto `sprite`.
 */
inline bool StepAndApplySpriteAnimGraph(Animation::SpriteAnimGraphInstance& instance,
                                        const Sprite2D::SpriteFrames* frames,
                                        float32 deltaSeconds,
                                        Components::AnimatedSprite2D& sprite)
{
    float32 clipDuration = 0.0f;
    if (frames)
    {
        if (const auto* state = instance.CurrentState())
        {
            if (const auto* anim = frames->FindAnimation(state->AnimationName))
                clipDuration = Sprite2D::SpriteAnimationDuration(*anim);
        }
    }

    const bool transitioned = instance.Update(deltaSeconds, clipDuration);
    const auto* state = instance.CurrentState();
    if (!state)
        return transitioned;

    sprite.SetAnimationName(state->AnimationName);
    sprite.SpeedScale = state->SpeedScale;
    sprite.FlipX = state->FlipX;
    sprite.FlipY = state->FlipY;
    sprite.Playing = false; // Graph drives absolute state time.

    if (frames)
    {
        if (const auto* anim = frames->FindAnimation(state->AnimationName))
        {
            sprite.TimeSeconds = Sprite2D::NormalizeSpriteTime(*anim, instance.StateTimeSeconds());
            return transitioned;
        }
    }
    sprite.TimeSeconds = instance.StateTimeSeconds();
    return transitioned;
}

} // namespace GameEngine::Engine::Renderer
