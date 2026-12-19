#include "HairDynamics.h"

#include "Assets/AssetManager.h"
#include "Assets/ModelAsset.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/MorphTargetWeights.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/Components.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Query.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/RenderServices.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/FlatMap.h"
#include "WindECS/Systems/SceneWindSystem.h"

namespace GameEngine::Humanoid
{
namespace
{
class HairSystem : public ECS::ISystem
{
    struct Instance
    {
        HairDynamics Dynamics;
        Mathematics::WorldPosition Position{};
        glm::vec3 Right{};
        GUID Model{};
        uint64 Stamp = 0;
    };
    using Key = std::pair<uint64, uint64>;
    FlatMap<Key, Instance> m_Instances;
    uint64 m_Frame = 0;
    Engine::Renderer::RenderServices* m_Services;

    // The morph uploader gives the animated mesh a private, single-submesh
    // identity. Carry over the source slot without overriding user materials.
    void FollowHairMaterial(const Components::MorphTargetWeights& weights)
    {
        if (!m_Services || !weights.runtimeMeshGpuHandleId)
            return;
        auto& registry = m_Services->GetMeshGPURegistry();
        Rendering::MeshGPURegistry::TableScope scope(registry);
        const auto* source = registry.Find(Rendering::MeshGPUHandle(weights.sourceMeshGpuHandleId));
        const auto* runtime = registry.Find(Rendering::MeshGPUHandle(weights.runtimeMeshGpuHandleId));
        if (!source || !runtime || !source->FollowMaterialKept ||
            (runtime->FollowMaterial == source->FollowMaterial && runtime->VariantMaterials == source->VariantMaterials))
            return;
        auto slots = std::make_shared<Rendering::ModelMaterialState>();
        slots->FollowMaterials.push_back(source->FollowMaterial);
        slots->VariantMaterials.push_back(source->VariantMaterials);
        registry.KeepModelMaterials(GUID::FromBytes(weights.runtimeModelGuid), std::move(slots));
    }

public:
    explicit HairSystem(Engine::Renderer::RenderServices* services) : m_Services(services) {}

    void Update(ECS::World& world, float32 delta) override
    {
        using namespace Components;
        const auto id = world.GetWorldId();
        const auto wind = WindECS::SceneWindQuery(world);
        ++m_Frame;
        world.Query<ECS::Read<MeshRenderer>, ECS::Read<MorphTargetWeights>, ECS::Read<WorldTransform>>()
            .Each([&](ECS::EntityHandle entity, const MeshRenderer& renderer, const MorphTargetWeights& weights,
                      const WorldTransform& pose) {
                if (weights.weightCount != HairChannels::Count)
                    return;
                const auto guid = renderer.modelAssetGuid.ToGuid();
                auto asset = EngineCore::GetInstance().GetAssetManager().GetAsset(guid);
                auto* model = dynamic_cast<ModelAsset*>(asset.get());
                if (!model || renderer.meshId >= model->GetMeshCount() ||
                    !HairChannels::Matches(model->GetMesh(renderer.meshId).MorphTargets))
                    return;
                FollowHairMaterial(weights);
                auto& state = m_Instances.GetOrInsert({id, entity.Bits()});
                const auto scale = glm::length(pose.Basis[0]);
                if (!(scale > .00001f))
                    return;
                const auto right = pose.Basis[0] / scale;
                if (!state.Stamp || state.Model != guid)
                {
                    state = {};
                    state.Model = guid;
                    state.Position = pose.Position;
                    state.Right = right;
                }
                const auto d = pose.Position - state.Position;
                const float lateral = (d.x * right.x + d.y * right.y + d.z * right.z) / scale;
                const float turn = std::atan2(glm::cross(state.Right, right).y, glm::dot(state.Right, right));
                state.Right = right;
                state.Position = pose.Position;
                state.Stamp = m_Frame;
                float next[HairChannels::Count];
                std::copy_n(weights.weights, HairChannels::Count, next);
                // Default GLB import mirrors X. Project world movement and air
                // velocity back into the authored lateral axis.
                const auto air = wind.SampleNow(pose.Position);
                const float along = air.x * right.x + air.y * right.y + air.z * right.z;
                next[HairChannels::Wind] -= along / 28.f;
                if (state.Dynamics.Step(next, delta, -lateral, -turn))
                {
                    auto* write = world.GetComponentForWrite<MorphTargetWeights>(entity);
                    write->weights[HairChannels::Left] = next[HairChannels::Left];
                    write->weights[HairChannels::Right] = next[HairChannels::Right];
                    ++write->version;
                }
            });
        m_Instances.EraseIf([&](const Key& key, const Instance& state) {
            return key.first == id && state.Stamp != m_Frame;
        });
    }
};

class HairPlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static constexpr Plugins::PluginDescriptor descriptor{"humanoid-hair", "Humanoid Hair", "0.1.0", true};
        return descriptor;
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder, Plugins::EnginePluginContext& context) override
    {
        // Sample the final head transform after extraction. The existing morph
        // uploader consumes the result next frame in both editor and player.
        builder.Add<HairSystem>("HumanoidHair", ECS::SystemPhase::Late, 0,
                                {"SceneWind", "MorphTarget", "RenderExtraction", "TransformHierarchyLate"},
                                context.RenderServices);
    }
};

HairPlugin s_Plugin;
struct Registrar
{
    Registrar() { Plugins::EnginePluginRegistry::Get().RegisterPlugin(s_Plugin); }
} s_Registrar;
}
}
