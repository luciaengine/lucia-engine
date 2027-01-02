#include "NedoBakerComponent.h"
#include "NedoBakerSceneSchema.h"

#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "PluginAPI/EnginePlugin.h"

#include <type_traits>

namespace GameEngine::NedoBaker
{
namespace
{

class NedoBakerEnginePlugin final : public Plugins::IEnginePlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDesc{
            "com.lucia.nedo-baker",
            "NeDO Cloth Baker",
            "0.7.1",
            true};
        return kDesc;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::NedoBaker>("NedoBaker");
        static_assert(std::is_trivially_copyable_v<Components::NedoBaker>,
                      "NedoBaker default-bytes creator requires a trivially copyable component");
        const Components::NedoBaker defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::NedoBaker>(),
            &defaults,
            sizeof(defaults),
            /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterNedoBakerSceneSchema();
    }
};

NedoBakerEnginePlugin& GetPlugin()
{
    static NedoBakerEnginePlugin plugin;
    return plugin;
}

struct NedoBakerModuleRegistrar
{
    NedoBakerModuleRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

NedoBakerModuleRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::NedoBaker
