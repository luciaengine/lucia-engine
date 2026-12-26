#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "PluginAPI/EnginePlugin.h"
#include "SdfAndProcgeoComponent.h"
#include "SdfAndProcgeoSceneSchema.h"

#include <type_traits>

namespace GameEngine::SdfAndProcgeo
{
namespace
{

class SdfAndProcgeoEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "sdf-and-procgeo",
            "SDF & ProcGeo",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::SdfProceduralGeometry>("SdfProceduralGeometry");
        static_assert(std::is_trivially_copyable_v<Components::SdfProceduralGeometry>,
                      "SdfProceduralGeometry default-bytes creator requires a trivially copyable component");
        const Components::SdfProceduralGeometry defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::SdfProceduralGeometry>(),
            &defaults,
            sizeof(defaults),
            /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterSdfAndProcgeoSceneSchemas();
    }
};

SdfAndProcgeoEnginePlugin& GetPlugin()
{
    static SdfAndProcgeoEnginePlugin plugin;
    return plugin;
}

struct SdfAndProcgeoRuntimeRegistrar
{
    SdfAndProcgeoRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

SdfAndProcgeoRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::SdfAndProcgeo
