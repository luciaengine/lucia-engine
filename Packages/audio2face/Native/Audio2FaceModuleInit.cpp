#include "Audio2FaceComponent.h"
#include "Audio2FaceSceneSchema.h"
#include "Audio2FaceSystem.h"

#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/FlatMap.h"
#include "Types/ScopedSubscription.h"

#include <cstdint>
#include <type_traits>

namespace GameEngine::Audio2Face
{
namespace
{

void ReleaseOnRemove(const ECS::World& world, ECS::EntityHandle entity, Components::Audio2Face& /*comp*/)
{
    Audio2FaceSystem::ReleaseEntity(world.GetWorldId(), entity);
}

class Audio2FaceEnginePlugin final : public Plugins::IEnginePlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "audio2face", "Audio2Face", "0.1.0", true};
        return descriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::Audio2Face>("Audio2Face");
        static_assert(std::is_trivially_copyable_v<Components::Audio2Face>,
                      "Audio2Face default-bytes creator requires a trivially copyable component");
        const Components::Audio2Face defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::Audio2Face>(), &defaults, sizeof(defaults), /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterAudio2FaceSceneSchemas();
    }

    void RegisterWorldHooks(ECS::World& world) override
    {
        m_RemoveHooks.InsertOrAssign(
            world.GetWorldId(),
            world.SubscribeOnRemove<Components::Audio2Face>(&ReleaseOnRemove));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& /*context*/) override
    {
        builder.Add<Audio2FaceSystem>(
            "Audio2FaceEvaluation",
            ECS::SystemPhase::Animation,
            5,
            {});
    }

    void OnRuntimeShutdown() override
    {
        m_RemoveHooks.Clear();
        Audio2FaceSystem::ClearAll();
    }

  private:
    FlatMap<std::uint64_t, ScopedSubscription> m_RemoveHooks;
};

Audio2FaceEnginePlugin& GetPlugin()
{
    static Audio2FaceEnginePlugin plugin;
    return plugin;
}

struct Audio2FaceModuleRegistrar
{
    Audio2FaceModuleRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

Audio2FaceModuleRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::Audio2Face
