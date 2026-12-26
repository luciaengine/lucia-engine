#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::AssetBakers
{
namespace
{

class AssetBakersEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "asset-bakers",
            "Asset Bakers",
            "0.1.0",
            true};
        return kDescriptor;
    }
};

AssetBakersEnginePlugin& GetPlugin()
{
    static AssetBakersEnginePlugin plugin;
    return plugin;
}

struct AssetBakersRuntimeRegistrar
{
    AssetBakersRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

AssetBakersRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::AssetBakers
