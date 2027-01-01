#include "Core/Engine.h"
#include "DebugServer/DebugServerReply.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECSModules/Rendering/RenderingLoop.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "GameFeelComponent.h"
#include "GameFeelInspector.h"
#include "GameFeelSystem.h"
#include "InspectorRegistry.h"
#include "PluginAPI/EnginePlugin.h"

#include <chrono>

namespace GameEngine::GameFeel
{
namespace
{

constexpr const char* kAssetSourceAlias = "game-feel";
constexpr const char* kChromeStyleAssetPath = "UI/GameFeelChrome.css";

bool MatchesImpact(const nlohmann::json& request, const ECS::EntityHandle entity, float ms)
{
    nlohmann::json controls;
    if (!Editor::EditorPluginRegistry::Get().TryInvokeCommand(
            "creator_list_tuning_keys", {{"targetEntityId", entity.ToString()}}, controls)
        || !controls.contains("keys") || !request.contains("bindingId"))
        return false;
    for (const char* name : {"projectSessionEpoch", "expectedDocumentRevision"})
    {
        if (!request.contains(name) || !request.at(name).is_number_integer() || request.at(name) != controls.at(name))
            return false;
    }
    for (const auto& key : controls.at("keys"))
    {
        if (key.at("keyId") == "impact.pause" && key.at("bindingId") == request.at("bindingId") &&
            key.at("effectiveValue") == ms)
            return true;
    }
    return false;
}

class GameFeelEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "com.lucia.game-feel.editor",
            "Game Feel Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::GameFeel>(
            &BuildGameFeelInspector);
    }

    void OnEditorAttach(const Editor::EditorHostServices& host) override
    {
        m_Playing = host.IsPlayingOrPaused;
        m_Paused = host.IsPaused;
    }

    void OnEditorShutdown() override
    {
        m_Playing = {};
        m_Paused = {};
    }

    bool TryStartDeferredCommand(std::string_view method, const nlohmann::json& request,
                                 Editor::DeferredCommandPoll& poll) override
    {
        if (method != "creator_test_impact")
            return false;
        auto refuse = [&](std::string reason) {
            poll = [reason](nlohmann::json& result) {
                result = Editor::RefuseRequest(reason);
                return true;
            };
            return true;
        };
        auto& engine = EngineCore::GetInstance();
        auto* world = engine.GetPrimaryWorld();
        auto* loop = engine.GetRenderingLoop();
        auto* manager = loop ? loop->GetSystemManager() : nullptr;
        auto* system = manager ? manager->GetSystem<IImpactTrials>() : nullptr;
        if (!world || !Running())
            return refuse("Start or resume Play before testing an impact.");
        if (!system)
            return refuse("The running game has no impact system.");

        auto trial = std::make_shared<ImpactTrial>();
        std::string error;
        if (!request.is_object() || request.size() != 4 || !request.contains("targetEntityId") ||
            !Editor::ReadEntityJson(request.at("targetEntityId"), "targetEntityId", trial->Entity, error))
            return refuse("Copy the target, binding, epoch and revision from the impact pause control.");
        const auto* feel = world->IsValid(trial->Entity) ? world->GetComponent<Components::GameFeel>(trial->Entity) : nullptr;
        if (!feel || !feel->Enabled || !MatchesImpact(request, trial->Entity, feel->HitstopMs))
            return refuse("Read the current impact pause control on an enabled object first.");

        trial->Run = world->GetEntityHandleRun();
        trial->Generation = world->GetLifecycleResetGeneration();
        trial->RequestedMs = feel->HitstopMs;
        if (!system->StartTrial(trial))
            return refuse("An impact trial is already running.");

        using Clock = std::chrono::steady_clock;
        const auto deadline = Clock::now() + std::chrono::seconds(6);
        poll = [this, trial, request, deadline](nlohmann::json& result) {
            if (trial->Interrupted || !Running())
                result = Editor::RefuseRequest("Impact interrupted. Check Play and let any previous impact finish.");
            else if (Clock::now() >= deadline)
                result = Editor::RefuseRequest("The simulation did not finish the impact in time.");
            else if (!trial->Complete)
                return false;
            else if (!MatchesImpact(request, trial->Entity, trial->RequestedMs))
                result = Editor::RefuseRequest("The impact control changed during the test.");
            else
            {
                result = request;
                result.update({{"requestedMs", trial->RequestedMs}, {"freezeMs", trial->ObservedMs},
                               {"recoveryMs", trial->RecoveryMs}, {"stepSeconds", trial->StepSeconds},
                               {"firstTick", trial->StartTick}, {"lastTick", trial->EndTick},
                               {"frozenTicks", trial->FrozenTicks}, {"totalTicks", trial->Ticks},
                               {"minimumTimeScale", trial->MinimumScale}, {"peakDeformation", trial->PeakDeformation}});
            }
            return true;
        };
        return true;
    }

private:
    bool Running() const { return m_Playing && m_Playing() && (!m_Paused || !m_Paused()); }

    std::function<bool()> m_Playing;
    std::function<bool()> m_Paused;
};

GameFeelEditorPlugin& GetPlugin()
{
    static GameFeelEditorPlugin plugin;
    return plugin;
}

struct GameFeelEditorRegistrar
{
    GameFeelEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kAssetSourceAlias, kChromeStyleAssetPath});

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Game Feel";
        traits.InspectorCategory = "Gameplay";
        traits.InspectorIconClass = "game-feel-inspector-icon";
        traits.InspectorTooltip = "Hitstop freeze-frames, coyote time, input buffer, volume-preserving squash-and-stretch spring, flash, and trauma-squared shake.";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::GameFeel>(), std::move(traits));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

GameFeelEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::GameFeel
