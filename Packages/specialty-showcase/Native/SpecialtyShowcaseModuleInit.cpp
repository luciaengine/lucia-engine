#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::SpecialtyShowcase
{
namespace
{

class SpecialtyShowcaseEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "specialty-showcase",
            "Specialty Showcase",
            "0.1.0",
            true};
        return kDescriptor;
    }
};

SpecialtyShowcaseEnginePlugin& GetPlugin()
{
    static SpecialtyShowcaseEnginePlugin plugin;
    return plugin;
}

struct SpecialtyShowcaseRuntimeRegistrar
{
    SpecialtyShowcaseRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

SpecialtyShowcaseRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::SpecialtyShowcase
