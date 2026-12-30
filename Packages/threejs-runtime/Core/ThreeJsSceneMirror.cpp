#include "ThreeJsSceneMirror.h"
#include "ThreeJsSceneComponent.h"

#include "Assets/ModelAsset.h"
#include "Components/Hierarchy.h"
#include "Components/HierarchyQueries.h"
#include "Components/Name.h"
#include "Components/Rendering/Camera.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/PostProcessEffects/PathTracingEffect.h"
#include "Components/Rendering/PostProcessVolume.h"
#include "Components/RuntimeOnlyEntity.h"
#include "Components/SceneEntityTag.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECSModules/Rendering/Systems/KeyedWorldSubmissions.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/Systems/WorldInstanceUtils.h"
#include "Logger/Logger.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Materials/MaterialDocument.h"

#include <bit>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <unordered_set>

namespace GameEngine::ThreeJsRuntime
{

namespace
{

// Convert Three.js RH column-major 4x4 matrix into Lucia LH via Z-reflection S = diag(1, 1, -1):
// M_lucia = S * M_three * S (keeps det > 0 and orthonormal handedness matching Lucia).
void ConvertThreeMatrixToLuciaTransform(const float m[16], Components::Transform& outTf)
{
    outTf.Position = Mathematics::WorldPosition{
        static_cast<double>(m[12]),
        static_cast<double>(m[13]),
        static_cast<double>(-m[14]),
    };

    float* b = outTf.Basis.Data();
    b[0] = m[0];
    b[1] = m[1];
    b[2] = -m[2];

    b[3] = m[4];
    b[4] = m[5];
    b[5] = -m[6];

    b[6] = -m[8];
    b[7] = -m[9];
    b[8] = m[10];
    outTf.Padding = 0u;
}

void DecomposeRhMatrixBasisToQuatScale(const float col0[3], const float col1[3], const float col2[3], float outQuat[4],
                                       float outScale[3])
{
    outScale[0] = std::sqrt(col0[0] * col0[0] + col0[1] * col0[1] + col0[2] * col0[2]);
    outScale[1] = std::sqrt(col1[0] * col1[0] + col1[1] * col1[1] + col1[2] * col1[2]);
    outScale[2] = std::sqrt(col2[0] * col2[0] + col2[1] * col2[1] + col2[2] * col2[2]);

    const float det = col0[0] * (col1[1] * col2[2] - col1[2] * col2[1]) -
                      col1[0] * (col0[1] * col2[2] - col0[2] * col2[1]) +
                      col2[0] * (col0[1] * col1[2] - col0[2] * col1[1]);
    if (det < 0.0f)
        outScale[0] = -outScale[0];

    const float sx = std::abs(outScale[0]) > 1e-6f ? outScale[0] : 1.0f;
    const float sy = std::abs(outScale[1]) > 1e-6f ? outScale[1] : 1.0f;
    const float sz = std::abs(outScale[2]) > 1e-6f ? outScale[2] : 1.0f;

    const float r00 = col0[0] / sx, r10 = col0[1] / sx, r20 = col0[2] / sx;
    const float r01 = col1[0] / sy, r11 = col1[1] / sy, r21 = col1[2] / sy;
    const float r02 = col2[0] / sz, r12 = col2[1] / sz, r22 = col2[2] / sz;

    const float trace = r00 + r11 + r22;
    float qx = 0.0f, qy = 0.0f, qz = 0.0f, qw = 1.0f;
    if (trace > 0.0f)
    {
        const float s = 0.5f / std::sqrt(trace + 1.0f);
        qw = 0.25f / s;
        qx = (r21 - r12) * s;
        qy = (r02 - r20) * s;
        qz = (r10 - r01) * s;
    }
    else if (r00 > r11 && r00 > r22)
    {
        const float s = 2.0f * std::sqrt(1.0f + r00 - r11 - r22);
        qw = (r21 - r12) / s;
        qx = 0.25f * s;
        qy = (r01 + r10) / s;
        qz = (r02 + r20) / s;
    }
    else if (r11 > r22)
    {
        const float s = 2.0f * std::sqrt(1.0f + r11 - r00 - r22);
        qw = (r02 - r20) / s;
        qx = (r01 + r10) / s;
        qy = 0.25f * s;
        qz = (r12 + r21) / s;
    }
    else
    {
        const float s = 2.0f * std::sqrt(1.0f + r22 - r00 - r11);
        qw = (r10 - r01) / s;
        qx = (r02 + r20) / s;
        qy = (r12 + r21) / s;
        qz = 0.25f * s;
    }

    const float qLen = std::sqrt(qx * qx + qy * qy + qz * qz + qw * qw);
    const float invQ = (qLen > 1e-6f) ? (1.0f / qLen) : 1.0f;
    outQuat[0] = qx * invQ;
    outQuat[1] = qy * invQ;
    outQuat[2] = qz * invQ;
    outQuat[3] = qw * invQ;
}

void ExtractRhTrsFromLuciaTransform(const Components::Transform& tf, float outPos[3], float outQuat[4],
                                    float outScale[3])
{
    outPos[0] = static_cast<float>(tf.Position.X);
    outPos[1] = static_cast<float>(tf.Position.Y);
    outPos[2] = static_cast<float>(-tf.Position.Z);

    const float* b = tf.Basis.Data();
    // Apply S * B * S to bring LH basis back to Three.js RH basis
    const float c0[3] = {b[0], b[1], -b[2]};
    const float c1[3] = {b[3], b[4], -b[5]};
    const float c2[3] = {-b[6], -b[7], b[8]};
    DecomposeRhMatrixBasisToQuatScale(c0, c1, c2, outQuat, outScale);
}

void QuatMulXyzw(const float a[4], const float b[4], float out[4])
{
    const float ax = a[0], ay = a[1], az = a[2], aw = a[3];
    const float bx = b[0], by = b[1], bz = b[2], bw = b[3];
    out[0] = aw * bx + ax * bw + ay * bz - az * by;
    out[1] = aw * by - ax * bz + ay * bw + az * bx;
    out[2] = aw * bz + ax * by - ay * bx + az * bw;
    out[3] = aw * bw - ax * bx - ay * by - az * bz;
}

bool TransformsDiffer(const Components::Transform& a, const Components::Transform& b, double eps)
{
    if (std::abs(a.Position.X - b.Position.X) > eps || std::abs(a.Position.Y - b.Position.Y) > eps ||
        std::abs(a.Position.Z - b.Position.Z) > eps)
    {
        return true;
    }
    const float* ba = a.Basis.Data();
    const float* bb = b.Basis.Data();
    for (int i = 0; i < 9; ++i)
    {
        if (std::abs(ba[i] - bb[i]) > static_cast<float>(eps))
            return true;
    }
    return false;
}

bool WorldTransformsDiffer(const Components::WorldTransform& a, const Components::Transform& b, double eps)
{
    if (std::abs(a.Position.X - b.Position.X) > eps || std::abs(a.Position.Y - b.Position.Y) > eps ||
        std::abs(a.Position.Z - b.Position.Z) > eps)
    {
        return true;
    }
    const float* ba = a.Basis.Data();
    const float* bb = b.Basis.Data();
    for (int i = 0; i < 9; ++i)
    {
        if (std::abs(ba[i] - bb[i]) > static_cast<float>(eps))
            return true;
    }
    return false;
}

std::atomic<uint64_t> s_NextMirrorSessionSalt{1};

} // namespace

struct ThreeJsSceneMirror::InstanceSubmissionScratch
{
    struct DrawBatch
    {
        std::span<const uint32_t> Rows;
        Rendering::MeshGPUHandle Mesh;
        const Engine::Renderer::Material* Material = nullptr;
    };

    std::vector<const Rendering::ViewDesc*> Views;
    std::vector<Rendering::ViewId> LastSubmissionViews;
    std::vector<DrawBatch> DrawBatches;
    std::vector<Engine::Renderer::WorldSubmissionRecord> InstanceRecords;
    Engine::Renderer::KeyedWorldSubmissions Submissions;
    std::vector<Engine::Renderer::RenderServices::FrameMoverRecord> Movers;
    std::vector<Rendering::GPUScene::InstanceWrite> Writes;
    bool SubmissionsDirty = true;
};

ThreeJsSceneMirror::ThreeJsSceneMirror() = default;

ThreeJsSceneMirror::~ThreeJsSceneMirror()
{
    Shutdown();
}

void ThreeJsSceneMirror::Attach(ECS::World* world, Engine::Renderer::RenderServices* renderServices,
                                ECS::EntityHandle authoredRoot, std::function<void()> onStructureChanged,
                                std::function<void(ECS::EntityHandle)> onRootComponentEdited)
{
    Shutdown();
    m_World = world;
    m_RenderServices = renderServices;
    if (renderServices)
    {
        m_RenderServicesLifetime = renderServices->LifetimeToken();
        m_RendererGeneration = renderServices->GPUSceneGeneration();
    }
    ++m_GeometryGeneration;
    m_GuidSalt = s_NextMirrorSessionSalt.fetch_add(1, std::memory_order_relaxed);
    m_RootEntity = authoredRoot;
    m_OwnsRootEntity = !authoredRoot.IsValid();
    m_PendingResetJsOverrides = true;
    m_OnStructureChanged = std::move(onStructureChanged);
    m_OnRootComponentEdited = std::move(onRootComponentEdited);
}

void ThreeJsSceneMirror::Shutdown()
{
    m_InstanceSubmission.Reset();
    m_InstanceScratch.reset();
    for (auto& [mirrorId, node] : m_Nodes)
        ReleaseInstanceRows(node);
    const bool hadEntities = !m_Nodes.empty() || (m_OwnsRootEntity && m_RootEntity.IsValid());
    if (HasCurrentRenderer())
    {
        auto& meshReg = m_RenderServices->GetMeshGPURegistry();
        for (const auto& [geoId, regMesh] : m_RegisteredMeshes)
        {
            (void)geoId;
            if (!regMesh.Guid.IsNull())
                meshReg.UnregisterSubmesh(Rendering::MeshGPUKey{regMesh.Guid, 0});
        }
    }
    m_RegisteredMeshes.clear();

    if (m_World)
    {
        DestroyNativePathTracingVolume();
        for (const auto& [mirrorId, tracked] : m_Nodes)
        {
            if (HasCurrentRenderer() && tracked.HasNativeMaterial)
                m_RenderServices->Materials().Registry().Unregister(tracked.NativeMaterialGuid);
            if (tracked.Entity.IsValid() && m_World->IsValid(tracked.Entity))
                m_World->DestroyEntityImmediate(tracked.Entity);
        }
        if (m_OwnsRootEntity && m_RootEntity.IsValid() && m_World->IsValid(m_RootEntity))
            m_World->DestroyEntityImmediate(m_RootEntity);
    }
    m_Nodes.clear();
    m_AuthoredPoseSources.clear();
    m_EntityBitsToMirrorId.clear();
    m_AppliedSavedOverrideIds.clear();
    m_PendingReplayOverrides.clear();
    m_RootEntity = {};
    m_NativePtVolumeEntity = {};
    m_OwnsRootEntity = false;
    m_SharedScene = false;
    m_NativePtConfig = {};
    m_PendingResetJsOverrides = false;
    if (hadEntities && m_OnStructureChanged)
        m_OnStructureChanged();
    m_World = nullptr;
    m_RenderServices = nullptr;
    m_OnStructureChanged = nullptr;
    m_OnRootComponentEdited = nullptr;
}

std::optional<std::array<double, 16>> ThreeJsSceneMirror::ReadAuthoredPose(std::string_view id, bool refreshIndex)
{
    if (!m_World)
        return std::nullopt;

    if (refreshIndex)
    {
        m_AuthoredPoseSources.clear();
        m_World->Query<ECS::Read<Components::SceneEntityTag>, ECS::Read<Components::Transform>>().Each(
            [&](ECS::EntityHandle entity, const Components::SceneEntityTag& tag, const Components::Transform&) {
                if (m_World->HasComponent<Components::RuntimeOnlyEntity>(entity))
                    return;
                const auto [it, inserted] = m_AuthoredPoseSources.try_emplace(std::string(tag.View()), entity);
                if (!inserted)
                    it->second = {};
            });
    }
    if (id.empty() || id.size() > sizeof(Components::SceneEntityTag::value))
        return std::nullopt;
    const auto found = m_AuthoredPoseSources.find(std::string(id));
    if (found == m_AuthoredPoseSources.end() || !found->second.IsValid() || found->second == m_RootEntity)
        return std::nullopt;
    const auto source = found->second;
    if (!m_World->IsValid(source) || !m_World->HasComponent<Components::Transform>(source))
        return std::nullopt;
    const auto world = Components::ComputeWorldPose(*m_World, source);
    const auto host = Components::ComputeWorldPose(*m_World, m_RootEntity);
    const auto& hostBasis = host.Basis.GetGLM();
    if (glm::determinant(hostBasis) == 0.0f)
        return std::nullopt;
    const auto localBasis = glm::inverse(hostBasis) * world.Basis.GetGLM();
    const auto position = Components::LocalPositionUnder(host, world.Position);
    return std::array<double, 16>{
        localBasis[0][0], localBasis[0][1], -localBasis[0][2], 0,
        localBasis[1][0], localBasis[1][1], -localBasis[1][2], 0,
        -localBasis[2][0], -localBasis[2][1], localBasis[2][2], 0,
        position.X, position.Y, -position.Z, 1,
    };
}

void ThreeJsSceneMirror::RegisterOutlineGeometry(uint32_t geoId, const float* positions, uint32_t vertexCount,
                                                 const uint32_t* indices, uint32_t indexCount,
                                                 const float* normals, const float* uvs)
{
    if (!HasCurrentRenderer() || geoId == 0 || !positions || vertexCount < 3)
        return;
    if (m_RegisteredMeshes.find(geoId) != m_RegisteredMeshes.end())
        return;

    Mesh mesh;
    mesh.Name = "ThreeJsMirrorMesh";
    mesh.PrimitiveTopology = MeshPrimitiveTopology::Triangles;
    mesh.Vertices.resize(vertexCount);
    for (uint32_t i = 0; i < vertexCount; ++i)
    {
        Vertex& v = mesh.Vertices[i];
        v.Position[0] = positions[i * 3u + 0u];
        v.Position[1] = positions[i * 3u + 1u];
        v.Position[2] = -positions[i * 3u + 2u];
        if (normals)
        {
            float nx = normals[i * 3u + 0u];
            float ny = normals[i * 3u + 1u];
            float nz = -normals[i * 3u + 2u];
            const float nLenSq = nx * nx + ny * ny + nz * nz;
            if (nLenSq > 1e-12f && std::isfinite(nLenSq))
            {
                const float invL = 1.0f / std::sqrt(nLenSq);
                nx *= invL;
                ny *= invL;
                nz *= invL;
            }
            else
            {
                nx = 0.0f;
                ny = 1.0f;
                nz = 0.0f;
            }
            v.Normal[0] = nx;
            v.Normal[1] = ny;
            v.Normal[2] = nz;
        }
        else
        {
            v.Normal[0] = 0.0f;
            v.Normal[1] = 0.0f;
            v.Normal[2] = 0.0f;
        }
        v.TexCoords[0] = uvs ? uvs[i * 2u + 0u] : 0.0f;
        v.TexCoords[1] = uvs ? uvs[i * 2u + 1u] : 0.0f;
        v.Tangent[0] = 1.0f;
        v.Tangent[1] = 0.0f;
        v.Tangent[2] = 0.0f;
        v.Tangent[3] = 1.0f;
    }

    const uint32_t rawCount = (indices && indexCount >= 3u) ? indexCount : vertexCount;
    const uint32_t triCount = rawCount / 3u;
    if (triCount == 0u)
        return;
    mesh.Indices.reserve(triCount * 3u);
    for (uint32_t t = 0; t < triCount; ++t)
    {
        const uint32_t i0 = (indices && indexCount >= 3u) ? indices[t * 3u + 0u] : (t * 3u + 0u);
        const uint32_t i1 = (indices && indexCount >= 3u) ? indices[t * 3u + 1u] : (t * 3u + 1u);
        const uint32_t i2 = (indices && indexCount >= 3u) ? indices[t * 3u + 2u] : (t * 3u + 2u);
        if (i0 < vertexCount && i1 < vertexCount && i2 < vertexCount)
        {
            // Z-reflection reverses triangle winding: emit (i0, i2, i1)
            mesh.Indices.push_back(i0);
            mesh.Indices.push_back(i2);
            mesh.Indices.push_back(i1);
        }
    }
    if (mesh.Indices.size() < 3u)
        return;

    if (!normals)
    {
        for (size_t k = 0; k + 2 < mesh.Indices.size(); k += 3)
        {
            Vertex& v0 = mesh.Vertices[mesh.Indices[k + 0]];
            Vertex& v1 = mesh.Vertices[mesh.Indices[k + 1]];
            Vertex& v2 = mesh.Vertices[mesh.Indices[k + 2]];
            const float e1x = v1.Position[0] - v0.Position[0];
            const float e1y = v1.Position[1] - v0.Position[1];
            const float e1z = v1.Position[2] - v0.Position[2];
            const float e2x = v2.Position[0] - v0.Position[0];
            const float e2y = v2.Position[1] - v0.Position[1];
            const float e2z = v2.Position[2] - v0.Position[2];
            const float fx = e1y * e2z - e1z * e2y;
            const float fy = e1z * e2x - e1x * e2z;
            const float fz = e1x * e2y - e1y * e2x;
            v0.Normal[0] += fx;
            v0.Normal[1] += fy;
            v0.Normal[2] += fz;
            v1.Normal[0] += fx;
            v1.Normal[1] += fy;
            v1.Normal[2] += fz;
            v2.Normal[0] += fx;
            v2.Normal[1] += fy;
            v2.Normal[2] += fz;
        }
        for (Vertex& v : mesh.Vertices)
        {
            const float lenSq = v.Normal[0] * v.Normal[0] + v.Normal[1] * v.Normal[1] + v.Normal[2] * v.Normal[2];
            if (lenSq > 1e-12f && std::isfinite(lenSq))
            {
                const float invL = 1.0f / std::sqrt(lenSq);
                v.Normal[0] *= invL;
                v.Normal[1] *= invL;
                v.Normal[2] *= invL;
            }
            else
            {
                v.Normal[0] = 0.0f;
                v.Normal[1] = 1.0f;
                v.Normal[2] = 0.0f;
            }
        }
    }

    GUID::Data bytes{};
    std::memcpy(bytes.data(), &m_GuidSalt, sizeof(uint64_t));
    const uint64_t hi = 0x544A534D45534800ull ^ static_cast<uint64_t>(geoId);
    std::memcpy(bytes.data() + sizeof(uint64_t), &hi, sizeof(uint64_t));
    const GUID guid(bytes);

    const Rendering::MeshGPUHandle gpu =
        m_RenderServices->GetMeshGPURegistry().RegisterSubmesh(Rendering::MeshGPUKey{guid, 0u}, mesh, true);
    if (gpu.IsValid())
        m_RegisteredMeshes.emplace(geoId, RegisteredMesh{guid, gpu.id});
}

void ThreeJsSceneMirror::EnsureRootEntity()
{
    if (!m_World || !m_OwnsRootEntity)
        return;
    if (m_RootEntity.IsValid() && m_World->IsValid(m_RootEntity))
        return;

    m_RootEntity = m_World->CreateEntity();
    if (!m_RootEntity.IsValid())
        return;
    m_World->AddComponentImmediate(m_RootEntity, Components::Transform{});
    m_World->AddComponentImmediate(m_RootEntity, Components::Name{Components::MakeName("Three.js Scene")});
    if (auto* wt = m_World->GetComponentForWrite<Components::WorldTransform>(m_RootEntity))
    {
        wt->Position = Mathematics::WorldPosition{};
        wt->Basis = Mathematics::Matrix3x3::Identity();
        ++wt->Version;
    }
}

void ThreeJsSceneMirror::PullUserEdits(std::vector<UserNodeOverride>& outOverrides)
{
    bool resetIgnored = false;
    PullUserEdits(outOverrides, resetIgnored);
}

void ThreeJsSceneMirror::PullUserEdits(std::vector<UserNodeOverride>& outOverrides, bool& outResetJsOverrides)
{
    outOverrides.clear();
    outResetJsOverrides = m_PendingResetJsOverrides;
    m_PendingResetJsOverrides = false;

    if (!m_PendingReplayOverrides.empty())
    {
        outOverrides = std::move(m_PendingReplayOverrides);
        m_PendingReplayOverrides.clear();
    }

    if (!m_World || m_Nodes.empty())
        return;

    Components::ThreeJsScene* sceneComp =
        (m_RootEntity.IsValid() && m_World->IsValid(m_RootEntity))
            ? m_World->GetComponentForWrite<Components::ThreeJsScene>(m_RootEntity)
            : nullptr;
    bool persistedAnyEdit = false;

    std::vector<uint32_t> deletedIds;
    for (auto& [mirrorId, tracked] : m_Nodes)
    {
        if (!tracked.Entity.IsValid() || !m_World->IsValid(tracked.Entity))
        {
            UserNodeOverride ov{};
            ov.MirrorId = mirrorId;
            ov.Deleted = true;
            outOverrides.push_back(ov);
            deletedIds.push_back(mirrorId);

            if (sceneComp && !tracked.NodePath.empty())
            {
                UpsertNodeOverride(*sceneComp, tracked.NodePath, [](Components::ThreeJsNodeOverrideEntry& entry) {
                    entry.Deleted = true;
                });
                persistedAnyEdit = true;
            }
            continue;
        }

        UserNodeOverride ov{};
        ov.MirrorId = mirrorId;
        bool anyChange = false;

        const bool curEnabled = ECS::Entity(m_World, tracked.Entity).IsEnabled();
        if (curEnabled != tracked.LastEnabled)
        {
            ov.HasVisibilityOverride = true;
            ov.Visible = curEnabled;
            tracked.LastEnabled = curEnabled;
            anyChange = true;
        }

        if (const auto* curTf = m_World->GetComponent<Components::Transform>(tracked.Entity);
            curTf && !tracked.PoseBound)
        {
            if (TransformsDiffer(*curTf, tracked.LastWrittenTransform, 1e-4))
            {
                float prevPos[3]{}, prevQuat[4]{}, prevScale[3]{};
                float curPos[3]{}, curQuat[4]{}, curScale[3]{};
                ExtractRhTrsFromLuciaTransform(tracked.LastWrittenTransform, prevPos, prevQuat, prevScale);
                ExtractRhTrsFromLuciaTransform(*curTf, curPos, curQuat, curScale);

                ov.HasTransformDelta = true;
                ov.DeltaPos[0] = curPos[0] - prevPos[0];
                ov.DeltaPos[1] = curPos[1] - prevPos[1];
                ov.DeltaPos[2] = curPos[2] - prevPos[2];

                const float invPrevQuat[4] = {-prevQuat[0], -prevQuat[1], -prevQuat[2], prevQuat[3]};
                QuatMulXyzw(curQuat, invPrevQuat, ov.DeltaQuat);
                const float qLen = std::sqrt(ov.DeltaQuat[0] * ov.DeltaQuat[0] + ov.DeltaQuat[1] * ov.DeltaQuat[1] +
                                             ov.DeltaQuat[2] * ov.DeltaQuat[2] + ov.DeltaQuat[3] * ov.DeltaQuat[3]);
                if (qLen > 1e-6f)
                {
                    const float invL = 1.0f / qLen;
                    ov.DeltaQuat[0] *= invL;
                    ov.DeltaQuat[1] *= invL;
                    ov.DeltaQuat[2] *= invL;
                    ov.DeltaQuat[3] *= invL;
                }

                ov.ScaleMult[0] = (std::abs(prevScale[0]) > 1e-5f) ? (curScale[0] / prevScale[0]) : 1.0f;
                ov.ScaleMult[1] = (std::abs(prevScale[1]) > 1e-5f) ? (curScale[1] / prevScale[1]) : 1.0f;
                ov.ScaleMult[2] = (std::abs(prevScale[2]) > 1e-5f) ? (curScale[2] / prevScale[2]) : 1.0f;

                tracked.LastWrittenTransform = *curTf;
                anyChange = true;
            }
        }

        if (anyChange)
        {
            outOverrides.push_back(ov);
            if (sceneComp && !tracked.NodePath.empty())
            {
                UpsertNodeOverride(*sceneComp, tracked.NodePath, [&ov](Components::ThreeJsNodeOverrideEntry& entry) {
                    if (ov.HasVisibilityOverride)
                    {
                        entry.HasVisibilityOverride = true;
                        entry.Visible = ov.Visible;
                    }
                    if (ov.HasTransformDelta)
                        ComposeTransformOverride(entry, ov.DeltaPos, ov.DeltaQuat, ov.ScaleMult);
                });
                persistedAnyEdit = true;
            }
        }
    }

    for (const uint32_t deadId : deletedIds)
    {
        if (const auto it = m_Nodes.find(deadId); it != m_Nodes.end())
        {
            ReleaseInstanceRows(it->second);
            if (HasCurrentRenderer() && it->second.HasNativeMaterial)
                m_RenderServices->Materials().Registry().Unregister(it->second.NativeMaterialGuid);
            m_EntityBitsToMirrorId.erase(it->second.Entity.Bits());
            m_Nodes.erase(it);
        }
    }

    if (persistedAnyEdit && m_OnRootComponentEdited && m_RootEntity.IsValid() && m_World->IsValid(m_RootEntity))
        m_OnRootComponentEdited(m_RootEntity);
}

void ThreeJsSceneMirror::InstanceBatch::Update(std::span<const uint8_t> bytes,
                                             const Mathematics::BoundingBox& meshBounds)
{
    constexpr size_t kMatrixBytes = sizeof(SourceMatrix);
    const size_t count = bytes.size() % kMatrixBytes == 0 ? bytes.size() / kMatrixBytes : 0;
    const size_t previousCount = Source.size();
    const bool meshBoundsChanged = MeshBounds.ToAABB() != meshBounds.ToAABB();
    MeshBounds = meshBounds;
    Source.resize(count);
    Matrices.resize(count);
    Ranges.resize((count + kInstancesPerRange - 1) / kInstancesPerRange);

    bool boundsChanged = count != previousCount || meshBoundsChanged;
    for (size_t first = 0; first < count; first += kInstancesPerRange)
    {
        auto& range = Ranges[first / kInstancesPerRange];
        const size_t end = std::min(first + kInstancesPerRange, count);
        const bool resized = end != std::min(first + kInstancesPerRange, previousCount);
        const uint8_t* beginBytes = bytes.data() + first * kMatrixBytes;
        const bool sourceChanged = end > previousCount ||
            std::memcmp(Source.data() + first, beginBytes, (end - first) * kMatrixBytes) != 0;
        if (!sourceChanged && !resized && !meshBoundsChanged)
            continue;

        range.Bounds = Mathematics::AABB::Empty();
        for (size_t index = first; index < end; ++index)
        {
            auto& current = Matrices[index];
            if (sourceChanged)
            {
                const uint8_t* incoming = bytes.data() + index * kMatrixBytes;
                if (index >= previousCount || std::memcmp(Source[index].data(), incoming, kMatrixBytes) != 0)
                {
                    range.DirtyMatrices |= uint64_t{1} << (index - first);
                    Mathematics::Matrix4x4 matrix;
                    float* elements = matrix.Data();
                    std::memcpy(elements, incoming, kMatrixBytes);
                    if (elements[3] != 0.0f || elements[7] != 0.0f || elements[11] != 0.0f || elements[15] != 1.0f ||
                        !std::ranges::all_of(std::span(elements, 16), [](float value) { return std::isfinite(value); }))
                    {
                        current.reset();
                        continue;
                    }

                    // S * M * S converts a local matrix to Lucia handedness.
                    elements[2] = -elements[2];
                    elements[6] = -elements[6];
                    elements[8] = -elements[8];
                    elements[9] = -elements[9];
                    elements[11] = -elements[11];
                    elements[14] = -elements[14];
                    current = matrix;
                }
            }

            if (current)
                range.Bounds.Expand(meshBounds.TransformToAABB(current->Data()));
        }
        if (sourceChanged)
            std::memcpy(Source.data() + first, beginBytes, (end - first) * kMatrixBytes);

        if (meshBoundsChanged)
            range.DirtyMatrices = ~uint64_t{0};
        boundsChanged = true;
    }

    if (boundsChanged)
    {
        Bounds = Mathematics::AABB::Empty();
        for (const auto& range : Ranges)
            Bounds.Expand(range.Bounds);
    }
}

void ThreeJsSceneMirror::InstanceBatch::UpdateColors(std::span<const uint8_t> bytes)
{
    constexpr size_t kColorBytes = sizeof(SourceColor);
    const size_t count = bytes.size() % kColorBytes == 0 ? std::min(Matrices.size(), bytes.size() / kColorBytes) : 0;
    const size_t previousCount = Colors.size();
    Colors.resize(count);

    const size_t sharedCount = std::min(count, previousCount);
    for (size_t first = 0; first < sharedCount; first += kInstancesPerRange)
    {
        const size_t end = std::min(first + kInstancesPerRange, sharedCount);
        const uint8_t* incoming = bytes.data() + first * kColorBytes;
        const size_t byteCount = (end - first) * kColorBytes;
        if (std::memcmp(Colors.data() + first, incoming, byteCount) == 0)
            continue;

        auto& range = Ranges[first / kInstancesPerRange];
        for (size_t index = first; index < end; ++index)
        {
            if (std::memcmp(Colors[index].data(), bytes.data() + index * kColorBytes, kColorBytes) != 0)
                range.DirtyColors |= uint64_t{1} << (index - first);
        }
        std::memcpy(Colors.data() + first, incoming, byteCount);
    }

    // New colors and colors that revert to white can change a retained GPU row.
    const size_t activeEnd = std::min(std::max(count, previousCount), Matrices.size());
    for (size_t index = sharedCount; index < activeEnd; ++index)
        Ranges[index / kInstancesPerRange].DirtyColors |= uint64_t{1} << (index % kInstancesPerRange);
    if (count > sharedCount)
        std::memcpy(Colors.data() + sharedCount, bytes.data() + sharedCount * kColorBytes, (count - sharedCount) * kColorBytes);
}

Mathematics::Vector4 ThreeJsSceneMirror::InstanceBatch::ColorPayload(size_t index) const
{
    if (index < Colors.size())
    {
        const auto& color = Colors[index];
        if (std::ranges::all_of(color, [](float value) { return std::isfinite(value); }))
            return {color[0], color[1], color[2], 1.0f};
    }
    return {1.0f, 1.0f, 1.0f, 1.0f};
}

bool ThreeJsSceneMirror::InstanceBatch::IsColorDirty(size_t index) const
{
    return (Ranges[index / kInstancesPerRange].DirtyColors & (uint64_t{1} << (index % kInstancesPerRange))) != 0;
}

bool ThreeJsSceneMirror::InstanceBatch::IsDirty(size_t index) const
{
    return (Ranges[index / kInstancesPerRange].DirtyMatrices & (uint64_t{1} << (index % kInstancesPerRange))) != 0;
}

void ThreeJsSceneMirror::InstanceBatch::ClearDirtyRanges()
{
    for (auto& range : Ranges)
    {
        range.DirtyMatrices = 0;
        range.DirtyColors = 0;
    }
}

void ThreeJsSceneMirror::SyncFromScene(std::span<const MirrorNodeDesc> nodes,
                                    ReadInstanceAttributes readInstanceAttributes)
{
    if (!m_World)
        return;

    RefreshRenderer();
    bool hasInstanceBatches = false;
    bool structureChanged = false;
    const bool rootWasValid = m_RootEntity.IsValid() && m_World->IsValid(m_RootEntity);
    EnsureRootEntity();
    if (!m_RootEntity.IsValid() || !m_World->IsValid(m_RootEntity))
        return;
    if (!rootWasValid)
        structureChanged = true;

    std::unordered_set<uint32_t> activeIds;
    activeIds.reserve(nodes.size());
    std::unordered_map<uint32_t, std::unordered_map<std::string, uint32_t>> siblingNameCounts;
    std::unordered_map<uint32_t, std::string> nodeSegment;
    std::unordered_map<uint32_t, uint32_t> nodeParent;
    for (const MirrorNodeDesc& desc : nodes)
    {
        activeIds.insert(desc.MirrorId);
        nodeParent[desc.MirrorId] = desc.ParentMirrorId;
        const std::string baseName = desc.Name.empty() ? std::string("Node") : desc.Name;
        const uint32_t dupIdx = siblingNameCounts[desc.ParentMirrorId][baseName]++;
        nodeSegment[desc.MirrorId] =
            (dupIdx == 0) ? baseName : (baseName + "[" + std::to_string(dupIdx) + "]");
    }

    std::unordered_map<uint32_t, std::string> nodeFullPath;
    auto resolveNodePath = [&](uint32_t mirrorId) -> const std::string& {
        if (const auto cached = nodeFullPath.find(mirrorId); cached != nodeFullPath.end())
            return cached->second;
        std::vector<std::string> parts;
        std::unordered_set<uint32_t> visited;
        uint32_t cur = mirrorId;
        while (cur != 0 && visited.insert(cur).second)
        {
            const auto segIt = nodeSegment.find(cur);
            if (segIt == nodeSegment.end())
                break;
            parts.push_back(segIt->second);
            const auto pIt = nodeParent.find(cur);
            cur = (pIt != nodeParent.end()) ? pIt->second : 0u;
        }
        std::string full;
        for (auto it = parts.rbegin(); it != parts.rend(); ++it)
        {
            if (!full.empty())
                full += '/';
            full += *it;
        }
        return nodeFullPath.emplace(mirrorId, std::move(full)).first->second;
    };

    const Components::ThreeJsScene* sceneComp = m_World->GetComponent<Components::ThreeJsScene>(m_RootEntity);

    // Destroy proxy entities whose Three.js nodes were removed
    std::vector<uint32_t> removedIds;
    for (const auto& [mirrorId, tracked] : m_Nodes)
    {
        if (activeIds.find(mirrorId) == activeIds.end())
            removedIds.push_back(mirrorId);
    }
    for (const uint32_t deadId : removedIds)
    {
        auto it = m_Nodes.find(deadId);
        if (it == m_Nodes.end())
            continue;
        ReleaseInstanceRows(it->second);
        if (HasCurrentRenderer() && it->second.HasNativeMaterial)
            m_RenderServices->Materials().Registry().Unregister(it->second.NativeMaterialGuid);
        if (it->second.Entity.IsValid() && m_World->IsValid(it->second.Entity))
            m_World->DestroyEntityImmediate(it->second.Entity);
        m_EntityBitsToMirrorId.erase(it->second.Entity.Bits());
        m_Nodes.erase(it);
        structureChanged = true;
    }

    const bool composeHostPose = std::ranges::any_of(nodes, &MirrorNodeDesc::PoseBound);
    const auto hostPose = composeHostPose
        ? Components::ComputeWorldPose(*m_World, m_RootEntity)
        : Components::WorldTransform{};
    SceneMirrorSyncStats syncStats{};
    syncStats.TotalNodes = static_cast<uint32_t>(nodes.size());
    syncStats.SyncCount = m_LastSyncStats.SyncCount + 1u;
    // Pass 1: ensure entities exist and sync Transform / Name / LocalBounds / Camera / Visibility
    for (const MirrorNodeDesc& desc : nodes)
    {
        auto [it, inserted] = m_Nodes.try_emplace(desc.MirrorId);
        TrackedNode& tracked = it->second;

        if (inserted || !tracked.Entity.IsValid() || !m_World->IsValid(tracked.Entity))
        {
            tracked.Entity = m_World->CreateEntity();
            if (!tracked.Entity.IsValid())
                continue;
            m_World->AddComponentImmediate(tracked.Entity, Components::Transform{});
            m_World->AddComponentImmediate(tracked.Entity,
                                           Components::RuntimeOnlyEntity{.Active = true, .VisibleInHierarchy = true});
            m_EntityBitsToMirrorId[tracked.Entity.Bits()] = desc.MirrorId;
            tracked.ParentMirrorId = UINT32_MAX; // force parent assignment in pass 2
            tracked.OutlineGeoId = desc.OutlineGeoId;
            tracked.LastName.clear();
            tracked.HasBounds = false;
            tracked.LastEnabled = true;
            structureChanged = true;
        }
        tracked.OutlineGeoId = desc.OutlineGeoId;
        tracked.NodePath = resolveNodePath(desc.MirrorId);

        if (sceneComp && m_AppliedSavedOverrideIds.find(desc.MirrorId) == m_AppliedSavedOverrideIds.end())
        {
            m_AppliedSavedOverrideIds.insert(desc.MirrorId);
            if (const auto saved = FindNodeOverride(*sceneComp, tracked.NodePath))
            {
                UserNodeOverride replay{};
                replay.MirrorId = desc.MirrorId;
                replay.HasTransformDelta = saved->HasTransformDelta;
                std::memcpy(replay.DeltaPos, saved->DeltaPos, sizeof(replay.DeltaPos));
                std::memcpy(replay.DeltaQuat, saved->DeltaQuat, sizeof(replay.DeltaQuat));
                std::memcpy(replay.ScaleMult, saved->ScaleMult, sizeof(replay.ScaleMult));
                replay.HasVisibilityOverride = saved->HasVisibilityOverride;
                replay.Visible = saved->Visible;
                replay.Deleted = saved->Deleted;
                m_PendingReplayOverrides.push_back(replay);
            }
        }

        bool nodeTransformDirty = inserted;
        bool nodeMaterialDirty = inserted;
        if (tracked.LastName != desc.Name)
        {
            m_World->AddComponentImmediate(tracked.Entity, Components::Name{Components::MakeName(desc.Name)});
            tracked.LastName = desc.Name;
        }

        if (tracked.LastEnabled != desc.Visible)
        {
            ECS::Entity(m_World, tracked.Entity).SetEnabled(desc.Visible);
            tracked.LastEnabled = desc.Visible;
            structureChanged = true;
        }

        tracked.PoseBound = desc.PoseBound;
        Components::Transform localTf{};
        ConvertThreeMatrixToLuciaTransform(desc.LocalMatrix, localTf);
        const auto* existing = tracked.PoseBound ? m_World->GetComponent<Components::Transform>(tracked.Entity)
                                                   : nullptr;
        if (TransformsDiffer(localTf, existing ? *existing : tracked.LastWrittenTransform, 1e-5))
        {
            if (auto* tf = m_World->GetComponentForWrite<Components::Transform>(tracked.Entity))
                *tf = localTf;
            else
                m_World->AddComponentImmediate(tracked.Entity, localTf);
            tracked.LastWrittenTransform = localTf;
            nodeTransformDirty = true;
        }

        Components::Transform worldTf{};
        ConvertThreeMatrixToLuciaTransform(desc.WorldMatrix, worldTf);
        if (composeHostPose)
        {
            Components::WorldTransform composed{};
            Components::ComposeWorldPose(hostPose, worldTf, composed);
            worldTf.Position = composed.Position;
            worldTf.Basis = composed.Basis;
        }
        if (auto* wt = m_World->GetComponentForWrite<Components::WorldTransform>(tracked.Entity))
        {
            if (WorldTransformsDiffer(*wt, worldTf, 1e-5))
            {
                wt->Position = worldTf.Position;
                wt->Basis = worldTf.Basis;
                ++wt->Version;
            }
        }

        if (!desc.IsInstancedMesh && tracked.Instances)
        {
            ReleaseInstanceRows(tracked);
            tracked.Instances.reset();
            if (tracked.HasBounds)
                m_World->RemoveComponentImmediate<Components::LocalBounds>(tracked.Entity);
            tracked.HasBounds = false;
        }

        if (desc.HasBounds && !desc.IsInstancedMesh)
        {
            const bool boundsChanged =
                !tracked.HasBounds ||
                std::abs(tracked.BoundsMin[0] - desc.BoundsMin[0]) > 1e-4f ||
                std::abs(tracked.BoundsMin[1] - desc.BoundsMin[1]) > 1e-4f ||
                std::abs(tracked.BoundsMin[2] - desc.BoundsMin[2]) > 1e-4f ||
                std::abs(tracked.BoundsMax[0] - desc.BoundsMax[0]) > 1e-4f ||
                std::abs(tracked.BoundsMax[1] - desc.BoundsMax[1]) > 1e-4f ||
                std::abs(tracked.BoundsMax[2] - desc.BoundsMax[2]) > 1e-4f;
            if (boundsChanged)
            {
                const Mathematics::Vector3 minL(desc.BoundsMin[0], desc.BoundsMin[1], -desc.BoundsMax[2]);
                const Mathematics::Vector3 maxL(desc.BoundsMax[0], desc.BoundsMax[1], -desc.BoundsMin[2]);
                Components::LocalBounds lb{};
                lb.Box.center = (minL + maxL) * 0.5f;
                const Mathematics::Vector3 half = (maxL - minL) * 0.5f;
                lb.Box.halfExtents = Mathematics::Vector3(std::max(half.x, 0.05f), std::max(half.y, 0.05f),
                                                          std::max(half.z, 0.05f));
                lb.DynamicObject = true;
                lb.CastShadows = false;
                m_World->AddComponentImmediate(tracked.Entity, lb);
                std::memcpy(tracked.BoundsMin, desc.BoundsMin, sizeof(tracked.BoundsMin));
                std::memcpy(tracked.BoundsMax, desc.BoundsMax, sizeof(tracked.BoundsMax));
                tracked.HasBounds = true;
            }
        }
        else if (tracked.HasBounds && !desc.IsInstancedMesh)
        {
            if (m_World->HasComponent<Components::LocalBounds>(tracked.Entity))
                m_World->RemoveComponentImmediate<Components::LocalBounds>(tracked.Entity);
            tracked.HasBounds = false;
        }

        if (desc.IsCamera && !m_SharedScene)
        {
            const auto* existingCam = m_World->GetComponent<Components::Camera>(tracked.Entity);
            const bool camDiff = !existingCam || existingCam->Perspective != desc.CameraPerspective ||
                                 std::abs(existingCam->FovY - desc.CameraFovY) > 1e-3f ||
                                 std::abs(existingCam->NearZ - desc.CameraNear) > 1e-4f ||
                                 std::abs(existingCam->FarZ - desc.CameraFar) > 1e-2f ||
                                 std::abs(existingCam->OrthographicSize - desc.CameraOrthoSize) > 1e-3f;
            if (camDiff)
            {
                Components::Camera cam = existingCam ? *existingCam : Components::Camera{};
                cam.Perspective = desc.CameraPerspective;
                cam.FovY = std::clamp(desc.CameraFovY, 1.0f, 179.0f);
                cam.NearZ = std::max(0.001f, desc.CameraNear);
                cam.FarZ = std::max(cam.NearZ + 1.0f, desc.CameraFar);
                cam.OrthographicSize = std::max(0.01f, desc.CameraOrthoSize);
                m_World->AddComponentImmediate(tracked.Entity, cam);
            }
        }

        const bool matChanged =
            (tracked.HasMaterialDesc != desc.HasMaterial) ||
            std::abs(tracked.LastBaseColor[0] - desc.BaseColor[0]) > 1e-4f ||
            std::abs(tracked.LastBaseColor[1] - desc.BaseColor[1]) > 1e-4f ||
            std::abs(tracked.LastBaseColor[2] - desc.BaseColor[2]) > 1e-4f ||
            std::abs(tracked.LastBaseColor[3] - desc.BaseColor[3]) > 1e-4f ||
            std::abs(tracked.LastRoughness - desc.Roughness) > 1e-4f ||
            std::abs(tracked.LastMetallic - desc.Metallic) > 1e-4f ||
            std::abs(tracked.LastEmissive[0] - desc.Emissive[0]) > 1e-4f ||
            std::abs(tracked.LastEmissive[1] - desc.Emissive[1]) > 1e-4f ||
            std::abs(tracked.LastEmissive[2] - desc.Emissive[2]) > 1e-4f ||
            std::abs(tracked.LastEmissiveIntensity - desc.EmissiveIntensity) > 1e-4f ||
            (tracked.LastDoubleSided != desc.DoubleSided);
        if (matChanged)
        {
            nodeMaterialDirty = true;
            tracked.HasMaterialDesc = desc.HasMaterial;
            std::memcpy(tracked.LastBaseColor, desc.BaseColor, sizeof(tracked.LastBaseColor));
            tracked.LastRoughness = desc.Roughness;
            tracked.LastMetallic = desc.Metallic;
            std::memcpy(tracked.LastEmissive, desc.Emissive, sizeof(tracked.LastEmissive));
            tracked.LastEmissiveIntensity = desc.EmissiveIntensity;
            tracked.LastDoubleSided = desc.DoubleSided;
            tracked.MaterialDocDirty = true;
        }

        const bool lightChanged =
            (tracked.LastLightKind != desc.LightKind) ||
            std::abs(tracked.LastLightColor[0] - desc.LightColor[0]) > 1e-4f ||
            std::abs(tracked.LastLightColor[1] - desc.LightColor[1]) > 1e-4f ||
            std::abs(tracked.LastLightColor[2] - desc.LightColor[2]) > 1e-4f ||
            std::abs(tracked.LastLightIntensity - desc.LightIntensity) > 1e-4f ||
            std::abs(tracked.LastLightRange - desc.LightRange) > 1e-3f ||
            std::abs(tracked.LastLightInnerAngle - desc.LightInnerAngle) > 1e-4f ||
            std::abs(tracked.LastLightOuterAngle - desc.LightOuterAngle) > 1e-4f ||
            (tracked.LastLightCastShadow != desc.LightCastShadow);
        if (lightChanged)
        {
            tracked.LastLightKind = desc.LightKind;
            std::memcpy(tracked.LastLightColor, desc.LightColor, sizeof(tracked.LastLightColor));
            tracked.LastLightIntensity = desc.LightIntensity;
            tracked.LastLightRange = desc.LightRange;
            tracked.LastLightInnerAngle = desc.LightInnerAngle;
            tracked.LastLightOuterAngle = desc.LightOuterAngle;
            tracked.LastLightCastShadow = desc.LightCastShadow;
            tracked.LightDirty = true;
        }

        if (tracked.SupportsSharedScene != desc.SupportsSharedScene ||
            tracked.MeshCastsShadows != desc.MeshCastsShadows ||
            tracked.MeshReceivesShadows != desc.MeshReceivesShadows)
        {
            tracked.SupportsSharedScene = desc.SupportsSharedScene;
            tracked.MeshCastsShadows = desc.MeshCastsShadows;
            tracked.MeshReceivesShadows = desc.MeshReceivesShadows;
            tracked.MeshRendererDirty = true;
        }
        tracked.IsDrawable = desc.IsDrawable;
        tracked.IsInstancedMesh = desc.IsInstancedMesh;
        if (desc.IsInstancedMesh)
        {
            if (m_SharedScene && desc.SupportsSharedScene && desc.HasBounds)
            {
                const Mathematics::Vector3 minimum(desc.BoundsMin[0], desc.BoundsMin[1], -desc.BoundsMax[2]);
                const Mathematics::Vector3 maximum(desc.BoundsMax[0], desc.BoundsMax[1], -desc.BoundsMin[2]);
                const auto meshBounds = Mathematics::BoundingBox::FromMinMax(minimum, maximum);
                if (!tracked.Instances)
                    tracked.Instances = std::make_unique<InstanceBatch>();
                readInstanceAttributes(desc.InstanceArrayIndex, *tracked.Instances, meshBounds);
            }
            else
            {
                ReleaseInstanceRows(tracked);
                tracked.Instances.reset();
            }

            if (!tracked.Instances || tracked.Instances->Bounds.IsEmpty())
            {
                ReleaseInstanceRows(tracked);
                if (tracked.HasBounds)
                    m_World->RemoveComponentImmediate<Components::LocalBounds>(tracked.Entity);
                tracked.HasBounds = false;
            }
            else
            {
                hasInstanceBatches = true;
                tracked.HasBounds = true;
                const auto& groupBounds = tracked.Instances->Bounds;
                const auto groupBox = Mathematics::BoundingBox::FromMinMax(groupBounds.min, groupBounds.max);
                const auto* currentBounds = m_World->GetComponent<Components::LocalBounds>(tracked.Entity);
                if (!currentBounds || (currentBounds->Box.center - groupBox.center).LengthSquared() > 1e-8f ||
                    (currentBounds->Box.halfExtents - groupBox.halfExtents).LengthSquared() > 1e-8f)
                {
                    Components::LocalBounds localBounds{};
                    localBounds.Box = groupBox;
                    localBounds.DynamicObject = true;
                    localBounds.CastShadows = false;
                    m_World->AddComponentImmediate(tracked.Entity, localBounds);
                }
            }
        }
        if (nodeTransformDirty)
            ++syncStats.DirtyTransformNodes;
        if (nodeMaterialDirty)
            ++syncStats.DirtyMaterialNodes;
        if (tracked.Instances)
        {
            for (const auto& range : tracked.Instances->Ranges)
            {
                syncStats.DirtyInstanceSlots += static_cast<uint32_t>(
                    std::popcount(range.DirtyMatrices | range.DirtyColors));
            }
        }
        if (!nodeTransformDirty && !nodeMaterialDirty && !desc.IsInstancedMesh)
            ++syncStats.SkippedCleanNodes;
        if (UsesNativePresentation())
            SyncTrackedNodeNativeRenderables(desc.MirrorId, tracked);
    }
    m_LastSyncStats = syncStats;

    if (hasInstanceBatches && !m_InstanceSubmission && HasCurrentRenderer())
        m_InstanceSubmission = m_RenderServices->RegisterWorldInstanceEmit([this]() { SubmitInstancedMeshes(); });
    else if (!hasInstanceBatches)
    {
        m_InstanceSubmission.Reset();
        m_InstanceScratch.reset();
    }

    // Pass 2: assign Parent & HierarchyOrder now that every mirrorId exists
    for (const MirrorNodeDesc& desc : nodes)
    {
        auto it = m_Nodes.find(desc.MirrorId);
        if (it == m_Nodes.end() || !it->second.Entity.IsValid())
            continue;
        TrackedNode& tracked = it->second;

        ECS::EntityHandle parentHandle = m_RootEntity;
        if (desc.ParentMirrorId != 0)
        {
            if (const auto pit = m_Nodes.find(desc.ParentMirrorId);
                pit != m_Nodes.end() && pit->second.Entity.IsValid() && m_World->IsValid(pit->second.Entity))
            {
                parentHandle = pit->second.Entity;
            }
        }

        const auto* existingParent = m_World->GetComponent<Components::Parent>(tracked.Entity);
        const bool parentDiff = !existingParent || existingParent->Entity != parentHandle;
        if (parentDiff || tracked.ParentMirrorId != desc.ParentMirrorId)
        {
            m_World->AddComponentImmediate(tracked.Entity, Components::Parent{parentHandle});
            tracked.ParentMirrorId = desc.ParentMirrorId;
            structureChanged = true;
        }

        const auto* existingOrder = m_World->GetComponent<Components::HierarchyOrder>(tracked.Entity);
        if (!existingOrder || existingOrder->order != desc.SiblingOrder)
            m_World->AddComponentImmediate(tracked.Entity, Components::HierarchyOrder{desc.SiblingOrder});
    }

    if (IsNativePathTracingActive())
        SyncNativePathTracingVolume();

    if (structureChanged && m_OnStructureChanged)
        m_OnStructureChanged();
}

void ThreeJsSceneMirror::SetPresentation(bool sharedScene, const NativePathTracingSyncConfig& ptConfig)
{
    const bool configChanged =
        (sharedScene != m_SharedScene) ||
        (m_NativePtConfig.PathTracingEnabled != ptConfig.PathTracingEnabled) ||
        (m_NativePtConfig.MaxBounces != ptConfig.MaxBounces) ||
        (m_NativePtConfig.SamplesPerPixel != ptConfig.SamplesPerPixel) ||
        (m_NativePtConfig.Accumulate != ptConfig.Accumulate) ||
        (m_NativePtConfig.Denoise != ptConfig.Denoise) ||
        (std::abs(m_NativePtConfig.DenoiseStrength - ptConfig.DenoiseStrength) > 1e-4f) ||
        (m_NativePtConfig.DenoiseIterations != ptConfig.DenoiseIterations) ||
        (std::abs(m_NativePtConfig.SkyIntensity - ptConfig.SkyIntensity) > 1e-4f);

    m_SharedScene = sharedScene;
    m_NativePtConfig = ptConfig;

    if (!m_World || !configChanged)
        return;

    if (!m_SharedScene)
    {
        m_InstanceSubmission.Reset();
        for (auto& [mirrorId, tracked] : m_Nodes)
        {
            ReleaseInstanceRows(tracked);
            tracked.Instances.reset();
        }
    }

    if (IsNativePathTracingActive())
        SyncNativePathTracingVolume();
    else
        DestroyNativePathTracingVolume();

    if (UsesNativePresentation())
    {
        EnsureRootEntity();
        for (auto& [mirrorId, tracked] : m_Nodes)
        {
            tracked.MeshRendererDirty = true;
            if (m_SharedScene && m_World->HasComponent<Components::Camera>(tracked.Entity))
                m_World->RemoveComponentImmediate<Components::Camera>(tracked.Entity);
            SyncTrackedNodeNativeRenderables(mirrorId, tracked);
        }
    }
    else
    {
        for (auto& [mirrorId, tracked] : m_Nodes)
        {
            (void)mirrorId;
            ClearTrackedNodeNativeRenderables(tracked);
        }
    }

    if (m_OnStructureChanged)
        m_OnStructureChanged();
}

void ThreeJsSceneMirror::SyncNativePathTracingVolume()
{
    if (!m_World || !IsNativePathTracingActive())
        return;

    if (!m_NativePtVolumeEntity.IsValid() || !m_World->IsValid(m_NativePtVolumeEntity))
    {
        m_NativePtVolumeEntity = m_World->CreateEntity();
        if (!m_NativePtVolumeEntity.IsValid())
            return;
        m_World->AddComponentImmediate(m_NativePtVolumeEntity, Components::Transform{});
        m_World->AddComponentImmediate(m_NativePtVolumeEntity,
                                       Components::Name{Components::MakeName("ThreeJs.NativePathTracingVolume")});
        m_World->AddComponentImmediate(m_NativePtVolumeEntity,
                                       Components::RuntimeOnlyEntity{.Active = true, .VisibleInHierarchy = false});
        if (m_RootEntity.IsValid() && m_World->IsValid(m_RootEntity))
            m_World->AddComponentImmediate(m_NativePtVolumeEntity, Components::Parent{m_RootEntity});
    }

    Components::PostProcessVolume vol{};
    vol.Weight = 1.0f;
    vol.Priority = 10000;
    vol.VolumeLayers = Rendering::RenderLayerMask::All();
    vol.IsGlobal = true;
    m_World->AddComponentImmediate(m_NativePtVolumeEntity, vol);

    Components::PathTracingEffect pt{};
    pt.Enabled = m_NativePtConfig.PathTracingEnabled;
    pt.MaxBounces = std::clamp(m_NativePtConfig.MaxBounces, Components::PathTracingEffect::kMaxBouncesMin,
                               Components::PathTracingEffect::kMaxBouncesMax);
    pt.SamplesPerPixel = std::clamp(m_NativePtConfig.SamplesPerPixel,
                                    Components::PathTracingEffect::kSamplesPerPixelMin,
                                    Components::PathTracingEffect::kSamplesPerPixelMax);
    pt.Accumulate = m_NativePtConfig.Accumulate;
    pt.Denoise = m_NativePtConfig.Denoise;
    pt.DenoiseStrength =
        std::clamp(m_NativePtConfig.DenoiseStrength, 0.0f, Components::PathTracingEffect::kDenoiseStrengthMax);
    pt.DenoiseIterations = std::clamp(m_NativePtConfig.DenoiseIterations,
                                      Components::PathTracingEffect::kDenoiseIterationsMin,
                                      Components::PathTracingEffect::kDenoiseIterationsMax);
    pt.SkyIntensity =
        std::clamp(m_NativePtConfig.SkyIntensity, 0.0f, Components::PathTracingEffect::kSkyIntensityMax);
    pt.AdaptiveResolution = true;
    pt.InteractiveResolutionScale = 0.65f;
    m_World->AddComponentImmediate(m_NativePtVolumeEntity, pt);
}

void ThreeJsSceneMirror::DestroyNativePathTracingVolume()
{
    if (m_World && m_NativePtVolumeEntity.IsValid() && m_World->IsValid(m_NativePtVolumeEntity))
        m_World->DestroyEntityImmediate(m_NativePtVolumeEntity);
    m_NativePtVolumeEntity = {};
}

void ThreeJsSceneMirror::SyncTrackedNodeNativeRenderables(uint32_t mirrorId, TrackedNode& tracked)
{
    if (!m_World || !tracked.Entity.IsValid() || !m_World->IsValid(tracked.Entity))
        return;

    const auto meshIt = (tracked.OutlineGeoId != 0) ? m_RegisteredMeshes.find(tracked.OutlineGeoId)
                                                    : m_RegisteredMeshes.end();
    const bool nativeMesh = (!m_SharedScene || tracked.SupportsSharedScene) &&
                            meshIt != m_RegisteredMeshes.end() && meshIt->second.GpuHandleId != 0;
    const bool instanced = m_SharedScene && nativeMesh && tracked.IsInstancedMesh;
    const bool regularMesh = nativeMesh && !tracked.IsInstancedMesh;
    if (m_SharedScene && tracked.IsDrawable && !regularMesh && !instanced && !tracked.ReportedUnsupportedDrawable)
    {
        Logger::Log::Warning("[ThreeJsScene] Shared Scene skipped '{}'. Use an opaque, untextured MeshStandardMaterial "
                             "on a static triangle mesh, or turn off Use Shared Scene.", tracked.LastName);
        tracked.ReportedUnsupportedDrawable = true;
    }
    const bool castsShadows = regularMesh && (IsNativePathTracingActive() || tracked.MeshCastsShadows);
    if (const auto* bounds = m_World->GetComponent<Components::LocalBounds>(tracked.Entity);
        bounds && bounds->CastShadows != castsShadows)
    {
        m_World->GetComponentForWrite<Components::LocalBounds>(tracked.Entity)->CastShadows = castsShadows;
    }
    if (regularMesh || instanced)
    {
        if (HasCurrentRenderer() && (!tracked.HasNativeMaterial || tracked.MaterialDocDirty))
        {
            if (tracked.NativeMaterialGuid.IsNull())
            {
                GUID::Data bytes{};
                std::memcpy(bytes.data(), &m_GuidSalt, sizeof(uint64_t));
                const uint64_t hi = 0x544A534D41540000ull ^ static_cast<uint64_t>(mirrorId);
                std::memcpy(bytes.data() + sizeof(uint64_t), &hi, sizeof(uint64_t));
                tracked.NativeMaterialGuid = GUID(bytes);
            }

            MaterialDocument doc = MaterialDocument::CreateDefaultPBR(
                tracked.LastName.empty() ? ("ThreeJsMat_" + std::to_string(mirrorId)) : tracked.LastName);
            doc.doubleSided = tracked.LastDoubleSided;
            if (tracked.HasMaterialDesc)
            {
                doc.properties["baseColor"] = std::vector<float>{
                    std::clamp(tracked.LastBaseColor[0], 0.0f, 1.0f),
                    std::clamp(tracked.LastBaseColor[1], 0.0f, 1.0f),
                    std::clamp(tracked.LastBaseColor[2], 0.0f, 1.0f),
                    std::clamp(tracked.LastBaseColor[3], 0.0f, 1.0f),
                };
                doc.properties["roughness"] = std::clamp(tracked.LastRoughness, 0.02f, 1.0f);
                doc.properties["metallic"] = std::clamp(tracked.LastMetallic, 0.0f, 1.0f);
                doc.properties["opacity"] = std::clamp(tracked.LastBaseColor[3], 0.0f, 1.0f);
                const float maxEmit = std::max({tracked.LastEmissive[0], tracked.LastEmissive[1], tracked.LastEmissive[2]});
                if (maxEmit > 1e-4f && tracked.LastEmissiveIntensity > 1e-4f)
                {
                    doc.properties["emissive"] = std::vector<float>{
                        std::max(0.0f, tracked.LastEmissive[0]),
                        std::max(0.0f, tracked.LastEmissive[1]),
                        std::max(0.0f, tracked.LastEmissive[2]),
                    };
                    doc.properties["emissionLuminance"] = std::max(0.0f, tracked.LastEmissiveIntensity) * 203.0f;
                }
                else
                {
                    doc.properties["emissionLuminance"] = 0.0f;
                }
            }
            m_RenderServices->Materials().RegisterMaterialFromDocument(tracked.NativeMaterialGuid, doc);
            tracked.HasNativeMaterial = true;
            tracked.InstanceMaterialChanged = instanced;
            tracked.MaterialDocDirty = false;
            tracked.MeshRendererDirty = true;
        }

        if (regularMesh &&
            (!tracked.HasNativeMeshRenderer || tracked.LastRegisteredMeshGpuId != meshIt->second.GpuHandleId ||
             tracked.MeshRendererDirty))
        {
            Components::MeshRenderer mr{};
            mr.meshGpuHandleId = meshIt->second.GpuHandleId;
            mr.materialAssetGuid = Components::MaterialRef{tracked.NativeMaterialGuid};
            mr.RenderLayers = Rendering::RenderLayerMask::Default();
            mr.shadowCasting = castsShadows ? Components::ShadowCasting::On : Components::ShadowCasting::Off;
            mr.receiveShadows = !m_SharedScene || tracked.MeshReceivesShadows;
            m_World->AddComponentImmediate(tracked.Entity, mr);
            tracked.HasNativeMeshRenderer = true;
            tracked.LastRegisteredMeshGpuId = meshIt->second.GpuHandleId;
            tracked.MeshRendererDirty = false;
        }
    }
    if (!regularMesh && tracked.HasNativeMeshRenderer)
    {
        if (m_World->HasComponent<Components::MeshRenderer>(tracked.Entity))
            m_World->RemoveComponentImmediate<Components::MeshRenderer>(tracked.Entity);
        tracked.HasNativeMeshRenderer = false;
        tracked.LastRegisteredMeshGpuId = 0;
    }

    if (tracked.LastLightKind != 0)
    {
        if (!tracked.HasNativeLight || tracked.LightDirty)
        {
            Components::Light light{};
            switch (tracked.LastLightKind)
            {
            case 1: light.Type = Components::LightType::Directional; break;
            case 2: light.Type = Components::LightType::Point; break;
            case 3: light.Type = Components::LightType::Spot; break;
            case 4: light.Type = Components::LightType::Ambient; break;
            default: light.Type = Components::LightType::Point; break;
            }
            light.Color[0] = std::max(0.0f, tracked.LastLightColor[0]);
            light.Color[1] = std::max(0.0f, tracked.LastLightColor[1]);
            light.Color[2] = std::max(0.0f, tracked.LastLightColor[2]);
            light.Intensity = std::max(0.0f, tracked.LastLightIntensity);
            light.Range = std::max(0.1f, tracked.LastLightRange);
            light.InnerAngle = std::clamp(tracked.LastLightInnerAngle, 0.01f, 1.56f);
            light.OuterAngle = std::clamp(std::max(tracked.LastLightInnerAngle, tracked.LastLightOuterAngle), 0.02f, 1.57f);
            light.CastsLight = true;
            light.CastsShadows = tracked.LastLightCastShadow;
            m_World->AddComponentImmediate(tracked.Entity, light);
            tracked.HasNativeLight = true;
            tracked.LightDirty = false;
        }
    }
    else if (tracked.HasNativeLight)
    {
        if (m_World->HasComponent<Components::Light>(tracked.Entity))
            m_World->RemoveComponentImmediate<Components::Light>(tracked.Entity);
        tracked.HasNativeLight = false;
    }
}

void ThreeJsSceneMirror::ClearTrackedNodeNativeRenderables(TrackedNode& tracked)
{
    ReleaseInstanceRows(tracked);
    tracked.Instances.reset();
    if (m_World && tracked.Entity.IsValid() && m_World->IsValid(tracked.Entity))
    {
        if (m_World->HasComponent<Components::MeshRenderer>(tracked.Entity))
            m_World->RemoveComponentImmediate<Components::MeshRenderer>(tracked.Entity);
        if (m_World->HasComponent<Components::Light>(tracked.Entity))
            m_World->RemoveComponentImmediate<Components::Light>(tracked.Entity);
        if (auto* lb = m_World->GetComponentForWrite<Components::LocalBounds>(tracked.Entity))
            lb->CastShadows = false;
    }
    tracked.HasNativeMeshRenderer = false;
    tracked.LastRegisteredMeshGpuId = 0;
    tracked.MeshRendererDirty = true;
    tracked.HasNativeLight = false;
    tracked.LightDirty = true;
}

bool ThreeJsSceneMirror::HasCurrentRenderer() const
{
    const auto lifetime = m_RenderServicesLifetime.lock();
    return m_RenderServices && lifetime && lifetime->load(std::memory_order_acquire) &&
           m_RenderServices->GetGPUScene() && m_RenderServices->GPUSceneGeneration() == m_RendererGeneration;
}

bool ThreeJsSceneMirror::RefreshRenderer()
{
    if (!m_RenderServices)
        return false;
    const auto lifetime = m_RenderServicesLifetime.lock();
    if (!lifetime || !lifetime->load(std::memory_order_acquire))
    {
        m_RenderServices = nullptr;
        return false;
    }

    const uint64_t generation = m_RenderServices->GPUSceneGeneration();
    if (!m_RenderServices->GetGPUScene() || generation == m_RendererGeneration)
        return false;

    m_RendererGeneration = generation;
    ++m_GeometryGeneration;
    m_RegisteredMeshes.clear();
    m_InstanceScratch.reset();
    for (auto& [mirrorId, node] : m_Nodes)
    {
        if (node.Instances)
            node.Instances->Rows.clear();
        node.HasNativeMaterial = false;
        node.MeshRendererDirty = true;
        node.OutlineGeoId = 0;
    }
    return true;
}

void ThreeJsSceneMirror::ReleaseInstanceRows(TrackedNode& node)
{
    TrimInstanceRows(node, 0);
}

void ThreeJsSceneMirror::TrimInstanceRows(TrackedNode& node, size_t count)
{
    if (!node.Instances || count >= node.Instances->Rows.size())
        return;

    if (HasCurrentRenderer())
    {
        using namespace Engine::Renderer;
        auto& scene = *m_RenderServices->GetGPUScene();
        const auto tail = std::span(node.Instances->Rows).subspan(count);
        const auto live = std::partition(tail.begin(), tail.end(), [](uint32_t slot) {
            return slot != Rendering::GPUScene::kInvalidInstanceIndex;
        });
        const std::span removed(tail.begin(), live);
        if (!removed.empty())
        {
            if (m_InstanceScratch)
                m_InstanceScratch->SubmissionsDirty = true;
            const bool castsShadows = std::ranges::any_of(removed, [&scene](uint32_t slot) {
                return (scene.GetInstances()[slot].flags & Rendering::kInstanceFlagCastsShadows) != 0;
            });
            scene.RemoveInstances(removed);
            m_RenderServices->NotifyRenderContentChanged(m_World->GetWorldId());
            if (castsShadows)
                m_RenderServices->NotifyShadowCasterContentChanged(m_World->GetWorldId(), {},
                    ShadowCasterChangeScope::DynamicUnbounded, false);
        }
    }
    node.Instances->Rows.resize(count);
}

void ThreeJsSceneMirror::SubmitInstancedMeshes()
{
    using namespace Engine::Renderer;
    using Rendering::GPUScene;

    // The session redraws its last scene after it sees a replacement renderer.
    // Its rows and mesh handles still belong to the previous table until then.
    if (!HasCurrentRenderer() || !m_World)
        return;

    auto& scene = *m_RenderServices->GetGPUScene();
    const uint64_t worldId = m_World->GetWorldId();
    if (!m_InstanceScratch)
        m_InstanceScratch = std::make_unique<InstanceSubmissionScratch>();
    auto& scratch = *m_InstanceScratch;
    auto& views = scratch.Views;
    auto& movers = scratch.Movers;
    auto& writes = scratch.Writes;
    views.clear();
    scratch.DrawBatches.clear();
    movers.clear();
    writes.clear();
    const auto layers = Rendering::RenderLayerMask::Default();
    for (const Rendering::ViewDesc& view : m_RenderServices->Views().GetViews())
        if (ViewDrawsWorld(view, worldId) && layers.Intersects(view.ActiveRenderLayerMask()))
            views.push_back(&view);

    const auto viewId = [](const Rendering::ViewDesc* view) { return view->id; };
    if (!std::ranges::equal(views, scratch.LastSubmissionViews, std::ranges::equal_to{}, viewId))
    {
        scratch.SubmissionsDirty = true;
        scratch.LastSubmissionViews.clear();
        for (const auto* view : views)
            scratch.LastSubmissionViews.push_back(view->id);
    }

    bool contentChanged = false;
    bool casterChanged = false;
    for (auto& entry : m_Nodes)
    {
        TrackedNode& node = entry.second;
        if (!node.Instances)
            continue;
        InstanceBatch& batch = *node.Instances;
        const auto* worldPose = m_World->GetComponent<Components::WorldTransform>(node.Entity);
        if (!m_SharedScene || !worldPose || !node.SupportsSharedScene || batch.Matrices.empty() ||
            !ECS::Entity(m_World, node.Entity).IsEnabledInHierarchy())
        {
            ReleaseInstanceRows(node);
            continue;
        }

        const auto mesh = m_RegisteredMeshes.find(node.OutlineGeoId);
        const auto meshHandle = mesh != m_RegisteredMeshes.end()
            ? Rendering::MeshGPUHandle{mesh->second.GpuHandleId}
            : Rendering::MeshGPUHandle{};
        const auto* meshEntry = m_RenderServices->GetMeshGPURegistry().Find(meshHandle);
        auto& materials = m_RenderServices->Materials();
        const auto* material = materials.Registry().Find(node.NativeMaterialGuid);
        if (!meshEntry || meshEntry->gpuMeshIndex == ~0u || !material ||
            material->GetGpuSceneMaterialIndex() == ~0u)
        {
            ReleaseInstanceRows(node);
            continue;
        }

        const size_t count = batch.Matrices.size();
        TrimInstanceRows(node, count);
        batch.Rows.resize(count, GPUScene::kInvalidInstanceIndex);
        const uint32_t materialIndex = material->GetGpuSceneMaterialIndex();
        const uint32_t flags = ComputeInstanceFlags(
            node.MeshCastsShadows ? Components::ShadowCasting::On : Components::ShadowCasting::Off,
            node.MeshCastsShadows, node.MeshReceivesShadows, materials.GetMaterialDepthClass(materialIndex),
            false, false, false, true, worldId);

        scratch.SubmissionsDirty |= batch.LastMeshHandle != meshHandle.id || batch.LastDrawMaterial != material;
        const bool rebuildAll = std::memcmp(worldPose, &batch.LastWorldPose, Components::kTransformPoseBytes) != 0 ||
            batch.LastMeshIndex != meshEntry->gpuMeshIndex || batch.LastMaterialIndex != materialIndex ||
            batch.LastFlags != flags || node.InstanceMaterialChanged;

        const float localBoundsRadius = batch.MeshBounds.Radius();
        for (size_t index = 0; index < count; ++index)
        {
            const auto& localMatrix = batch.Matrices[index];
            uint32_t& slot = batch.Rows[index];
            if (!localMatrix)
            {
                if (slot != GPUScene::kInvalidInstanceIndex)
                {
                    contentChanged = true;
                    casterChanged |= (scene.GetInstances()[slot].flags & Rendering::kInstanceFlagCastsShadows) != 0;
                    scene.RemoveInstance(slot);
                    slot = GPUScene::kInvalidInstanceIndex;
                    scratch.SubmissionsDirty = true;
                }
                continue;
            }

            if (slot != GPUScene::kInvalidInstanceIndex && !rebuildAll && !batch.IsDirty(index))
            {
                const auto& row = scene.GetInstances()[slot];
                const auto color = batch.IsColorDirty(index) ? batch.ColorPayload(index) : row.custom0;
                const bool colorChanged = std::memcmp(&color, &row.custom0, sizeof(color)) != 0;
                // Settle motion history even when an RGB edit shares the settling write.
                if (colorChanged || row.prevTransform != row.transform)
                {
                    auto& updated = writes.emplace_back(slot, row).Instance;
                    updated.prevTransform = updated.transform;
                    updated.custom0 = color;
                }
                if (colorChanged)
                {
                    scene.BumpInstanceContinuityStamp(slot);
                    contentChanged = true;
                }
                continue;
            }

            Components::Transform local{};
            local.Position = Mathematics::WorldPosition{(*localMatrix)[3][0], (*localMatrix)[3][1], (*localMatrix)[3][2]};
            for (int column = 0; column < 3; ++column)
                for (int row = 0; row < 3; ++row)
                    local.Basis.Data()[column * 3 + row] = (*localMatrix)[column][row];
            Components::WorldTransform world{};
            Components::ComposeWorldPose(*worldPose, local, world);
            Mathematics::Vector3Int sector;
            const auto matrix = SectorLocalMatrix(world, sector);
            const bool exists = slot != GPUScene::kInvalidInstanceIndex;
            auto previous = matrix;
            if (exists)
            {
                const auto& row = scene.GetInstances()[slot];
                Mathematics::Vector3Int previousSector;
                Rendering::UnpackSector(row.sectorPacked[0], row.sectorPacked[1],
                                        previousSector.X, previousSector.Y, previousSector.Z);
                previous = PreviousMatrixInSector(row.transform, previousSector, sector);
            }
            Rendering::GPUInstance newInstance;
            auto& instance = exists ? writes.emplace_back(slot).Instance : newInstance;
            BuildGpuInstancePayload(instance, matrix, previous, true, batch.MeshBounds.center,
                                    localBoundsRadius, meshEntry->gpuMeshIndex, materialIndex, flags,
                                    0.0f, 0u, 0u, sector.X, sector.Y, sector.Z, layers);
            instance.custom0 = batch.ColorPayload(index);
            uint32_t affectedFlags = instance.flags;
            bool changed = true;
            if (exists)
            {
                const auto& old = scene.GetInstances()[slot];
                const bool appearanceChanged = old.meshIndex != instance.meshIndex ||
                    old.materialIndex != instance.materialIndex || old.flags != instance.flags ||
                    node.InstanceMaterialChanged;
                scratch.SubmissionsDirty |= old.flags != instance.flags;
                const bool moved = previous != matrix;
                changed = appearanceChanged || moved ||
                    (old.boundingCenter - instance.boundingCenter).LengthSquared() != 0.0f ||
                    old.boundingRadius != instance.boundingRadius;
                affectedFlags |= old.flags;
                const bool colorChanged = std::memcmp(&old.custom0, &instance.custom0, sizeof(instance.custom0)) != 0;
                contentChanged |= colorChanged;
                if (appearanceChanged || colorChanged)
                    scene.BumpInstanceContinuityStamp(slot);
                if (moved)
                    movers.push_back({slot, meshHandle, 0u, RenderServices::kNoPreviousSkinPalette});
            }
            else
            {
                slot = scene.AddInstance(instance);
                if (slot == GPUScene::kInvalidInstanceIndex)
                    continue;
                scratch.SubmissionsDirty = true;
            }
            contentChanged |= changed;
            casterChanged |= changed && (affectedFlags & Rendering::kInstanceFlagCastsShadows) != 0;
        }
        scratch.DrawBatches.push_back({batch.Rows, meshHandle, material});
        batch.LastMeshHandle = meshHandle.id;
        batch.LastDrawMaterial = material;
        batch.LastWorldPose = *worldPose;
        batch.LastMeshIndex = meshEntry->gpuMeshIndex;
        batch.LastMaterialIndex = materialIndex;
        batch.LastFlags = flags;
        batch.ClearDirtyRanges();
        node.InstanceMaterialChanged = false;
    }

    scene.UpdateInstances(writes, [](size_t count, auto apply) { apply(0, count); });
    m_RenderServices->AddFrameMovers(movers);
    if (contentChanged)
        m_RenderServices->NotifyRenderContentChanged(worldId);
    // These are dynamic casters. Preserve the static layer while invalidating cached dynamic depth.
    if (casterChanged)
        m_RenderServices->NotifyShadowCasterContentChanged(worldId, {}, ShadowCasterChangeScope::DynamicUnbounded, false);
    if (scratch.SubmissionsDirty)
    {
        // Draw records carry row identity and flags. Matrix changes alone leave the set intact.
        auto& records = scratch.InstanceRecords;
        scratch.Submissions.Clear();
        for (const auto& batch : scratch.DrawBatches)
        {
            for (const uint32_t slot : batch.Rows)
            {
                if (slot == GPUScene::kInvalidInstanceIndex)
                    continue;
                records.clear();
                EmitSubmissions(records, views, batch.Mesh, batch.Material, slot,
                                scene.GetInstances()[slot].flags, layers);
                for (const auto& record : records)
                    scratch.Submissions.Append(record);
            }
        }
        scratch.SubmissionsDirty = false;
    }
    if (scratch.Submissions.Size() != 0)
        m_RenderServices->SubmitWorldSubmissions(scratch.Submissions.Records(), scratch.Submissions.Revision());
}

void ThreeJsSceneMirror::EnumeratePickableEntities(const std::function<void(ECS::EntityHandle)>& emit) const
{
    if (!m_World || !emit)
        return;
    for (const auto& [mirrorId, tracked] : m_Nodes)
    {
        (void)mirrorId;
        if (tracked.HasBounds && tracked.LastEnabled && tracked.Entity.IsValid() && m_World->IsValid(tracked.Entity))
            emit(tracked.Entity);
    }
}

bool ThreeJsSceneMirror::IsPickableEntity(ECS::EntityHandle entity) const
{
    if (!m_World || !entity.IsValid() || !m_World->IsValid(entity))
        return false;
    const auto idIt = m_EntityBitsToMirrorId.find(entity.Bits());
    if (idIt == m_EntityBitsToMirrorId.end())
        return false;
    const auto nodeIt = m_Nodes.find(idIt->second);
    return nodeIt != m_Nodes.end() && nodeIt->second.HasBounds && nodeIt->second.LastEnabled;
}

uint64_t ThreeJsSceneMirror::GetMeshGpuHandleId(ECS::EntityHandle entity) const
{
    if (!m_World || !entity.IsValid() || !m_World->IsValid(entity))
        return 0;
    const auto idIt = m_EntityBitsToMirrorId.find(entity.Bits());
    if (idIt == m_EntityBitsToMirrorId.end())
        return 0;
    const auto nodeIt = m_Nodes.find(idIt->second);
    if (nodeIt == m_Nodes.end() || nodeIt->second.IsInstancedMesh || nodeIt->second.OutlineGeoId == 0)
        return 0;
    const auto meshIt = m_RegisteredMeshes.find(nodeIt->second.OutlineGeoId);
    return (meshIt != m_RegisteredMeshes.end()) ? meshIt->second.GpuHandleId : 0;
}

size_t ThreeJsSceneMirror::OwnedEntityCount() const
{
    return m_Nodes.size() + (m_RootEntity.IsValid() ? 1u : 0u) + (m_NativePtVolumeEntity.IsValid() ? 1u : 0u);
}

} // namespace GameEngine::ThreeJsRuntime
