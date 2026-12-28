#include "CutscenePlayerComponent.h"
#include "CutscenePlayerSceneSchema.h"
#include "CutsceneSequencerSystem.h"
#include "DialogueComponent.h"
#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/FlatMap.h"
#include "Types/ScopedSubscription.h"

#include <type_traits>

namespace GameEngine::DialogueAndCutscenes
{
namespace
{

void ReleaseOnRemove(const ECS::World& world,
                     ECS::EntityHandle entity,
                     Components::CutscenePlayer& /*comp*/)
{
    CutsceneSequencerSystem::ReleaseEntity(world.GetWorldId(), entity.Bits());
}

class DialogueAndCutscenesEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "dialogue-and-cutscenes",
            "Dialogue & Cutscenes",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::DialogueActor>("DialogueActor");
        static_assert(std::is_trivially_copyable_v<Components::DialogueActor>,
                      "DialogueActor default-bytes creator requires a trivially copyable component");
        const Components::DialogueActor dialogueDefaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::DialogueActor>(),
            &dialogueDefaults,
            sizeof(dialogueDefaults),
            /*addable=*/true);

        ECS::ComponentRegistry::RegisterComponent<Components::CutscenePlayer>("CutscenePlayer");
        static_assert(std::is_trivially_copyable_v<Components::CutscenePlayer>,
                      "CutscenePlayer default-bytes creator requires a trivially copyable component");
        const Components::CutscenePlayer playerDefaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::CutscenePlayer>(),
            &playerDefaults,
            sizeof(playerDefaults),
            /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterCutscenePlayerSceneSchemas();
    }

    void RegisterWorldHooks(ECS::World& world) override
    {
        m_RemoveHooks.InsertOrAssign(
            world.GetWorldId(),
            world.SubscribeOnRemove<Components::CutscenePlayer>(&ReleaseOnRemove));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& /*context*/) override
    {
        builder.Add<CutsceneSequencerSystem>(
            "CutsceneSequencerSystem",
            ECS::SystemPhase::Early,
            17,
            {});
    }

    void OnRuntimeShutdown() override
    {
        m_RemoveHooks.Clear();
        CutsceneSequencerSystem::ReleaseAll();
    }

private:
    FlatMap<std::uint64_t, ScopedSubscription> m_RemoveHooks;
};

DialogueAndCutscenesEnginePlugin& GetPlugin()
{
    static DialogueAndCutscenesEnginePlugin plugin;
    return plugin;
}

struct DialogueAndCutscenesRuntimeRegistrar
{
    DialogueAndCutscenesRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

DialogueAndCutscenesRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::DialogueAndCutscenes
