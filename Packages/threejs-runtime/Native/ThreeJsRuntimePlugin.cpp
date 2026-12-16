#include "ThreeJsRuntimePlugin.h"

#include "Core/ThreeJsRuntimeSystem.h"
#include "Core/ThreeJsSceneSchema.h"
#include "ECS/SystemScheduling.h"
#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::ThreeJsRuntime
{
namespace
{

class ThreeJsEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{"threejs-runtime", "Three.js Native Runtime", "0.1.0", true};
        return descriptor;
    }

    void RegisterEngineComponents() override { RegisterThreeJsSceneComponent(); }

    void RegisterSceneSchemas() override { RegisterThreeJsSceneSchema(); }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& context) override
    {
        builder.Add<ThreeJsRuntimeSystem>("ThreeJsRuntime", ECS::SystemPhase::Early, 0, {},
                                          context.RenderServices);
    }

    void OnRuntimeInitialized(Plugins::EnginePluginContext& context) override
    {
        m_RenderServices = context.RenderServices;
    }

    void OnRuntimeShutdown() override
    {
        if (m_RenderServices)
            m_RenderServices->ClearExternalRuntimePresentCallback(nullptr);
        m_RenderServices = nullptr;
    }

private:
    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
};

ThreeJsEnginePlugin& GetPlugin()
{
    static ThreeJsEnginePlugin plugin;
    return plugin;
}

} // namespace

void RegisterThreeJsRuntimeEnginePlugin()
{
    Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
}

} // namespace GameEngine::ThreeJsRuntime
