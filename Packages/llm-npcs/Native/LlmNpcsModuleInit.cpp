#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "LlmNpcComponent.h"
#include "LlmNpcSceneSchema.h"
#include "PluginAPI/EnginePlugin.h"

#include <type_traits>

namespace GameEngine::LlmNpcs
{
namespace
{

class LlmNpcsEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "llm-npcs",
            "LLM NPCs",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::LlmNpc>("LlmNpc");
        static_assert(std::is_trivially_copyable_v<Components::LlmNpc>,
                      "LlmNpc default-bytes creator requires a trivially copyable component");
        const Components::LlmNpc defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::LlmNpc>(), &defaults, sizeof(defaults), /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterLlmNpcSceneSchemas();
    }
};

LlmNpcsEnginePlugin& GetPlugin()
{
    static LlmNpcsEnginePlugin plugin;
    return plugin;
}

struct LlmNpcsRuntimeRegistrar
{
    LlmNpcsRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

LlmNpcsRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::LlmNpcs
