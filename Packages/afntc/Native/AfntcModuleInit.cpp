#include "AfntcComponent.h"
#include "AfntcRuntimeSystem.h"
#include "AfntcSceneSchema.h"
#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "PluginAPI/EnginePlugin.h"

#include <type_traits>

namespace GameEngine::Afntc
{
namespace
{

class AfntcEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "afntc",
            "AF-NTC Neural Texture Compression",
            "0.2.0",
            true};
        return kDescriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::AfntcSurface>("AfntcSurface");
        static_assert(std::is_trivially_copyable_v<Components::AfntcSurface>,
                      "AfntcSurface default-bytes creator requires a trivially copyable component");
        const Components::AfntcSurface defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::AfntcSurface>(), &defaults, sizeof(defaults), /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterAfntcSceneSchemas();
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& context) override
    {
        builder.Add<AfntcRuntimeSystem>(
            "AfntcRuntime",
            ECS::SystemPhase::Extraction,
            2,
            {"TransformHierarchy", ECS::OptionalDependency("TransformHierarchyLate")},
            context.RenderServices);
    }
};

AfntcEnginePlugin& GetPlugin()
{
    static AfntcEnginePlugin plugin;
    return plugin;
}

struct AfntcRuntimeRegistrar
{
    AfntcRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

AfntcRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::Afntc
