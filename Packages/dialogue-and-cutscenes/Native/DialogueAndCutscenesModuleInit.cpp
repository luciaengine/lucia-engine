#include "DialogueComponent.h"
#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "PluginAPI/EnginePlugin.h"

#include <type_traits>

namespace GameEngine::DialogueAndCutscenes
{
namespace
{

class DialogueAndCutscenesEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "dialogue-and-cutscenes",
            "Dialogue & Cutscenes",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::DialogueActor>("DialogueActor");
        static_assert(std::is_trivially_copyable_v<Components::DialogueActor>,
                      "DialogueActor default-bytes creator requires a trivially copyable component");
        const Components::DialogueActor defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::DialogueActor>(), &defaults, sizeof(defaults), /*addable=*/true);
    }
};

DialogueAndCutscenesEnginePlugin& GetPlugin()
{
    static DialogueAndCutscenesEnginePlugin plugin;
    return plugin;
}

struct DialogueAndCutscenesRuntimeRegistrar
{
    DialogueAndCutscenesRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

DialogueAndCutscenesRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::DialogueAndCutscenes
