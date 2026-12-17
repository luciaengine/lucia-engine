#include "Engine/Physics/ConvexMeshColliderSystem.h"

#include "Assets/AssetManager.h"
#include "Components/Transform.h"
#include "Components/World/ConvexMeshCollider.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cstring>

namespace GameEngine::Engine::PhysicsSystems
{
namespace
{

uint64 ComputeDecompositionCacheKey(const Components::ConvexMeshCollider& comp, const Mesh* overrideMesh)
{
    const auto& guidBytes = comp.Model.ToGuid().GetData();
    uint64 key = Hashing::Fnv1a64(guidBytes.data(), guidBytes.size());
    if (overrideMesh)
    {
        key = Hashing::HashCombine(key, static_cast<uint64>(overrideMesh->Vertices.size()));
        key = Hashing::HashCombine(key, static_cast<uint64>(overrideMesh->Indices.size()));
    }
    key = Hashing::HashCombine(key, static_cast<uint64>(std::clamp(comp.MaxHulls, 1u, 32u)));
    uint32 concBits = 0u;
    const float conc = std::clamp(comp.Concavity, 0.005f, 0.5f);
    std::memcpy(&concBits, &conc, sizeof(concBits));
    key = Hashing::HashCombine(key, static_cast<uint64>(concBits));
    return key == 0u ? 1u : key;
}

Mesh CombineModelMeshes(const ModelAsset& model)
{
    Mesh combined{};
    const auto& meshes = model.GetMeshes();
    if (meshes.empty())
        return combined;
    if (meshes.size() == 1u)
        return meshes[0];

    for (const Mesh& sub : meshes)
    {
        const uint32 baseVertex = static_cast<uint32>(combined.Vertices.size());
        combined.Vertices.insert(combined.Vertices.end(), sub.Vertices.begin(), sub.Vertices.end());
        for (uint32 idx : sub.Indices)
            combined.Indices.push_back(baseVertex + idx);
    }
    return combined;
}

void ReleaseExistingBodyShapes(Physics::PhysicsWorld& physicsWorld, Components::PhysicsBody& body)
{
    if (body.body.IsValid())
    {
        physicsWorld.DestroyBody(body.body);
        body.body = {};
    }
    if (body.shape.IsValid())
    {
        physicsWorld.DestroyShape(body.shape);
        body.shape = {};
    }
    for (uint16 i = 0; i < body.childShapeCount; ++i)
    {
        if (body.childShapes[i].IsValid())
        {
            physicsWorld.DestroyShape(body.childShapes[i]);
            body.childShapes[i] = {};
        }
    }
    body.childShapeCount = 0u;
    body.initialized = false;
}

} // namespace

const std::vector<ConvexHullPart>& ConvexMeshColliderSystem::GetOrComputeHulls(
    uint64 cacheKey,
    const Mesh& mesh,
    const ConvexDecompositionSettings& settings)
{
    if (const auto* cached = m_HullCache.Find(cacheKey))
        return *cached;

    std::vector<ConvexHullPart> parts = DecomposeMeshToConvexHulls(mesh, settings);
    return m_HullCache.InsertOrAssign(cacheKey, std::move(parts));
}

bool ConvexMeshColliderSystem::BuildOrAttachForEntity(ECS::World& world,
                                                      ECS::EntityHandle entity,
                                                      Physics::PhysicsWorld& physicsWorld,
                                                      const Mesh* overrideMesh)
{
    auto* comp = world.GetComponentForWrite<Components::ConvexMeshCollider>(entity);
    auto* body = world.GetComponentForWrite<Components::PhysicsBody>(entity);
    if (!comp || !body)
        return false;

    const uint64 targetKey = ComputeDecompositionCacheKey(*comp, overrideMesh);
    if (!comp->Dirty && comp->BuiltKey == targetKey && body->initialized && body->body.IsValid())
        return true;

    Mesh resolvedMesh{};
    const Mesh* sourceMesh = overrideMesh;
    if (!sourceMesh)
    {
        const GUID guid = comp->Model.ToGuid();
        if (guid.IsNull())
            return false;
        AssetManager* am = EngineCore::GetInstance().TryGetAssetManager();
        if (!am)
            return false;
        const auto asset = am->GetAsset(guid);
        if (!asset || asset->GetType() != AssetType::Model)
            return false;
        resolvedMesh = CombineModelMeshes(*static_cast<const ModelAsset*>(asset.get()));
        sourceMesh = &resolvedMesh;
    }

    if (!sourceMesh || sourceMesh->Vertices.empty())
        return false;

    ConvexDecompositionSettings settings{};
    settings.MaxHulls = std::clamp(comp->MaxHulls, 1u, 32u);
    settings.ConcavityThreshold = std::clamp(comp->Concavity, 0.005f, 0.5f);

    const std::vector<ConvexHullPart>& parts = GetOrComputeHulls(targetKey, *sourceMesh, settings);
    if (parts.empty())
        return false;

    ReleaseExistingBodyShapes(physicsWorld, *body);

    Physics::Vector3 bodyScale(1.0f, 1.0f, 1.0f);
    Mathematics::WorldPosition bodyPos{};
    Physics::Quaternion bodyRot(1.0f, 0.0f, 0.0f, 0.0f);
    if (const auto* wt = world.GetComponent<Components::WorldTransform>(entity))
    {
        bodyPos = wt->Position;
        const glm::mat3& m = wt->Basis.GetGLM();
        const float sx = std::max(glm::length(m[0]), 1.0e-4f);
        const float sy = std::max(glm::length(m[1]), 1.0e-4f);
        const float sz = std::max(glm::length(m[2]), 1.0e-4f);
        bodyScale = Physics::Vector3(sx, sy, sz);
        glm::mat3 ortho = m;
        ortho[0] /= sx;
        ortho[1] /= sy;
        ortho[2] /= sz;
        const glm::quat q = glm::quat_cast(ortho);
        bodyRot = Physics::Quaternion(q.w, q.x, q.y, q.z);
    }

    Physics::CompoundShapeDef compound{};
    compound.children.reserve(std::min<size_t>(parts.size(), Components::PhysicsBody::kMaxChildShapes));
    bool useBoxFallback = false;
    for (const ConvexHullPart& part : parts)
    {
        if (body->childShapeCount >= Components::PhysicsBody::kMaxChildShapes || part.Vertices.size() < 4u)
            continue;

        Physics::CompoundShapeChild child{};
        child.rotation = Physics::Quaternion(1.0f, 0.0f, 0.0f, 0.0f);
        child.bakedScale = Physics::Vector3(1.0f, 1.0f, 1.0f);

        Physics::ShapeHandle childShape{};
        if (!useBoxFallback)
        {
            Physics::ConvexHullShapeDef hull{};
            hull.points.reserve(part.Vertices.size());
            for (const auto& v : part.Vertices)
                hull.points.emplace_back(v.x * bodyScale.x, v.y * bodyScale.y, v.z * bodyScale.z);
            childShape = physicsWorld.CreateShape(hull, Physics::Vector3(1.0f, 1.0f, 1.0f));
            if (!childShape.IsValid())
                useBoxFallback = true;
        }

        if (useBoxFallback)
        {
            Physics::Vector3 bMin(part.Vertices[0].x * bodyScale.x,
                                  part.Vertices[0].y * bodyScale.y,
                                  part.Vertices[0].z * bodyScale.z);
            Physics::Vector3 bMax = bMin;
            for (const auto& v : part.Vertices)
            {
                const float vx = v.x * bodyScale.x;
                const float vy = v.y * bodyScale.y;
                const float vz = v.z * bodyScale.z;
                bMin.x = std::min(bMin.x, vx);
                bMin.y = std::min(bMin.y, vy);
                bMin.z = std::min(bMin.z, vz);
                bMax.x = std::max(bMax.x, vx);
                bMax.y = std::max(bMax.y, vy);
                bMax.z = std::max(bMax.z, vz);
            }
            const Physics::Vector3 center = (bMin + bMax) * 0.5f;
            const Physics::Vector3 halfExtents(
                std::max((bMax.x - bMin.x) * 0.5f, 0.01f),
                std::max((bMax.y - bMin.y) * 0.5f, 0.01f),
                std::max((bMax.z - bMin.z) * 0.5f, 0.01f));
            Physics::BoxShapeDef box{};
            box.halfExtents = halfExtents;
            childShape = physicsWorld.CreateShape(box, Physics::Vector3(1.0f, 1.0f, 1.0f));
            child.position = center;
        }
        else
        {
            child.position = Physics::Vector3(0.0f, 0.0f, 0.0f);
        }

        if (!childShape.IsValid())
            continue;
        body->childShapes[body->childShapeCount++] = childShape;
        child.shape = childShape;
        compound.children.push_back(child);
    }

    if (compound.children.empty())
        return false;

    const Physics::ShapeHandle rootShape =
        physicsWorld.CreateShape(compound, Physics::Vector3(1.0f, 1.0f, 1.0f));
    if (!rootShape.IsValid())
        return false;

    body->shape = rootShape;
    Physics::BodySettings bodySettings{};
    bodySettings.position = bodyPos;
    bodySettings.rotation = bodyRot;
    bodySettings.shape = rootShape;
    bodySettings.motionType = body->motionType;
    bodySettings.layer = (body->motionType == Physics::MotionType::Static)
                             ? Physics::Layers::Static
                             : Physics::Layers::Dynamic;
    bodySettings.mass = body->mass;
    bodySettings.linearDamping = body->linearDamping;
    bodySettings.angularDamping = body->angularDamping;
    bodySettings.gravityScale = body->gravityScale;
    bodySettings.friction = body->material.friction;
    bodySettings.restitution = body->material.restitution;
    bodySettings.allowSleep = body->allowSleep;
    bodySettings.startAwake = body->startAwake;
    bodySettings.continuousCollision = body->continuousCollision;
    bodySettings.userData = entity.Bits();

    body->body = physicsWorld.CreateBody(bodySettings);
    body->initialized = body->body.IsValid();
    if (body->initialized)
    {
        comp->BuiltKey = targetKey;
        comp->Dirty = false;
    }
    return body->initialized;
}

void ConvexMeshColliderSystem::Update(ECS::World& world, float32 /*deltaTime*/)
{
    if (!PhysicsECS::PhysicsWorldService::IsInitialized())
        return;

    Physics::PhysicsWorld& physicsWorld = PhysicsECS::PhysicsWorldService::Get();
    std::vector<ECS::EntityHandle> entities;
    world.Query<ECS::Read<Components::ConvexMeshCollider>, ECS::Read<Components::PhysicsBody>>()
        .Each([&](ECS::EntityHandle e,
                  const Components::ConvexMeshCollider& comp,
                  const Components::PhysicsBody& body)
              {
                  const uint64 targetKey = ComputeDecompositionCacheKey(comp, nullptr);
                  if (comp.Dirty || comp.BuiltKey != targetKey || !body.initialized || !body.body.IsValid())
                      entities.push_back(e);
              });

    for (const ECS::EntityHandle e : entities)
        (void)BuildOrAttachForEntity(world, e, physicsWorld, nullptr);
}

} // namespace GameEngine::Engine::PhysicsSystems
