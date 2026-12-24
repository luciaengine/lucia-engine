#include "Editor/Registries/EditorModuleActivation.h"

#include <mutex>
#include <utility>

namespace GameEngine::Editor
{
namespace
{

std::mutex& ResolverMutex()
{
    static std::mutex s_Mutex;
    return s_Mutex;
}

EditorModuleAvailabilityResolver& ResolverSlot()
{
    static EditorModuleAvailabilityResolver s_Resolver;
    return s_Resolver;
}

} // namespace

void SetEditorModuleAvailabilityResolver(EditorModuleAvailabilityResolver resolver)
{
    std::lock_guard<std::mutex> lock(ResolverMutex());
    ResolverSlot() = std::move(resolver);
}

bool IsEditorModuleActive(std::string_view moduleId)
{
    if (moduleId.empty())
        return true;
    EditorModuleAvailabilityResolver resolver;
    {
        std::lock_guard<std::mutex> lock(ResolverMutex());
        resolver = ResolverSlot();
    }
    return !resolver || resolver(moduleId);
}

bool IsEditorModuleActive(const ECS::ModuleRegistrationStamp& module)
{
    if (!module.IsSet())
        return true;
    return IsEditorModuleActive(module.ModuleId);
}

} // namespace GameEngine::Editor
