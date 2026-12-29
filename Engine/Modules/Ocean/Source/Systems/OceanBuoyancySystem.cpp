#include "Ocean/Systems/OceanBuoyancySystem.h"
#include "Ocean/LakeRenderFeature.h"
#include "Ocean/ShallowWaterRenderFeature.h"
#include "Ocean/OceanCollisionProvider.h"
#include "Ocean/OceanRenderFeature.h"

#include "Components/Rendering/Ocean.h"
#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/PhysicsWorldService.h"

#include "ECS/ECS.h"
#include "ECS/Components.h"
#include "ECS/Query.h"

#include <algorithm>

namespace GameEngine::Ocean
{

namespace
{
constexpr uint32 kDefaultProbeCount = 4u;
constexpr uint32 kMaxProbes = Components::OceanBuoyancyProbeCapacity;
// The share of the lift and drag that one corner probe carries.
constexpr float32 kDefaultProbeShare = 1.0f / kDefaultProbeCount;
// Four probes at the corners of a square footprint around the body origin, in units of ProbeRadius.
const Mathematics::Vector2 kProbeCorners[kDefaultProbeCount] = {
    {1.0f, 1.0f}, {1.0f, -1.0f}, {-1.0f, 1.0f}, {-1.0f, -1.0f}};
} // namespace

OceanBuoyancySystem::OceanBuoyancySystem(Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
{
}

bool OceanBuoyancySystem::HasScheduledWork(ECS::World& world)
{
    if (!m_Queries.Empty())
        return true;
    return world.Query<ECS::Read<Components::OceanBuoyancy>>().Count() != 0u;
}

void OceanBuoyancySystem::Update(ECS::World& world, float32 /*deltaTime*/)
{
    ++m_Step;
    if (!m_RenderServices)
        return;
    auto* oceanFeature = m_RenderServices->GetFeature<OceanRenderFeature>();
    auto* lakeFeature = m_RenderServices->GetFeature<LakeRenderFeature>();
    auto* shallowFeature = m_RenderServices->GetFeature<ShallowWaterRenderFeature>();
    const bool hasOcean = oceanFeature && oceanFeature->HasOcean();
    const bool hasLakes = lakeFeature && lakeFeature->HasLakesInWorld(world.GetWorldId());
    const bool hasShallow = shallowFeature && shallowFeature->HasShallowWatersInWorld(world.GetWorldId());
    if (!hasOcean && !hasLakes && !hasShallow)
        return;
    auto* physics = PhysicsECS::PhysicsWorldService::TryGet();
    if (!physics)
        return;
    IOceanCollisionProvider* collision = hasOcean ? &oceanFeature->GetCollisionProvider() : nullptr;

    world.Query<ECS::Read<Components::OceanBuoyancy>, ECS::Read<Components::PhysicsBody>>().Each(
        [&](ECS::EntityHandle entity, const Components::OceanBuoyancy& buoyancy, const Components::PhysicsBody& body)
        {
            ApplyBuoyancy(entity, buoyancy, body, hasOcean ? oceanFeature : nullptr, collision,
                          hasLakes ? lakeFeature : nullptr, hasShallow ? shallowFeature : nullptr,
                          world.GetWorldId(), *physics);
        });
    if (collision)
        CancelUnseenQueries(*collision);
}

void OceanBuoyancySystem::CancelUnseenQueries(IOceanCollisionProvider& collision)
{
    m_Queries.EraseIf(
        [this, &collision](ECS::EntityHandle /*entity*/, const QueryState& state)
        {
            if (state.LastSeenStep == m_Step)
                return false;
            if (state.Handle != 0u)
                collision.Cancel(state.Handle);
            return true;
        });
}

void OceanBuoyancySystem::ApplyBuoyancy(ECS::EntityHandle entity, const Components::OceanBuoyancy& buoyancy,
                                        const Components::PhysicsBody& body, OceanRenderFeature* feature,
                                        IOceanCollisionProvider* collision, LakeRenderFeature* lakeFeature,
                                        ShallowWaterRenderFeature* shallowFeature,
                                        uint64 worldId, Physics::PhysicsWorld& physics)
{
    if (!body.body.IsValid())
        return;

    const Physics::Transform pose = physics.GetBodyTransform(body.body);
    const Mathematics::Vector3 axisX = pose.rotation.Rotate(Mathematics::Vector3(1.0f, 0.0f, 0.0f));
    const Mathematics::Vector3 axisY = pose.rotation.Rotate(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Vector3 axisZ = pose.rotation.Rotate(Mathematics::Vector3(0.0f, 0.0f, 1.0f));
    const float32 probeRadius = buoyancy.ProbeRadius;

    Mathematics::WorldPosition probes[kMaxProbes]{};
    float32 weights[kMaxProbes]{};
    uint32 probeCount = 0u;
    float32 spatialLength = std::max(probeRadius * 0.5f, 0.0f);
    const bool alignNormalMode = buoyancy.Mode == Components::OceanBuoyancyMode::AlignNormal;

    if (alignNormalMode)
    {
        probeCount = 1u;
        probes[0] = pose.position;
        weights[0] = 1.0f;
        spatialLength = std::max(probeRadius * 2.0f, 0.0f);
    }
    else if (buoyancy.Mode == Components::OceanBuoyancyMode::CustomProbes && buoyancy.ProbeCount > 0u)
    {
        probeCount = std::min(buoyancy.ProbeCount, kMaxProbes);
        float32 weightSum = 0.0f;
        float32 maxSpan = 0.0f;
        for (uint32 i = 0u; i < probeCount; ++i)
        {
            const float32 ox = buoyancy.ProbeOffsetX[i];
            const float32 oy = buoyancy.ProbeOffsetY[i];
            const float32 oz = buoyancy.ProbeOffsetZ[i];
            const Mathematics::Vector3 offset = axisX * ox + axisY * oy + axisZ * oz;
            probes[i] = pose.position + offset;
            const float32 w = std::max(buoyancy.ProbeWeight[i], 0.0f);
            weights[i] = w;
            weightSum += w;
            maxSpan = std::max(maxSpan, std::hypot(ox, oz));
        }
        if (weightSum > 0.0f)
        {
            const float32 invWeightSum = 1.0f / weightSum;
            for (uint32 i = 0u; i < probeCount; ++i)
                weights[i] *= invWeightSum;
        }
        else
        {
            const float32 uniformWeight = 1.0f / static_cast<float32>(probeCount);
            for (uint32 i = 0u; i < probeCount; ++i)
                weights[i] = uniformWeight;
        }
        spatialLength = std::max(maxSpan * 0.5f, probeRadius * 0.5f);
    }
    else
    {
        probeCount = kDefaultProbeCount;
        for (uint32 i = 0u; i < kDefaultProbeCount; ++i)
        {
            const Mathematics::Vector3 offset =
                axisX * (kProbeCorners[i].x * probeRadius) + axisZ * (kProbeCorners[i].y * probeRadius);
            probes[i] = pose.position + offset;
            weights[i] = kDefaultProbeShare;
        }
    }

    OceanSurfaceSample water[kMaxProbes]{};
    OceanCurrentSample current[kMaxProbes]{};
    if (feature && collision)
    {
        QueryState& queryState = m_Queries.GetOrInsert(entity);
        queryState.LastSeenStep = m_Step;
        uint32 resultCount = 0u;
        const bool haveProviderResult = queryState.Handle != 0u &&
                                        collision->CopyResults(queryState.Handle, water, current, probeCount,
                                                               &resultCount) &&
                                        resultCount == probeCount;
        if (!haveProviderResult)
        {
            feature->SampleSurfaces(probes, probeCount, water);
            for (uint32 i = 0u; i < probeCount; ++i)
                current[i] = feature->SampleFlow(probes[i]);
        }

        OceanCollisionQueryDesc query{};
        query.Owner = entity.Bits() + 1u;
        query.MinimumSpatialLength = spatialLength;
        query.Points = probes;
        query.Count = probeCount;
        query.Fields = OceanQueryField::All;
        queryState.Handle = collision->Submit(query);
    }

    if (lakeFeature)
    {
        for (uint32 i = 0u; i < probeCount; ++i)
        {
            LakeSurfaceSample lakeSample{};
            if (lakeFeature->SampleSurface(worldId, probes[i], lakeSample) &&
                (!water[i].Valid || lakeSample.Height >= water[i].Height))
            {
                water[i].Valid = true;
                water[i].Height = lakeSample.Height;
                water[i].NormalWS = lakeSample.Normal;
                water[i].VelocityWS = lakeSample.VelocityWS;
                current[i] = {};
            }
        }
    }

    if (shallowFeature)
    {
        for (uint32 i = 0u; i < probeCount; ++i)
        {
            LakeSurfaceSample shallowSample{};
            if (shallowFeature->SampleSurface(worldId, probes[i], shallowSample) &&
                (!water[i].Valid || shallowSample.Height >= water[i].Height))
            {
                water[i].Valid = true;
                water[i].Height = shallowSample.Height;
                water[i].NormalWS = shallowSample.Normal;
                water[i].VelocityWS = shallowSample.VelocityWS;
                current[i] = {};
            }
        }
    }

    float32 submergedWeight = 0.0f;
    Mathematics::Vector3 waterVelocity{};
    Mathematics::Vector3 weightedNormal{};
    for (uint32 i = 0u; i < probeCount; ++i)
    {
        if (!water[i].Valid || weights[i] <= 0.0f)
            continue;
        const float32 probeBelowWater = static_cast<float32>(static_cast<float64>(water[i].Height) - probes[i].Y);
        // The submergence is measured at the draft depth (the underside), so the body floats above the
        // water line. A cap at twice the draft (fully under water) limits the lift when the body plunges.
        float32 submergence = probeBelowWater + buoyancy.Draft + buoyancy.WaterLineOffset;
        submergence = std::min(submergence, 2.0f * buoyancy.Draft);
        if (submergence > 0.0f)
        {
            const float32 w = weights[i];
            submergedWeight += w;
            waterVelocity[0] += (water[i].VelocityWS[0] + current[i].FlowX) * w;
            waterVelocity[1] += water[i].VelocityWS[1] * w;
            waterVelocity[2] += (water[i].VelocityWS[2] + current[i].FlowZ) * w;
            weightedNormal[0] += water[i].NormalWS[0] * w;
            weightedNormal[1] += water[i].NormalWS[1] * w;
            weightedNormal[2] += water[i].NormalWS[2] * w;
            const float32 liftForce = body.mass * buoyancy.BuoyancyStrength * submergence * w;
            if (alignNormalMode)
                physics.AddForce(body.body, Physics::Vector3(0.0f, liftForce, 0.0f));
            else
                physics.AddForceAtPosition(body.body, Physics::Vector3(0.0f, liftForce, 0.0f), probes[i]);
        }
    }

    if (submergedWeight <= 0.0f)
        return;

    const float32 inverseSubmergedWeight = 1.0f / submergedWeight;
    const Physics::Vector3 linearVelocity = physics.GetLinearVelocity(body.body);
    const Physics::Vector3 angularVelocity = physics.GetAngularVelocity(body.body);
    const Mathematics::Vector3 relVel(linearVelocity.x - waterVelocity[0] * inverseSubmergedWeight,
                                      linearVelocity.y - waterVelocity[1] * inverseSubmergedWeight,
                                      linearVelocity.z - waterVelocity[2] * inverseSubmergedWeight);
    if (buoyancy.UseAnisotropicDrag)
    {
        const float32 vRight = Mathematics::Vector3::Dot(relVel, axisX);
        const float32 vUp = Mathematics::Vector3::Dot(relVel, axisY);
        const float32 vForward = Mathematics::Vector3::Dot(relVel, axisZ);
        const float32 dragScale = body.mass * submergedWeight;
        const Mathematics::Vector3 dragForce =
            axisX * (-dragScale * std::max(buoyancy.DragInWaterRight, 0.0f) * vRight) +
            axisY * (-dragScale * std::max(buoyancy.DragInWaterUp, 0.0f) * vUp) +
            axisZ * (-dragScale * std::max(buoyancy.DragInWaterForward, 0.0f) * vForward);
        physics.AddForce(body.body, Physics::Vector3(dragForce.x, dragForce.y, dragForce.z));
    }
    else
    {
        const float32 linearDrag = body.mass * buoyancy.LinearDrag * submergedWeight;
        physics.AddForce(body.body,
                         Physics::Vector3(-linearDrag * relVel.x, -linearDrag * relVel.y, -linearDrag * relVel.z));
    }

    const float32 angularDrag = body.mass * buoyancy.AngularDrag * submergedWeight;
    physics.AddTorque(body.body, angularVelocity * -angularDrag);

    if (alignNormalMode && buoyancy.NormalAlignStrength > 0.0f)
    {
        const Mathematics::Vector3 targetNormal =
            weightedNormal.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
        const Mathematics::Vector3 alignAxis = Mathematics::Vector3::Cross(axisY, targetNormal);
        const float32 alignScale = body.mass * buoyancy.NormalAlignStrength * submergedWeight;
        physics.AddTorque(body.body, Physics::Vector3(alignAxis.x * alignScale, alignAxis.y * alignScale,
                                                      alignAxis.z * alignScale));
    }
}

} // namespace GameEngine::Ocean
