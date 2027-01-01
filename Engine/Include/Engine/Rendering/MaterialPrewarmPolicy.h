#pragma once

namespace GameEngine::Engine::Renderer
{
/// Selects speculative shader work. Draws can still request any variant.
enum class MaterialPrewarmPolicy
{
    Full,
    StaticColor
};

/// Set before loading a project. The default is Full. Queued work keeps its original variant set.
void SetMaterialPrewarmPolicy(MaterialPrewarmPolicy policy);

/// Returns the policy for new material warm-up requests.
MaterialPrewarmPolicy GetMaterialPrewarmPolicy();
} // namespace GameEngine::Engine::Renderer
