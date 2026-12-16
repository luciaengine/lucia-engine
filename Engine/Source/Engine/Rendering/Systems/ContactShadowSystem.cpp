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
// Extracts axis scales from the column lengths of WorldTransform::Basis (column-major 3x3).
Mathematics::Vector3 ExtractBasisScale(const Components::WorldTransform& transform)
{
    const float* b = transform.Basis.Data();
    const float sx = std::sqrt(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]);
    const float sy = std::sqrt(b[3] * b[3] + b[4] * b[4] + b[5] * b[5]);
    const float sz = std::sqrt(b[6] * b[6] + b[7] * b[7] + b[8] * b[8]);
    return {sx > 1e-6f ? sx : 1.0f, sy > 1e-6f ? sy : 1.0f, sz > 1e-6f ? sz : 1.0f};
}

// Extracts counter-clockwise yaw around +Y from the entity's WorldTransform basis.
float ExtractYawRadians(const Components::WorldTransform& transform)
{
    const float* basis = transform.Basis.Data();
    const float fwdX = basis[6];
    const float fwdZ = basis[8];
    if (fwdX * fwdX + fwdZ * fwdZ < 1e-8f)
        return 0.0f;
    return std::atan2(fwdX, fwdZ);
}
} // namespace

ContactShadowWorldSnapshot ContactShadowSystem::ResolveWorld(ECS::World& world)
{
    ContactShadowWorldSnapshot snapshot{};
    uint64_t bestReceiverBits = UINT64_MAX;
    world.Query<ECS::Read<Components::ContactShadowReceiver>, ECS::Read<Components::WorldTransform>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle entity, const Components::ContactShadowReceiver& receiver,
                  const Components::WorldTransform& transform) {
            if (entity.Bits() >= bestReceiverBits)
                return;
            bestReceiverBits = entity.Bits();
            const Mathematics::Vector3 scale = ExtractBasisScale(transform);
            const float cx = static_cast<float>(transform.Position.X);
            const float cy = static_cast<float>(transform.Position.Y);
            const float cz = static_cast<float>(transform.Position.Z);
            const float hx = std::abs(receiver.HalfExtents.x * scale.x);
            const float hz = std::abs(receiver.HalfExtents.y * scale.z);
            snapshot.HasReceiver = true;
            snapshot.Receiver.BoundsMinXZ = {cx - hx, cz - hz};
            snapshot.Receiver.BoundsMaxXZ = {cx + hx, cz + hz};
            snapshot.Receiver.ReceiverY = cy;
            snapshot.Receiver.MaxCasterGapY = receiver.MaxCasterGapY;
            snapshot.Receiver.TexelsPerMeter = receiver.TexelsPerMeter;
            snapshot.Strength = receiver.Strength;
            snapshot.HeightTolerance = receiver.HeightTolerance;
            snapshot.EdgeFadeUV = receiver.EdgeFadeUV;
        });

    if (!snapshot.HasReceiver)
        return snapshot;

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
            const Mathematics::Vector3 scale = ExtractBasisScale(transform);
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
