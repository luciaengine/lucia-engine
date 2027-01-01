#include "IslandFeature.h"
#include <nlohmann/json.hpp>

#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "Engine/Rendering/RenderServices.h"

namespace GameEngine::Shadeland
{
namespace
{
using Services = Engine::Renderer::RenderServices;

class IslandSystem : public ECS::ISystem
{
public:
    static constexpr auto Cadence = ECS::SystemCadence::Frame;
    static constexpr auto Time = ECS::SystemTime::Gameplay;
    static constexpr auto RunsIn = ECS::SystemRunsIn::EditAndPlay;

    explicit IslandSystem(Services* services) : m_Services(services) {}
    ~IslandSystem() override
    {
        if (m_Services)
            if (auto* feature = m_Services->GetFeature<IslandFeature>())
                feature->Clear(m_World);
    }
    bool RequiresExclusiveUpdate() const override { return true; }
    const char* GetName() const override { return "Shadeland"; }
    void Update(ECS::World& world, float32 dt) override
    {
        if (!m_Services)
            return;
        m_World = world.GetWorldId();
        auto* feature = m_Services->GetFeature<IslandFeature>();
        if (!feature && world.Query<ECS::Read<Components::ShadelandIsland>>().Count() == 0)
            return;
        m_Services->EnsureFeature<IslandFeature>(*m_Services).Extract(world, dt);
    }
private:
    Services* m_Services;
    uint64_t m_World = 0;
};

class Module final : public IslandPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static constexpr Plugins::PluginDescriptor kDescriptor{"shadeland", "Shadeland", "0.1.0", true};
        return kDescriptor;
    }
    void RegisterEngineComponents() override
    {
        const auto registerComponent = []<class T>(const char* name, const T& defaults) {
            ECS::ComponentRegistry::RegisterComponent<T>(name);
            ECS::ComponentFactory::RegisterDefaultBytes(ECS::GetComponentTypeId<T>(), &defaults, sizeof(T), true);
        };
        registerComponent("ShadelandIsland", Components::ShadelandIsland{});
        registerComponent("ShadelandOcean", Components::ShadelandOcean{});
        registerComponent("ShadelandSky", Components::ShadelandSky{});
    }
    void RegisterSceneSchemas() override { RegisterScene(); }
    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder, Plugins::EnginePluginContext& context) override
    {
        m_Services = context.RenderServices;
        builder.Add<IslandSystem>("Shadeland", ECS::SystemPhase::Extraction, 0, {"TransformHierarchy", "SceneWind"}, m_Services);
    }
    void OnRuntimeShutdown() override { m_Services = nullptr; }
    uint64_t Erode(uint64_t parent, float tide, float wild) override
    {
        return AppendStroke(parent, nlohmann::json{{"tide", tide}, {"wild", wild}, {"operations", nlohmann::json::array({{{"tool", "erode"}, {"x", 0}, {"z", 0}}})}}.dump());
    }

    uint64_t Paint(uint64_t world, ECS::EntityHandle entity, uint32_t view, uint64_t revision,
                   const Brush& brush, const char* phase, float x, float y, bool shift) override
    {
        if (m_Services)
            if (auto* feature = m_Services->GetFeature<IslandFeature>())
                return feature->Paint(world, entity, view, revision, brush, phase, x, y, shift);
        return revision;
    }
private:
    Services* m_Services = nullptr;
};

struct Registrar
{
    Registrar()
    {
        static Module module;
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(module);
    }
};
Registrar s_Registrar;
}
}
