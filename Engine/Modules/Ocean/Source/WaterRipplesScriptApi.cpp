#include "Ocean/WaterRipplesScriptApi.h"

#include "Core/Engine.h"
#include "ECS/Entity.h"
#include "Engine/Rendering/RenderServices.h"
#include "Ocean/WaterRippleFeature.h"

#include <cmath>

namespace GameEngine::Ocean::Script
{
namespace
{
WaterRippleFeature* FindRippleFeature()
{
    auto* services = EngineCore::GetInstance().GetRenderServices();
    return services ? services->GetFeature<WaterRippleFeature>() : nullptr;
}
} // namespace

bool InjectSplash(ECS::World& world, Mathematics::WorldPosition position, float radiusMeters, float strength)
{
    auto* feature = FindRippleFeature();
    if (!feature)
        return false;
    if (!std::isfinite(position.X) || !std::isfinite(position.Y) || !std::isfinite(position.Z))
        return false;
    if (!std::isfinite(radiusMeters) || radiusMeters <= 0.0f || !std::isfinite(strength) || strength == 0.0f)
        return false;
    return feature->InjectSplash(world.GetWorldId(), static_cast<float>(position.X),
                                 static_cast<float>(position.Y), static_cast<float>(position.Z),
                                 radiusMeters, strength);
}

float SampleHeight(ECS::World& world, Mathematics::WorldPosition position)
{
    const auto* feature = FindRippleFeature();
    if (!feature)
        return 0.0f;
    if (!std::isfinite(position.X) || !std::isfinite(position.Y) || !std::isfinite(position.Z))
        return 0.0f;
    return feature->SampleAnyHeightWorld(world.GetWorldId(), static_cast<float>(position.X),
                                         static_cast<float>(position.Y), static_cast<float>(position.Z));
}

bool HasPools(ECS::World& world)
{
    const auto* feature = FindRippleFeature();
    return feature && feature->HasPoolsInWorld(world.GetWorldId());
}

} // namespace GameEngine::Ocean::Script
