#include "PluginAPI/EnginePlugin.h"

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
