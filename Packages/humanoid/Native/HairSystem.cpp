#include "HairDynamics.h"
#include "LiveCloth.h"
#include "LiveFace.h"
#include "Logger/Logger.h"
#include "Components/Animation/SkeletonRef.h"
#include "Components/Rendering/LocalBounds.h"
#include "ECSModules/Rendering/SkeletonStore.h"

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

    struct Character
    {
        std::unique_ptr<LiveFace> Face;
        bool Warned = false, ActiveFace = false, ActiveCloth = false, ActiveContact = false;
        FlatMap<uint64,LiveCloth> Garments;
        ClothRig Rig;
        uint64 RigStamp = 0;
        uint64 Stamp = 0, Generation = 0;
        GUID Model{};
    };
    FlatMap<Key,Character> m_Characters;
    Vector<Vertex> m_Vertices;
    std::vector<glm::vec3> m_Support;

    void UpdateSurfaces(ECS::World& world,float delta)
    {
        using namespace Components;
        if (!m_Services || !std::isfinite(delta))
            return;
        constexpr int skin = -2, face = -1;
        struct Surface
        {
            ECS::EntityHandle Entity;
            uint32 Runtime;
            int Layer, Id;
            const Mesh* Source;
            SharedPtr<Asset> Owner;
            const MorphTargetWeights* Weights;
            const WorldTransform* Pose;
            GUID Model;
        };
        std::vector<Surface> surfaces;
        world.Query<ECS::Read<MeshRenderer>,ECS::Read<MorphTargetWeights>,ECS::Read<WorldTransform>,
                    ECS::Read<SkeletonRef>>()
            .Each([&](ECS::EntityHandle entity,const MeshRenderer& renderer,const MorphTargetWeights& weights,
                      const WorldTransform& pose,const SkeletonRef& skeleton) {
                if (!weights.runtimeMeshGpuHandleId || weights.weightCount == 0 || !skeleton.runtimeId)
                    return;
                const auto guid = renderer.modelAssetGuid.ToGuid();
                auto asset = EngineCore::GetInstance().GetAssetManager().GetAsset(guid);
                auto* model = dynamic_cast<ModelAsset*>(asset.get());
                if (!model || renderer.meshId >= model->GetMeshCount())
                    return;
                const auto& mesh = model->GetMesh(renderer.meshId);
                const auto& targets = mesh.MorphTargets;
                if (targets.size() != weights.weightCount || weights.weightCount > MorphTargetWeights::kMaxWeights)
                    return;
                const auto& name = targets.back().Name;
                int layer = -1, id = -1;
                if (name.starts_with("Humanoid.Cloth.") && name.size() == 17 && targets.size() >= 4)
                {
                    layer = name[15]-'0';
                    id = name[16]-'0';
                    if (layer < 0 || layer > 4 || id < 0 || id > 4 || !(weights.weights[weights.weightCount-1] > 0))
                        return;
                }
                else if (targets.size() == 1 && name == "Humanoid.Contact" && IsBodySurface(mesh))
                    id = layer = skin;
                else if (targets.size() < 2 || !targets.front().Name.starts_with("Humanoid.DNA."))
                    return;
                surfaces.push_back({entity,skeleton.runtimeId,layer,id,&mesh,asset,&weights,&pose,guid});
            });
        const auto worldId = world.GetWorldId();
        auto& store = Engine::Renderer::SkeletonStore::Instance();
        auto& registry = m_Services->GetMeshGPURegistry();
        const auto wind = WindECS::SceneWindQuery(world);
        std::stable_sort(surfaces.begin(),surfaces.end(),[](const Surface& a,const Surface& b) {
            return std::tie(a.Runtime,a.Layer) < std::tie(b.Runtime,b.Layer);
        });
        ClothContacts contacts;
        uint32 previous = 0;
        GUID previousModel{};
        for (const auto& surface : surfaces)
        {
            auto& state = m_Characters.GetOrInsert({worldId,surface.Runtime});
            const auto generation = store.GetRuntimeGeneration(surface.Runtime);
            if (state.Generation != generation || state.Model != surface.Model)
            {
                state = {};
                state.Generation = generation;
                state.Model = surface.Model;
            }
            state.Stamp = m_Frame;
            if (previous != surface.Runtime || previousModel != surface.Model)
            {
                contacts = {};
                previous = surface.Runtime;
                previousModel = surface.Model;
            }
            const auto& weights = *surface.Weights;
            const auto& mesh = *surface.Source;
            FollowMaterial(weights);
            const Mesh* compressed = nullptr;
            if (surface.Id == face)
            {
                if (!state.Face)
                    state.Face = std::make_unique<LiveFace>();
                if (!state.Face->Apply(mesh,{weights.weights,weights.weightCount},m_Vertices))
                {
                    if (!state.Warned)
                        Logger::Log::Warning("Humanoid: live face unavailable. Check LUCIA_HUMANOID_DNA, local provider and matching control tracks.");
                    state.Warned = true;
                    continue;
                }
                SurfaceNormals(mesh,m_Vertices);
            }
            else
            {
                auto* runtime = store.GetRuntime(surface.Runtime);
                if (!runtime)
                    continue;
                runtime->CpuPoseRequested = true;
                contacts.Layer = surface.Layer;
                if (contacts.Body.Empty())
                {
                    const auto& model = *static_cast<const ModelAsset*>(surface.Owner.get());
                    const auto skeletonId = model.GetSkeletonId();
                    const auto stamp = store.GetSkeletonWriteStamp(skeletonId);
                    if (stamp != state.RigStamp)
                    {
                        state.Rig = {};
                        if (const auto* skeleton = store.Get(skeletonId))
                            state.Rig.Bind(*skeleton);
                        state.RigStamp = stamp;
                    }
                    contacts.Folds = state.Rig.Pose(runtime->CompactSkinMatrices);
                    if (surface.Id == skin)
                    {
                        bool top = false, pants = false, shoes = false;
                        for (const auto& other : surfaces)
                            if (other.Runtime == surface.Runtime && other.Model == surface.Model)
                            {
                                top |= other.Id == 1;
                                pants |= other.Id == 3;
                                shoes |= other.Id == 0;
                            }
                        contacts.Relief.Pose(contacts.Folds,top,pants,shoes);
                    }
                    for (const auto& part : model.GetMeshes())
                        if (IsBodySurface(part))
                        {
                            if (!part.MorphTargets.empty() && part.MorphTargets.front().Name == "Humanoid.Contact")
                            {
                                contacts.Relief.Apply(contacts.Folds,part,runtime->CompactSkinMatrices,m_Vertices,m_Support);
                                contacts.Body.Add(part,runtime->CompactSkinMatrices,m_Support);
                                compressed = &part;
                            }
                            else
                                contacts.Body.Add(part,runtime->CompactSkinMatrices);
                        }
                }
                if (surface.Id == skin)
                {
                    if (compressed != &mesh)
                        contacts.Relief.Apply(contacts.Folds,mesh,runtime->CompactSkinMatrices,m_Vertices,m_Support);
                    SurfaceNormals(mesh,m_Vertices);
                }
                else
                {
                    const auto& pose = *surface.Pose;
                    const auto air = wind.SampleNow(pose.Position);
                    const auto* w = weights.weights+weights.weightCount-4;
                    if (!std::isfinite(w[0]+w[1]+w[2]))
                        continue;
                    const auto local = glm::transpose(glm::mat3(pose.Basis))*glm::vec3(air.x,air.y,air.z);
                    auto& cloth = state.Garments.GetOrInsert(surface.Entity.Bits());
                    cloth.Step(mesh,runtime->CompactSkinMatrices,delta,local+glm::vec3(w[2],0,0),
                               std::clamp(w[0],.05f,1.f),std::clamp(w[1],0.f,.995f),surface.Id,contacts,m_Vertices);
                }
            }
            const Rendering::MeshGPUHandle handle(weights.runtimeMeshGpuHandleId);
            Rendering::MeshGPURegistry::TableScope scope(registry);
            if (!registry.RewriteSubmeshVertices(handle,mesh,m_Vertices))
                continue;
            bool& active = surface.Id == skin ? state.ActiveContact : surface.Id == face ? state.ActiveFace : state.ActiveCloth;
            if (!active)
                Logger::Log::Info("Humanoid: first {} vertex upload on skeleton {}",
                                   surface.Id == skin ? "skin contact" : surface.Id == face ? "live DNA" : "cloth",surface.Runtime);
            active = true;
            if (const auto* entry = registry.Find(handle))
                if (const auto* bounds = world.GetComponent<LocalBounds>(surface.Entity))
                    if (std::memcmp(&bounds->Box,&entry->bounds,sizeof(bounds->Box)) != 0)
                        world.GetComponentForWrite<LocalBounds>(surface.Entity)->Box = entry->bounds;
        }
        m_Characters.EraseIf([&](const Key& key,const Character& state) {
            return key.first == worldId && state.Stamp != m_Frame;
        });
    }

    // The morph uploader gives the animated mesh a private, single-submesh
    // identity. Carry over the source slot without overriding user materials.
    void FollowMaterial(const Components::MorphTargetWeights& weights)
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
        UpdateSurfaces(world,delta);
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
                FollowMaterial(weights);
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
