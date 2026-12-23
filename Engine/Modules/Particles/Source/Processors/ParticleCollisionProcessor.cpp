#include "Particles/Processors/ParticleCollisionProcessor.h"

#include "Mathematics/Vector3F64.h"
#include "Mathematics/Interpolation.h"
#include "Particles/ParticleRuntime.h"
#include "Processors/ParticleBuiltInProcessors.h"
#include "Processors/ParticleProcessorOptions.h"

#include <algorithm>
#include <array>
#include <cmath>

GE_REFLECT(GameEngine::Particles::ParticleCollisionParameters, Source, PlaneNormal, PlaneOffset, Radius, Bounce,
           Damping, KillOnContact, LayerMask);

namespace GameEngine::Particles
{
namespace
{
using Mathematics::Vector3;
using Parameters = ParticleCollisionParameters;

constexpr float kMinimumNormalLength = 1e-6f;

constexpr std::array<ParticleEnumOption, 4> kSources = {{
    {"plane", "Plane", static_cast<uint32>(ParticleCollisionSource::Plane), "particle-choice-collision"},
    {"rainSurface", "Rain Surface", static_cast<uint32>(ParticleCollisionSource::RainSurface), "particle-choice-collision"},
    {"physics", "Physics World", static_cast<uint32>(ParticleCollisionSource::Physics), "particle-choice-collision"},
    {"distanceField", "Distance Field", static_cast<uint32>(ParticleCollisionSource::DistanceField), "particle-choice-collision"},
}};

bool UsesPlane(const void* parameters)
{
    return static_cast<const Parameters*>(parameters)->Source == ParticleCollisionSource::Plane;
}

bool UsesPhysics(const void* parameters)
{
    return static_cast<const Parameters*>(parameters)->Source == ParticleCollisionSource::Physics;
}

constexpr ParticleParameterField kFields[] = {
    {.Name = "Source", .Label = "Collide With", .Tooltip = "An infinite plane, physics colliders, or exposed surfaces that catch rain", .Kind = ParticleParameterKind::Enum, .Options = kSources},
    {.Name = "PlaneNormal", .Label = "Plane Normal", .Tooltip = "World-space direction the plane faces", .Kind = ParticleParameterKind::Vector3, .ComponentLabels = kParticleVectorLabels, .Visible = UsesPlane},
    {.Name = "PlaneOffset", .Label = "Plane Offset", .Tooltip = "Distance of the plane from the world origin along its normal", .Kind = ParticleParameterKind::Float, .Visible = UsesPlane},
    {.Name = "Radius", .Label = "Radius", .Tooltip = "Contact radius as a multiple of particle size", .Kind = ParticleParameterKind::Float, .Minimum = 0.0f},
    {.Name = "Bounce", .Label = "Bounce", .Tooltip = "Fraction of the approach speed kept after contact", .Kind = ParticleParameterKind::Float, .Minimum = 0.0f, .Maximum = 1.0f},
    {.Name = "Damping", .Label = "Damping", .Tooltip = "Fraction of the velocity lost at contact; with no bounce, 1 settles the particle", .Kind = ParticleParameterKind::Float, .Minimum = 0.0f, .Maximum = 1.0f},
    {.Name = "KillOnContact", .Label = "Kill on Contact", .Tooltip = "Kill the particle at its first contact", .Kind = ParticleParameterKind::Bool},
    {.Name = "LayerMask", .Label = "Layer Mask", .Tooltip = "Physics layers the particles collide with", .Kind = ParticleParameterKind::UInt, .Visible = UsesPhysics},
};

void Validate(const ParticleValidationContext& context)
{
    const auto& parameters = *static_cast<const Parameters*>(context.Parameters);
    if (parameters.Source == ParticleCollisionSource::Plane && Mathematics::Vector3F64(parameters.PlaneNormal).Length() < kMinimumNormalLength)
        context.Error("The collision plane needs a normal");
}

std::shared_ptr<const void> Compile(const ParticleProcessorCompileInput& input)
{
    const auto& parameters = *static_cast<const Parameters*>(input.Parameters);
    if (parameters.Source != ParticleCollisionSource::Plane)
        return {};
    const Mathematics::Vector3F64 normal(parameters.PlaneNormal);
    return std::make_shared<const Vector3>(static_cast<Vector3>(normal.Normalize()));
}

void Execute(ParticleProcessorContext& context)
{
    const auto& parameters = context.Params<Parameters>();
    if (parameters.Source == ParticleCollisionSource::Physics && (!context.Collision || !context.Collision->Sweep))
        return;
    if (parameters.Source == ParticleCollisionSource::RainSurface && (!context.Collision || !context.Collision->SweepRain))
        return;
    if (parameters.Source == ParticleCollisionSource::DistanceField &&
        (!context.Collision || !context.Collision->SweepDistanceField))
        return;
    auto positions = context.Channels.Positions();
    auto velocities = context.Channels.Velocities();
    const auto previous = context.Channels.Get<Vector3>(ParticleChannel::PreviousPosition);
    const auto sizes = context.Channels.Sizes();
    auto contacts = context.Channels.Get<uint64>(ParticleChannel::Contacts);
    auto settled = context.Channels.Get<uint32>(ParticleChannel::Settled);
    const uint64 contactBit = uint64{1} << context.ProcessorOrdinal;
    const auto* planeNormal = static_cast<const Vector3*>(context.Compiled);
    const float bounce = Math::Clamp01(parameters.Bounce);
    const float keep = 1.0f - Math::Clamp01(parameters.Damping);
    const bool settles = parameters.Damping >= 1.0f && bounce <= 0.0f;
    const auto& frame = context.Emitter;
    // The plane is in world space; the particles are relative to the simulation's origin.
    const Mathematics::WorldPosition& origin = frame.SimulationOrigin;
    const float planeOffset = planeNormal
        ? static_cast<float>(
              static_cast<double>(parameters.PlaneOffset) -
              (planeNormal->x * origin.X + planeNormal->y * origin.Y + planeNormal->z * origin.Z))
        : 0.0f;
    for (const uint32 i : context.Particles)
    {
        if (settled[i])
            continue;
        const Vector3 to = frame.SimulationToWorldPoint(positions[i]);
        const float radius = std::max(0.0f, parameters.Radius) * sizes[i];
        CollisionHit hit;
        if (planeNormal)
        {
            const float distance = Vector3::Dot(to, *planeNormal) - planeOffset;
            if (!(distance <= radius))
            {
                contacts[i] &= ~contactBit;
                continue;
            }
            hit.Normal = *planeNormal;
            hit.Position = to - *planeNormal * distance;
        }
        else
        {
            const Vector3 from = frame.SimulationToWorldPoint(previous[i]);
            const bool collided = parameters.Source == ParticleCollisionSource::RainSurface
                ? context.Collision->SweepRain(context.Collision->Context, from, to, radius, hit)
                : (parameters.Source == ParticleCollisionSource::DistanceField
                       ? context.Collision->SweepDistanceField(context.Collision->Context, from, to, radius, hit)
                       : context.Collision->Sweep(context.Collision->Context, from, to, radius, parameters.LayerMask, hit));
            if (!collided)
            {
                contacts[i] &= ~contactBit;
                continue;
            }
        }
        const bool firstContact = (contacts[i] & contactBit) == 0;
        contacts[i] |= contactBit;
        if (firstContact && !context.Events->RaiseCollision(i, hit, parameters.KillOnContact))
            continue;
        if (parameters.KillOnContact)
        {
            context.Events->Kill(i, &hit);
            continue;
        }
        Vector3 velocity = frame.SimulationToWorldVector(velocities[i]) * keep;
        const float approach = Vector3::Dot(velocity, hit.Normal);
        if (approach < 0.0f)
            velocity = velocity - hit.Normal * ((1.0f + bounce) * approach);
        positions[i] = frame.WorldToSimulationPoint(hit.Position + hit.Normal * radius);
        velocities[i] = settles ? Vector3{} : frame.WorldToSimulationVector(velocity);
        if (settles)
            settled[i] = 1;
    }
}
} // namespace

ParticleProcessorDescriptor MakeCollisionProcessorDescriptor()
{
    ParticleProcessorDescriptor descriptor;
    descriptor.Id = "collision";
    descriptor.DisplayName = "Collision";
    descriptor.Description = "Bounces particles off a plane or the physics world and raises Collision events";
    descriptor.IconClass = "particle-choice-collision";
    descriptor.Category = "Forces";
    descriptor.Stages = StageBit(ParticleStage::Update);
    descriptor.DefaultStage = ParticleStage::Update;
    descriptor.Order = ParticleUpdateOrder::AfterIntegration;
    descriptor.Reads = ChannelBits(ParticleChannel::Position, ParticleChannel::PreviousPosition,
                                   ParticleChannel::Velocity, ParticleChannel::Size);
    descriptor.Writes = ChannelBits(ParticleChannel::Position, ParticleChannel::Velocity, ParticleChannel::Contacts,
                                    ParticleChannel::Settled);
    descriptor.Validate = Validate;
    descriptor.Compile = Compile;
    descriptor.Execute = Execute;
    BindParticleParameters<Parameters>(descriptor, kFields);
    return descriptor;
}

const ParticleProcessorDescriptor& ParticleCollisionProcessor()
{
    return FindBuiltInParticleProcessor("collision");
}

} // namespace GameEngine::Particles
