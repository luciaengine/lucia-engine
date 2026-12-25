#include "PluginAPI/EnginePlugin.h"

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
