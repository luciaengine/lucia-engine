#include "FoilPlugin.h"

#include "FoilProvider.h"

#include "Assets/MeshUVUnwrap.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/ScopedSubscription.h"

namespace GameEngine::Foil
{
namespace
{

class FoilEnginePlugin final : public Plugins::IEnginePlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{"foil", "Foil UV Unwrapper", "0.1.0", true};
        return descriptor;
    }

    void OnRuntimeInitialized(Plugins::EnginePluginContext& /*context*/) override
    {
#if defined(GE_FOIL_HAS_RUST)
        m_ProviderSubscription = RegisterMeshUVUnwrapProvider(
            "foil", [](const UVUnwrapRawMeshInput& input, const UVUnwrapOptions& options, UVUnwrapRawOutput& output) {
                return FoilUnwrapRawMesh(input, options, output);
            });
#endif
    }

    void OnRuntimeShutdown() override { m_ProviderSubscription.Reset(); }

  private:
    ScopedSubscription m_ProviderSubscription;
};

FoilEnginePlugin& GetPlugin()
{
    static FoilEnginePlugin plugin;
    return plugin;
}

} // namespace

void RegisterFoilEnginePlugin()
{
    Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
}

} // namespace GameEngine::Foil
