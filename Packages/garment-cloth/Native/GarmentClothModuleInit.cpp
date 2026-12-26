#include "GarmentClothComponent.h"
#include "GarmentClothSceneSchema.h"

#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "PluginAPI/EnginePlugin.h"

#include <type_traits>

namespace GameEngine::GarmentCloth
{
namespace
{

class GarmentClothEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "garment-cloth",
            "Garment Cloth",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::GarmentCloth>("GarmentCloth");
        static_assert(std::is_trivially_copyable_v<Components::GarmentCloth>,
                      "GarmentCloth default-bytes creator requires a trivially copyable component");
        const Components::GarmentCloth defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::GarmentCloth>(), &defaults, sizeof(defaults), /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterGarmentClothSceneSchemas();
    }
};

GarmentClothEnginePlugin& GetPlugin()
{
    static GarmentClothEnginePlugin plugin;
    return plugin;
}

struct GarmentClothRuntimeRegistrar
{
    GarmentClothRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

GarmentClothRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::GarmentCloth
