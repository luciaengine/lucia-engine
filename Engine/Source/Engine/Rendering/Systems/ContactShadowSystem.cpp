#include "ECSModules/Rendering/Systems/ContactShadowSystem.h"

#include "Components/Rendering/ContactShadow.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/RenderServices.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Engine::Renderer
{
namespace
{
// Extracts axis scales from the column lengths of WorldTransform::Basis.
Mathematics::Vector3 ResolveContactShadowScale(const Components::WorldTransform& transform)
{
    const glm::mat3& m = transform.Basis.GetGLM();
    const float sx = glm::length(m[0]);
    const float sy = glm::length(m[1]);
    const float sz = glm::length(m[2]);
    return {sx > 1e-6f ? sx : 1.0f, sy > 1e-6f ? sy : 1.0f, sz > 1e-6f ? sz : 1.0f};
}

// Extracts counter-clockwise yaw around +Y from the entity's WorldTransform basis.
float ExtractYawRadians(const Components::WorldTransform& transform)
{
    const glm::vec3 fwd = transform.Basis.GetGLM()[2];
    if (fwd.x * fwd.x + fwd.z * fwd.z < 1e-8f)
        return 0.0f;
    return std::atan2(fwd.x, fwd.z);
}
} // namespace

ContactShadowWorldSnapshot ContactShadowSystem::ResolveWorld(ECS::World& world)
{
    ContactShadowWorldSnapshot snapshot{};
    world.Query<ECS::Read<Components::ContactShadowReceiver>, ECS::Read<Components::WorldTransform>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle entity, const Components::ContactShadowReceiver& receiver,
                  const Components::WorldTransform& transform) {
            const Mathematics::Vector3 scale = ResolveContactShadowScale(transform);
            const float cx = static_cast<float>(transform.Position.X);
            const float cy = static_cast<float>(transform.Position.Y);
            const float cz = static_cast<float>(transform.Position.Z);
            const float hx = std::abs(receiver.HalfExtents.x * scale.x);
            const float hz = std::abs(receiver.HalfExtents.y * scale.z);

            ContactShadowReceiverEntry entry{};
            entry.EntityBits = entity.Bits();
            entry.Receiver.BoundsMinXZ = {cx - hx, cz - hz};
            entry.Receiver.BoundsMaxXZ = {cx + hx, cz + hz};
            entry.Receiver.ReceiverY = cy;
            entry.Receiver.MaxCasterGapY = receiver.MaxCasterGapY;
            entry.Receiver.TexelsPerMeter = receiver.TexelsPerMeter;
            entry.Strength = receiver.Strength;
            entry.HeightTolerance = receiver.HeightTolerance;
            entry.EdgeFadeUV = receiver.EdgeFadeUV;
            snapshot.Receivers.push_back(entry);
        });

    if (snapshot.Receivers.empty())
        return snapshot;

    std::sort(snapshot.Receivers.begin(), snapshot.Receivers.end(),
              [](const ContactShadowReceiverEntry& a, const ContactShadowReceiverEntry& b) {
                  return a.EntityBits < b.EntityBits;
              });
    if (snapshot.Receivers.size() > ContactShadowFeature::kMaxReceiversPerWorld)
        snapshot.Receivers.resize(ContactShadowFeature::kMaxReceiversPerWorld);

    const auto& primary = snapshot.Receivers.front();
    snapshot.HasReceiver = true;
    snapshot.Receiver = primary.Receiver;
    snapshot.Strength = primary.Strength;
    snapshot.HeightTolerance = primary.HeightTolerance;
    snapshot.EdgeFadeUV = primary.EdgeFadeUV;

    struct OrderedFootprint
    {
        uint64_t EntityBits = 0u;
        ContactShadowFootprint Footprint{};
    };
    std::vector<OrderedFootprint> staticOrdered;
    std::vector<OrderedFootprint> dynamicOrdered;

    world.Query<ECS::Read<Components::ContactShadowCaster>, ECS::Read<Components::WorldTransform>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle entity, const Components::ContactShadowCaster& caster,
                  const Components::WorldTransform& transform) {
            const Mathematics::Vector3 scale = ResolveContactShadowScale(transform);
            ContactShadowFootprint fp{};
            fp.Center = {static_cast<float>(transform.Position.X), static_cast<float>(transform.Position.Y),
                         static_cast<float>(transform.Position.Z)};
            fp.HalfExtents = {std::abs(caster.HalfExtents.x * scale.x),
                              std::abs(caster.HalfExtents.y * scale.z)};
            fp.YawRadians = ExtractYawRadians(transform);
            fp.Height = std::abs(caster.Height * scale.y);
            fp.Opacity = caster.Opacity;
            fp.Softness = caster.Softness;
            if (caster.Dynamic)
                dynamicOrdered.push_back({entity.Bits(), fp});
            else
                staticOrdered.push_back({entity.Bits(), fp});
        });

    auto byEntity = [](const OrderedFootprint& a, const OrderedFootprint& b) {
        return a.EntityBits < b.EntityBits;
    };
    std::sort(staticOrdered.begin(), staticOrdered.end(), byEntity);
    std::sort(dynamicOrdered.begin(), dynamicOrdered.end(), byEntity);

    snapshot.StaticCasters.reserve(staticOrdered.size());
    for (const auto& entry : staticOrdered)
        snapshot.StaticCasters.push_back(entry.Footprint);
    snapshot.DynamicCasters.reserve(dynamicOrdered.size());
    for (const auto& entry : dynamicOrdered)
        snapshot.DynamicCasters.push_back(entry.Footprint);
    return snapshot;
}

void ContactShadowSystem::Update(ECS::World& world, float32)
{
    if (!m_Services)
        return;
    const auto snapshot = ResolveWorld(world);
    auto* feature = m_Services->GetFeature<ContactShadowFeature>();
    if (!feature && !snapshot.HasReceiver)
        return;
    if (!feature)
        feature = &m_Services->EnsureFeature<ContactShadowFeature>();
    feature->SyncWorld(*m_Services, world.GetWorldId(), snapshot);
}

} // namespace GameEngine::Engine::Renderer
