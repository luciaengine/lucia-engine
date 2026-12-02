#include "HeightFieldRing.h"

#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/PhysicsSystem.h>

namespace GameEngine::Physics
{
namespace
{
// A contact point this far past a border, in meters, is still on that border.
constexpr float32 kBorderDistance = 1.0e-3f;

// Passes the contacts of one body with a ringed heightfield to the next collector, except those
// past the border of the heightfield's own grid.
class RingContactCollector final : public JPH::CollideShapeCollector
{
public:
    RingContactCollector(JPH::CollideShapeCollector& next, const HeightFieldRing& ring, JPH::Mat44Arg fieldTransform)
        : JPH::CollideShapeCollector(next), m_Next(next), m_Ring(ring),
          m_ToShapeSpace(fieldTransform.InversedRotationTranslation())
    {
    }

    void Reset() override
    {
        JPH::CollideShapeCollector::Reset();
        m_Next.Reset();
    }

    void OnBody(const JPH::Body& body) override { m_Next.OnBody(body); }
    void OnBodyEnd() override { m_Next.OnBodyEnd(); }
    void SetUserData(JPH::uint64 userData) override { m_Next.SetUserData(userData); }

    void AddHit(const JPH::CollideShapeResult& contact) override
    {
        if (m_Ring.IsPastTheBorder(m_ToShapeSpace * contact.mContactPointOn2))
            return;
        m_Next.AddHit(contact);
        UpdateEarlyOutFraction(m_Next.GetEarlyOutFraction());
    }

private:
    JPH::CollideShapeCollector& m_Next;
    const HeightFieldRing& m_Ring;
    JPH::Mat44 m_ToShapeSpace;
};
} // namespace

float32 HeightFieldRing::RingedSample(std::span<const float32> samples, std::span<const float32> apron,
                                      uint32 sampleCount, uint32 x, uint32 z)
{
    const uint32 past = sampleCount + 1u;
    const bool ringX = x == 0u || x == past;
    const bool ringZ = z == 0u || z == past;
    if (!ringX && !ringZ)
        return samples[static_cast<std::size_t>(z - 1u) * sampleCount + (x - 1u)];
    if (apron.empty())
        return kHeightFieldNoCollision;
    if (ringX && ringZ)
        return apron[HeightFieldApronCornerIndex(x == past, z == past, sampleCount)];
    if (ringX)
        return apron[HeightFieldApronIndex(x == past ? HeightFieldBorder::MaxX : HeightFieldBorder::MinX, z - 1u, sampleCount)];
    return apron[HeightFieldApronIndex(z == past ? HeightFieldBorder::MaxZ : HeightFieldBorder::MinZ, x - 1u, sampleCount)];
}

HeightFieldRing::HeightFieldRing(uint32 sampleCount, JPH::Vec3Arg offset, JPH::Vec3Arg scale)
    : m_MinCorner(offset), m_MaxCorner(offset + scale * JPH::Vec3::sReplicate(static_cast<float32>(sampleCount - 1u)))
{
}

bool HeightFieldRing::IsPastTheBorder(JPH::Vec3Arg point) const
{
    return point.GetX() < m_MinCorner.GetX() - kBorderDistance || point.GetX() > m_MaxCorner.GetX() + kBorderDistance ||
           point.GetZ() < m_MinCorner.GetZ() - kBorderDistance || point.GetZ() > m_MaxCorner.GetZ() + kBorderDistance;
}

void HeightFieldRing::Collide(const JPH::Body& body, const JPH::Body& field, JPH::Mat44Arg bodyTransform,
                              JPH::Mat44Arg fieldTransform, JPH::CollideShapeSettings& ioSettings,
                              JPH::CollideShapeCollector& ioCollector, const JPH::ShapeFilter& shapeFilter) const
{
    RingContactCollector inside(ioCollector, *this, fieldTransform);
    JPH::PhysicsSystem::sDefaultSimCollideBodyVsBody(body, field, bodyTransform, fieldTransform, ioSettings, inside,
                                                    shapeFilter);
}
} // namespace GameEngine::Physics
