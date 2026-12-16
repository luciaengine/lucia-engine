// Explicit cross-DLL instantiation for NetworkingECS components.
// See ECS/ECSTemplates.h for the rationale (GE_INSTANTIATE_ENGINE_COMPONENT).

#include "NetworkingECS/Components/NetIdentity.h"
#include "NetworkingECS/Components/ReplicatedState.h"
#include "NetworkingECS/Components/ReplicatedTransform.h"

#include "ECS/ECSTemplates.h"

namespace GameEngine::ECS
{
    GE_INSTANTIATE_ENGINE_COMPONENT(NetworkingECS::NetIdentity);
    GE_INSTANTIATE_ENGINE_COMPONENT(NetworkingECS::ReplicatedTransform);
    GE_INSTANTIATE_ENGINE_COMPONENT(NetworkingECS::ReplicatedState);
} // namespace GameEngine::ECS
