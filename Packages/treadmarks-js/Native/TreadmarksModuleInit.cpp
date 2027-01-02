#include "TreadmarksComponent.h"
#include "TreadmarksSceneSchema.h"

#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "PluginAPI/EnginePlugin.h"

#include <type_traits>

namespace GameEngine::Treadmarks
{
namespace
{

class TreadmarksEnginePlugin final : public Plugins::IEnginePlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDesc{
            "com.lucia.treadmarks-js",
            "TreadmarksJS",
            "0.1.0",
            true};
        return kDesc;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::TreadmarksSurface>("TreadmarksSurface");
        static_assert(std::is_trivially_copyable_v<Components::TreadmarksSurface>,
                      "TreadmarksSurface default-bytes creator requires a trivially copyable component");
        const Components::TreadmarksSurface defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::TreadmarksSurface>(),
            &defaults,
            sizeof(defaults),
            /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterTreadmarksSceneSchema();
    }
};

TreadmarksEnginePlugin& GetPlugin()
{
    static TreadmarksEnginePlugin plugin;
    return plugin;
}

struct TreadmarksModuleRegistrar
{
    TreadmarksModuleRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

TreadmarksModuleRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::Treadmarks
