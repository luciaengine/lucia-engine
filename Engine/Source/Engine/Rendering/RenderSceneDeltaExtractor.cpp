#include "Engine/Rendering/RenderSceneDeltaExtractor.h"

#include "Components/Rendering/Camera.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/RenderSorting.h"
#include "Components/Rendering/Sprite2D.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Mathematics/MatrixOps.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string_view>

namespace GameEngine::Engine::Renderer
{
namespace
{

template <typename T>
uint64_t HashPod(const T& value)
{
    return Hashing::Fnv1a64(std::string_view(reinterpret_cast<const char*>(&value), sizeof(T)));
}

void CopyGuidBytes(const GUID& guid, uint8_t (&out)[16])
{
    guid.WriteBytes(out);
}

void BuildModelMatrixFromWorldTransform(const Components::WorldTransform& wt, GeRenderTransformDelta& out)
{
    const auto splitAxis = [](double meters, int32_t& outSec) -> float
    {
        const double sec = std::floor(meters / Mathematics::kWorldSectorSize + 0.5);
        outSec = static_cast<int32_t>(sec);
        return static_cast<float>(meters - sec * Mathematics::kWorldSectorSize);
    };
    const float lx = splitAxis(wt.Position.X, out.sector[0]);
    const float ly = splitAxis(wt.Position.Y, out.sector[1]);
    const float lz = splitAxis(wt.Position.Z, out.sector[2]);

    const float* b = wt.Basis.Data();
    out.modelMatrix[0] = b[0]; out.modelMatrix[1] = b[1]; out.modelMatrix[2] = b[2]; out.modelMatrix[3] = 0.0f;
    out.modelMatrix[4] = b[3]; out.modelMatrix[5] = b[4]; out.modelMatrix[6] = b[5]; out.modelMatrix[7] = 0.0f;
    out.modelMatrix[8] = b[6]; out.modelMatrix[9] = b[7]; out.modelMatrix[10] = b[8]; out.modelMatrix[11] = 0.0f;
    out.modelMatrix[12] = lx;  out.modelMatrix[13] = ly;  out.modelMatrix[14] = lz;  out.modelMatrix[15] = 1.0f;
}

template <typename T>
void SortByEntityId(std::vector<T>& items)
{
    std::sort(items.begin(), items.end(), [](const T& a, const T& b) { return a.entityId < b.entityId; });
}

template <typename T>
void FoldSliceDigest(uint64_t& h, uint32_t tag, const T* items, uint32_t count)
{
    h = Hashing::HashCombine(h, static_cast<uint64_t>(tag));
    h = Hashing::HashCombine(h, static_cast<uint64_t>(count));
    if (items && count > 0u)
    {
        const uint64_t bytes = static_cast<uint64_t>(count) * sizeof(T);
        h = Hashing::HashCombine(
            h, Hashing::Fnv1a64(std::string_view(reinterpret_cast<const char*>(items), static_cast<size_t>(bytes))));
    }
}

} // namespace

void RenderSceneDeltaExtractor::ForceFullSync()
{
    m_ForceFullSync = true;
}

GeRenderSceneDeltaPacket RenderSceneDeltaExtractor::Extract(ECS::World& world, uint64_t frameIndex)
{
    const bool fullSync = m_ForceFullSync;
    m_ForceFullSync = false;

    m_Transforms.clear();
    m_MeshInstances.clear();
    m_Sprites.clear();
    m_Lights.clear();
    m_Cameras.clear();
    m_RemovedEntities.clear();

    if (fullSync)
    {
        m_TransformHashes.Clear();
        m_MeshHashes.Clear();
        m_SpriteHashes.Clear();
        m_LightHashes.Clear();
        m_CameraHashes.Clear();
    }

    FlatSet<uint64_t> seenEntities;

    world.Query<ECS::Read<Components::WorldTransform>>().Each(
        [&](ECS::EntityHandle entity, const Components::WorldTransform& wt)
        {
            const uint64_t id = entity.Bits();
            seenEntities.Insert(id);
            GeRenderTransformDelta rec{};
            rec.entityId = id;
            rec.flags = 0u;
            BuildModelMatrixFromWorldTransform(wt, rec);
            const uint64_t h = HashPod(rec);
            const uint64_t* prev = m_TransformHashes.Find(id);
            if (fullSync || !prev || *prev != h)
            {
                m_Transforms.push_back(rec);
                m_TransformHashes.InsertOrAssign(id, h);
            }
        });

    world.Query<ECS::Read<Components::MeshRenderer>>().Each(
        [&](ECS::EntityHandle entity, const Components::MeshRenderer& mr)
        {
            const uint64_t id = entity.Bits();
            seenEntities.Insert(id);
            GeRenderMeshInstanceDelta rec{};
            rec.entityId = id;
            CopyGuidBytes(mr.modelAssetGuid.ToGuid(), rec.modelGuid);
            CopyGuidBytes(mr.materialAssetGuid.ToGuid(), rec.materialGuid);
            rec.meshIndex = mr.meshId;
            rec.renderLayers = mr.RenderLayers.Bits;
            rec.flags = (mr.receiveShadows ? 1u : 0u) |
                        (mr.motionVectors ? 2u : 0u) |
                        (mr.shadowCasting != Components::ShadowCasting::Off ? 4u : 0u);
            rec.reserved = mr.materialVariant;
            const uint64_t h = HashPod(rec);
            const uint64_t* prev = m_MeshHashes.Find(id);
            if (fullSync || !prev || *prev != h)
            {
                m_MeshInstances.push_back(rec);
                m_MeshHashes.InsertOrAssign(id, h);
            }
        });

    world.Query<ECS::Read<Components::Sprite2D>, ECS::Read<Components::WorldTransform>>().Each(
        [&](ECS::EntityHandle entity, const Components::Sprite2D& sprite, const Components::WorldTransform& wt)
        {
            const uint64_t id = entity.Bits();
            seenEntities.Insert(id);
            const float* b = wt.Basis.Data();
            const float sx = std::hypot(b[0], b[1]);
            const float sy = std::hypot(b[3], b[4]);
            const float rotZ = (sx > 1.0e-5f) ? std::atan2(b[1], b[0]) : 0.0f;

            int32_t sortingOrder = 0;
            if (const auto* sort = world.GetComponent<Components::RenderSorting>(entity))
                sortingOrder = sort->Layer * 100000 + sort->OrderInLayer;

            GeRenderSpriteDelta rec{};
            rec.entityId = id;
            CopyGuidBytes(sprite.Texture.ToGuid(), rec.textureGuid);
            rec.pos[0] = static_cast<float>(wt.Position.X);
            rec.pos[1] = static_cast<float>(wt.Position.Y);
            rec.pos[2] = static_cast<float>(wt.Position.Z);
            rec.scale[0] = sx;
            rec.scale[1] = sy;
            rec.rotationZ = rotZ;
            rec.uv[0] = sprite.U0;
            rec.uv[1] = sprite.V0;
            rec.uv[2] = sprite.U1;
            rec.uv[3] = sprite.V1;
            rec.tint[0] = sprite.Tint.r;
            rec.tint[1] = sprite.Tint.g;
            rec.tint[2] = sprite.Tint.b;
            rec.tint[3] = sprite.Tint.a;
            rec.pivot[0] = sprite.PivotX;
            rec.pivot[1] = sprite.PivotY;
            rec.pixelsPerUnit = sprite.PixelsPerUnit;
            rec.sortingOrder = sortingOrder;
            rec.flags = (sprite.Visible ? 1u : 0u) |
                        (sprite.FlipX ? 2u : 0u) |
                        (sprite.FlipY ? 4u : 0u) |
                        (sprite.Lit ? 8u : 0u) |
                        (sprite.LinearFiltering ? 16u : 0u);
            const uint64_t h = HashPod(rec);
            const uint64_t* prev = m_SpriteHashes.Find(id);
            if (fullSync || !prev || *prev != h)
            {
                m_Sprites.push_back(rec);
                m_SpriteHashes.InsertOrAssign(id, h);
            }
        });

    world.Query<ECS::Read<Components::Light>, ECS::Read<Components::WorldTransform>>().Each(
        [&](ECS::EntityHandle entity, const Components::Light& light, const Components::WorldTransform& wt)
        {
            const uint64_t id = entity.Bits();
            seenEntities.Insert(id);
            const float* b = wt.Basis.Data();
            GeRenderLightDelta rec{};
            rec.entityId = id;
            rec.type = static_cast<uint32_t>(light.Type);
            rec.intensity = light.Intensity;
            rec.range = light.Range;
            rec.color[0] = light.Color[0];
            rec.color[1] = light.Color[1];
            rec.color[2] = light.Color[2];
            rec.pos[0] = static_cast<float>(wt.Position.X);
            rec.pos[1] = static_cast<float>(wt.Position.Y);
            rec.pos[2] = static_cast<float>(wt.Position.Z);
            rec.dir[0] = b[6];
            rec.dir[1] = b[7];
            rec.dir[2] = b[8];
            rec.innerCos = std::cos(light.InnerAngle);
            rec.outerCos = std::cos(light.OuterAngle);
            rec.flags = (light.CastsLight ? 1u : 0u) | (light.CastsShadows ? 2u : 0u);
            const uint64_t h = HashPod(rec);
            const uint64_t* prev = m_LightHashes.Find(id);
            if (fullSync || !prev || *prev != h)
            {
                m_Lights.push_back(rec);
                m_LightHashes.InsertOrAssign(id, h);
            }
        });

    world.Query<ECS::Read<Components::Camera>, ECS::Read<Components::WorldTransform>>().Each(
        [&](ECS::EntityHandle entity, const Components::Camera& cam, const Components::WorldTransform& wt)
        {
            const uint64_t id = entity.Bits();
            seenEntities.Insert(id);
            const float* b = wt.Basis.Data();
            const Mathematics::Vector3 eye(static_cast<float>(wt.Position.X),
                                           static_cast<float>(wt.Position.Y),
                                           static_cast<float>(wt.Position.Z));
            const Mathematics::Vector3 fwd(b[6], b[7], b[8]);
            const Mathematics::Vector3 up(b[3], b[4], b[5]);
            const Mathematics::Matrix4x4 viewMat = Mathematics::MakeLookAtLH(eye, eye + fwd, up);
            const float aspect = 16.0f / 9.0f;
            const Mathematics::Matrix4x4 projMat = cam.Perspective
                ? Mathematics::MakePerspectiveLH_ZO_ReverseZ(
                      cam.FovY * (3.14159265359f / 180.0f), aspect, cam.NearZ, cam.FarZ)
                : Mathematics::MakeOrthographicLH_ZO_ReverseZ(
                      -cam.OrthographicSize * 0.5f * aspect, cam.OrthographicSize * 0.5f * aspect,
                      -cam.OrthographicSize * 0.5f, cam.OrthographicSize * 0.5f,
                      cam.NearZ, cam.FarZ);

            GeRenderCameraDelta rec{};
            rec.entityId = id;
            std::memcpy(rec.viewMatrix, viewMat.Data(), sizeof(rec.viewMatrix));
            std::memcpy(rec.projMatrix, projMat.Data(), sizeof(rec.projMatrix));
            rec.pos[0] = eye.x;
            rec.pos[1] = eye.y;
            rec.pos[2] = eye.z;
            rec.nearPlane = cam.NearZ;
            rec.farPlane = cam.FarZ;
            rec.flags = cam.Perspective ? 1u : 0u;
            const uint64_t h = HashPod(rec);
            const uint64_t* prev = m_CameraHashes.Find(id);
            if (fullSync || !prev || *prev != h)
            {
                m_Cameras.push_back(rec);
                m_CameraHashes.InsertOrAssign(id, h);
            }
        });

    for (const uint64_t prevId : m_LastEntities)
    {
        if (!seenEntities.Contains(prevId))
        {
            m_RemovedEntities.push_back(prevId);
            m_TransformHashes.Erase(prevId);
            m_MeshHashes.Erase(prevId);
            m_SpriteHashes.Erase(prevId);
            m_LightHashes.Erase(prevId);
            m_CameraHashes.Erase(prevId);
        }
    }
    m_LastEntities = std::move(seenEntities);

    SortByEntityId(m_Transforms);
    SortByEntityId(m_MeshInstances);
    SortByEntityId(m_Sprites);
    SortByEntityId(m_Lights);
    SortByEntityId(m_Cameras);
    std::sort(m_RemovedEntities.begin(), m_RemovedEntities.end());

    GeRenderSceneDeltaPacket packet{};
    packet.abiVersion = GE_RENDER_SCENE_DELTA_ABI_VERSION;
    packet.fullSync = fullSync ? 1u : 0u;
    packet.frameIndex = frameIndex;
    packet.worldId = world.GetWorldId();
    packet.transformCount = static_cast<uint32_t>(m_Transforms.size());
    packet.meshInstanceCount = static_cast<uint32_t>(m_MeshInstances.size());
    packet.spriteCount = static_cast<uint32_t>(m_Sprites.size());
    packet.lightCount = static_cast<uint32_t>(m_Lights.size());
    packet.cameraCount = static_cast<uint32_t>(m_Cameras.size());
    packet.removedEntityCount = static_cast<uint32_t>(m_RemovedEntities.size());
    packet.transforms = m_Transforms.empty() ? nullptr : m_Transforms.data();
    packet.meshInstances = m_MeshInstances.empty() ? nullptr : m_MeshInstances.data();
    packet.sprites = m_Sprites.empty() ? nullptr : m_Sprites.data();
    packet.lights = m_Lights.empty() ? nullptr : m_Lights.data();
    packet.cameras = m_Cameras.empty() ? nullptr : m_Cameras.data();
    packet.removedEntityIds = m_RemovedEntities.empty() ? nullptr : m_RemovedEntities.data();
    return packet;
}

uint64_t RenderSceneDeltaExtractor::ComputeDigest(const GeRenderSceneDeltaPacket& packet)
{
    uint64_t h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::HashCombine(h, static_cast<uint64_t>(packet.abiVersion));
    h = Hashing::HashCombine(h, static_cast<uint64_t>(packet.fullSync));
    FoldSliceDigest(h, 1u, packet.transforms, packet.transformCount);
    FoldSliceDigest(h, 2u, packet.meshInstances, packet.meshInstanceCount);
    FoldSliceDigest(h, 3u, packet.sprites, packet.spriteCount);
    FoldSliceDigest(h, 4u, packet.lights, packet.lightCount);
    FoldSliceDigest(h, 5u, packet.cameras, packet.cameraCount);
    FoldSliceDigest(h, 6u, packet.removedEntityIds, packet.removedEntityCount);
    return h;
}

} // namespace GameEngine::Engine::Renderer

struct GeRenderSceneDeltaExtractor
{
    GameEngine::Engine::Renderer::RenderSceneDeltaExtractor Impl;
};

extern "C" {

GeRenderSceneDeltaExtractor* ge_render_delta_create_extractor(void)
{
    return new GeRenderSceneDeltaExtractor();
}

void ge_render_delta_destroy_extractor(GeRenderSceneDeltaExtractor* extractor)
{
    delete extractor;
}

void ge_render_delta_force_full_sync(GeRenderSceneDeltaExtractor* extractor)
{
    if (extractor)
        extractor->Impl.ForceFullSync();
}

int ge_render_delta_extract_world(GeRenderSceneDeltaExtractor* extractor,
                                  void* ecsWorld,
                                  uint64_t frameIndex,
                                  GeRenderSceneDeltaPacket* outPacket)
{
    if (!extractor || !ecsWorld || !outPacket)
        return 0;
    *outPacket = extractor->Impl.Extract(*static_cast<GameEngine::ECS::World*>(ecsWorld), frameIndex);
    return 1;
}

uint64_t ge_render_delta_packet_digest(const GeRenderSceneDeltaPacket* packet)
{
    if (!packet)
        return 0u;
    return GameEngine::Engine::Renderer::RenderSceneDeltaExtractor::ComputeDigest(*packet);
}

} // extern "C"
