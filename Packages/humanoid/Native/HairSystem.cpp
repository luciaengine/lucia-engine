#include "HairDynamics.h"
#include "LiveCloth.h"
#include "LiveFace.h"
#include "Logger/Logger.h"
#include "JobSystem/WorkStealingThreadPool.h"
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

#include <cstdlib>
#include <tuple>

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
        BodyMotion Motion;
        Mathematics::WorldPosition LastPosition{};
        bool Tracking = false;
        ClothContacts Contacts;
        uint64 RigStamp = 0;
        uint64 Stamp = 0, Generation = 0;
    };
    using OutfitKey = std::tuple<uint64,uint32,GUID>;
    FlatMap<OutfitKey,Character> m_Characters;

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
            glm::vec3 Wind{};
            Vector<Vertex> Output{};
            LiveCloth* Garment = nullptr;
            bool Initial = false;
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
                else if (IsBodySurface(mesh) && targets.front().Name == "Humanoid.Contact" &&
                         (targets.size() == 1 || (targets.size() == 4 && targets[1].Name == "Humanoid.Chest" &&
                          targets[2].Name == "Humanoid.Glutes" && name == "Humanoid.Damping")))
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
            return std::tie(a.Runtime,a.Model,a.Layer) < std::tie(b.Runtime,b.Model,b.Layer);
        });
        // Take all ECS, wind and asset reads before forking. No job mutates
        // another actor's simulated cloth or touches the GPU table.
        struct Outfit
        {
            std::span<Surface> Parts;
            Character* State;
            std::span<const float> Palette;
            bool Playback;
        };
        std::vector<Outfit> outfits;
        for (auto& surface : surfaces)
        {
            m_Characters.GetOrInsert({worldId,surface.Runtime,surface.Model});
            FollowMaterial(*surface.Weights);
            if (surface.Id >= 0)
            {
                const auto air = wind.SampleNow(surface.Pose->Position);
                surface.Wind = glm::transpose(glm::mat3(surface.Pose->Basis))*glm::vec3(air.x,air.y,air.z);
            }
        }
        const auto* quality = std::getenv("LUCIA_HUMANOID_CLOTH");
        const bool full = quality && std::string_view(quality) == "full";
        for (size_t first = 0; first < surfaces.size();)
        {
            const auto& root = surfaces[first];
            size_t end = first+1;
            while (end < surfaces.size() && surfaces[end].Runtime == root.Runtime && surfaces[end].Model == root.Model)
                ++end;
            const auto parts = std::span(surfaces).subspan(first,end-first);
            first = end;
            auto& state = *m_Characters.Find({worldId,root.Runtime,root.Model});
            const auto generation = store.GetRuntimeGeneration(root.Runtime);
            const auto& model = *static_cast<const ModelAsset*>(root.Owner.get());
            const auto skeletonId = model.GetSkeletonId();
            const auto stamp = store.GetSkeletonWriteStamp(skeletonId);
            if (state.Generation != generation || state.RigStamp != stamp)
            {
                state = {};
                state.Generation = generation;
                state.RigStamp = stamp;
                if (const auto* skeleton = store.Get(skeletonId))
                    state.Rig.Bind(*skeleton);
            }
            state.Stamp = m_Frame;
            auto* runtime = store.GetRuntime(root.Runtime);
            if (!runtime)
                continue;
            runtime->CpuPoseRequested = true;
            bool playback = !full && root.Id == skin;
            for (const auto& part : parts)
                if (part.Id >= 0 && (!part.Source->IsSkinned() || part.Id == 4))
                    playback = false;
            outfits.push_back({parts,&state,runtime->CompactSkinMatrices,playback});
        }
        auto* pool = world.GetJobSystem();
        JobSystem::ParallelFor(pool,outfits.size(),[&](size_t index) {
            const auto& outfit = outfits[index];
            auto& state = *outfit.State;
            auto& contacts = state.Contacts;
            contacts.BeginFrame(pool,outfit.Playback);
            std::vector<glm::vec3> support;
            const BodyMotion* motion = nullptr;
            for (auto& surface : outfit.Parts)
            {
                if (surface.Id == face)
                    continue;
                const auto& mesh = *surface.Source;
                auto& vertices = surface.Output;
                contacts.Layer = surface.Layer;
                const Mesh* compressed = nullptr;
                if (contacts.Body.Empty())
                {
                    const auto& model = *static_cast<const ModelAsset*>(surface.Owner.get());
                    contacts.Folds = state.Rig.Pose(outfit.Palette);
                    if (surface.Id == skin && surface.Weights->weightCount == 4)
                    {
                        const auto& transform = *surface.Pose;
                        const float scale = glm::length(transform.Basis[0]);
                        const auto d = transform.Position-state.LastPosition;
                        glm::vec3 travel(0);
                        if (state.Tracking && scale > .00001f)
                            travel = glm::transpose(glm::mat3(transform.Basis))*glm::vec3(d.x,d.y,d.z)/(scale*scale);
                        const auto* values = surface.Weights->weights;
                        state.Motion.Step(contacts.Folds,travel,delta,values[1],values[2],values[3]);
                        state.LastPosition = transform.Position;
                        state.Tracking = true;
                        motion = &state.Motion;
                    }
                    bool attached = surface.Id == skin;
                    size_t bodyCount = 0;
                    for (const auto& part : model.GetMeshes())
                        if (IsBodySurface(part))
                            bodyCount += part.Vertices.size();
                    if (surface.Id == skin)
                    {
                        bool top = false, pants = false, shoes = false;
                        for (const auto& other : outfit.Parts)
                        {
                            if (other.Id < 0)
                                continue;
                            top |= other.Id == 1;
                            pants |= other.Id == 3;
                            shoes |= other.Id == 0;
                            const auto* cloth = state.Garments.Find(other.Entity.Bits());
                            if (!cloth || !cloth->Attached(other.Source->Vertices.size(),bodyCount,outfit.Playback))
                                attached = false;
                        }
                        contacts.Relief.Pose(contacts.Folds,top,pants,shoes);
                    }
                    for (const auto& part : model.GetMeshes())
                    {
                        if (!IsBodySurface(part))
                            continue;
                        std::span<const glm::vec3> contact;
                        if (!part.MorphTargets.empty() && part.MorphTargets.front().Name == "Humanoid.Contact")
                        {
                            contacts.Relief.Apply(contacts.Folds,part,outfit.Palette,vertices,support,motion);
                            contact = support;
                            compressed = &part;
                        }
                        if (attached && outfit.Playback)
                            contacts.Body.AddSamples(part,outfit.Palette,contact);
                        else
                            contacts.Body.Add(part,outfit.Palette,contact,!attached);
                    }
                }
                if (surface.Id == skin)
                {
                    if (compressed != &mesh)
                        contacts.Relief.Apply(contacts.Folds,mesh,outfit.Palette,vertices,support,motion);
                    SurfaceNormals(mesh,vertices);
                }
                else
                    state.Garments.GetOrInsert(surface.Entity.Bits());
            }
            // Resolve all handles after insertions so a growing flat map
            // cannot move the garments while their jobs run.
            bool binding = false;
            size_t remaining = 0;
            for (auto& surface : outfit.Parts)
            {
                if (surface.Id < 0)
                    continue;
                const auto* w = surface.Weights->weights+surface.Weights->weightCount-4;
                if (!std::isfinite(w[0]+w[1]+w[2]))
                    continue;
                surface.Garment = state.Garments.Find(surface.Entity.Bits());
                ++remaining;
                binding |= !surface.Garment->Attached(surface.Source->Vertices.size(),
                                                       contacts.Body.VertexCount(),outfit.Playback);
            }
            contacts.Body.PrepareSurfaces(binding);
            JobSystem::ParallelFor(pool,outfit.Parts.size(),[&](size_t part) {
                auto& surface = outfit.Parts[part];
                if (!surface.Garment)
                    return;
                const auto* w = surface.Weights->weights+surface.Weights->weightCount-4;
                surface.Initial = surface.Garment->Prepare(*surface.Source,outfit.Palette,delta,
                    surface.Wind+glm::vec3(w[2],0,0),std::clamp(w[0],.05f,1.f),std::clamp(w[1],0.f,.995f),
                    surface.Id,surface.Layer,contacts,surface.Output);
            });
            for (auto& surface : outfit.Parts)
            {
                if (!surface.Garment)
                    continue;
                const auto* w = surface.Weights->weights+surface.Weights->weightCount-4;
                contacts.Layer = surface.Layer;
                surface.Garment->Finish(*surface.Source,std::clamp(w[0],.05f,1.f),surface.Id,
                                         surface.Initial,contacts,surface.Output,--remaining != 0);
            }
        });
        for (auto& surface : surfaces)
        {
            auto& state = *m_Characters.Find({worldId,surface.Runtime,surface.Model});
            const auto& weights = *surface.Weights;
            const auto& mesh = *surface.Source;
            auto& vertices = surface.Output;
            if (surface.Id == face)
            {
                if (!state.Face)
                    state.Face = std::make_unique<LiveFace>();
                if (!state.Face->Apply(mesh,{weights.weights,weights.weightCount},vertices))
                {
                    if (!state.Warned)
                        Logger::Log::Warning("Humanoid: live face unavailable. Check LUCIA_HUMANOID_DNA, local provider and matching control tracks.");
                    state.Warned = true;
                    continue;
                }
                SurfaceNormals(mesh,vertices);
            }
            if (vertices.empty())
                continue;
            const Rendering::MeshGPUHandle handle(weights.runtimeMeshGpuHandleId);
            Rendering::MeshGPURegistry::TableScope scope(registry);
            if (!registry.RewriteSubmeshVertices(handle,mesh,vertices))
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
        m_Characters.EraseIf([&](const OutfitKey& key,const Character& state) {
            return std::get<0>(key) == worldId && state.Stamp != m_Frame;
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
                if (weights.weightCount != HairChannels::Count && weights.weightCount != HairChannels::LegacyCount)
                    return;
                const auto guid = renderer.modelAssetGuid.ToGuid();
                auto asset = EngineCore::GetInstance().GetAssetManager().GetAsset(guid);
                auto* model = dynamic_cast<ModelAsset*>(asset.get());
                if (!model || renderer.meshId >= model->GetMeshCount() ||
                    model->GetMesh(renderer.meshId).MorphTargets.size() != weights.weightCount ||
                    !HairChannels::Matches(model->GetMesh(renderer.meshId).MorphTargets))
                    return;
                FollowMaterial(weights);
                auto& state = m_Instances.GetOrInsert({id, entity.Bits()});
                const auto scale = glm::length(pose.Basis[0]);
                if (!(scale > .00001f))
                    return;
                // A skinned head can turn or bob while its entity stands still.
                // Track a pinned root through the animated palette in that case.
                auto basis = glm::mat3(pose.Basis) / scale;
                auto position = pose.Position;
                const auto& mesh = model->GetMesh(renderer.meshId);
                const auto* skeleton = world.GetComponent<SkeletonRef>(entity);
                if (skeleton && skeleton->runtimeId && mesh.IsSkinned() && !mesh.Vertices.empty())
                {
                    auto* runtime = Engine::Renderer::SkeletonStore::Instance().GetRuntime(skeleton->runtimeId);
                    if (runtime)
                    {
                        runtime->CpuPoseRequested = true;
                        const auto skin = ClothSkin(mesh,0,runtime->CompactSkinMatrices);
                        const auto root = glm::make_vec3(mesh.Vertices[0].Position);
                        const auto offset = glm::mat3(pose.Basis)*glm::vec3(skin*glm::vec4(root,1));
                        position = position+Mathematics::Vector3(offset);
                        basis *= glm::mat3(skin);
                        for (int i = 0; i < 3; ++i)
                            basis[i] = glm::normalize(basis[i]);
                    }
                }
                const auto right = basis[0];
                if (!state.Stamp || state.Model != guid)
                {
                    state = {};
                    state.Model = guid;
                    state.Position = position;
                    state.Right = right;
                }
                const auto d = position - state.Position;
                const float lateral = (d.x * right.x + d.y * right.y + d.z * right.z) / scale;
                const float turn = std::atan2(glm::cross(state.Right, right).y, glm::dot(state.Right, right));
                state.Right = right;
                state.Position = position;
                state.Stamp = m_Frame;
                float next[HairChannels::Count];
                std::copy_n(weights.weights, weights.weightCount, next);
                // Default GLB import mirrors X. Project world movement and air
                // velocity back into the authored lateral axis.
                const auto air = wind.SampleNow(position);
                const float along = air.x * right.x + air.y * right.y + air.z * right.z;
                next[HairChannels::Wind] -= along / 28.f;
                const auto local = glm::transpose(basis);
                const auto movement = local * glm::vec3(d.x,d.y,d.z) / scale;
                const auto breeze = local * glm::vec3(air.x,air.y,air.z) / 28.f;
                if (state.Dynamics.Step(next, delta, -lateral, -turn, movement.y, movement.z,
                                        breeze.y, breeze.z, weights.weightCount))
                {
                    auto* write = world.GetComponentForWrite<MorphTargetWeights>(entity);
                    std::copy(next+HairChannels::Left,next+weights.weightCount,write->weights+HairChannels::Left);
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
