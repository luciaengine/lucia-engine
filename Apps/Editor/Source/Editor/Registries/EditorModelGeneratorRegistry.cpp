#include "Editor/Registries/EditorModelGeneratorRegistry.h"

#include <utility>

namespace GameEngine::Editor
{
EditorModelGeneratorRegistry& EditorModelGeneratorRegistry::Get()
{
    static EditorModelGeneratorRegistry s_Instance;
    return s_Instance;
}

void EditorModelGeneratorRegistry::RegisterProvider(std::shared_ptr<IModelGeneratorProvider> provider)
{
    std::lock_guard lock(m_Mutex);
    m_Provider = std::move(provider);
}

void EditorModelGeneratorRegistry::UnregisterProvider(const IModelGeneratorProvider* provider)
{
    std::lock_guard lock(m_Mutex);
    if (m_Provider.get() == provider)
        m_Provider.reset();
}

std::shared_ptr<IModelGeneratorProvider> EditorModelGeneratorRegistry::GetProvider() const
{
    std::lock_guard lock(m_Mutex);
    return m_Provider;
}
} // namespace GameEngine::Editor
