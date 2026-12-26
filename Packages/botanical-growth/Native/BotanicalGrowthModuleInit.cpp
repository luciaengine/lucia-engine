#include "BotanicalGrowthComponent.h"
#include "BotanicalGrowthSceneSchema.h"
#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "PluginAPI/EnginePlugin.h"

#include <type_traits>

namespace GameEngine::BotanicalGrowth
{
namespace
{

class BotanicalGrowthEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "botanical-growth",
            "Botanical Growth",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::BotanicalGrowth>("BotanicalGrowth");
        static_assert(std::is_trivially_copyable_v<Components::BotanicalGrowth>,
                      "BotanicalGrowth default-bytes creator requires a trivially copyable component");
        const Components::BotanicalGrowth defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::BotanicalGrowth>(),
            &defaults,
            sizeof(defaults),
            /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterBotanicalGrowthSceneSchemas();
    }
};

BotanicalGrowthEnginePlugin& GetPlugin()
{
    static BotanicalGrowthEnginePlugin plugin;
    return plugin;
}

struct BotanicalGrowthRuntimeRegistrar
{
    BotanicalGrowthRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

BotanicalGrowthRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::BotanicalGrowth
