#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::PixelAndTileTools
{
namespace
{

class PixelAndTileToolsEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "pixel-and-tile-tools",
            "Pixel & Tile Tools",
            "0.1.0",
            true};
        return kDescriptor;
    }
};

PixelAndTileToolsEnginePlugin& GetPlugin()
{
    static PixelAndTileToolsEnginePlugin plugin;
    return plugin;
}

struct PixelAndTileToolsRuntimeRegistrar
{
    PixelAndTileToolsRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

PixelAndTileToolsRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::PixelAndTileTools
