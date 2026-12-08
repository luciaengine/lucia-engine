#include "Engine/Weather/RainShelter.h"

#include "Components/Transform.h"
#include "Components/Weather/RainBlocker.h"
#include "ECS/ECSTemplates.h"
#include "Mathematics/Geometry.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Engine
{
bool RainShelter::Covers(const Mathematics::Vector3& point) const
{
    const Mathematics::Vector4 homogeneous(point, 1.0f);
    const Mathematics::Ray3D ray{{Rows[0].Dot(homogeneous), Rows[1].Dot(homogeneous), Rows[2].Dot(homogeneous)},
                                 {Rows[0].y, Rows[1].y, Rows[2].y}};
    const Mathematics::AABB unitBox{{-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f}};
    float enter, leave;
    return Mathematics::IntersectRayAABB(ray, unitBox, enter, leave) && leave > enter;
}

bool RainShelterField::Covers(const Mathematics::Vector3& point) const
{
    return std::any_of(Boxes, Boxes + Count, [&](const RainShelter& box) { return box.Covers(point); });
}

RainShelterField CollectRainShelters(ECS::World& world)
{
    using Mathematics::Vector3;
    RainShelterField field;
    world.Query<ECS::Read<Components::RainBlocker>, ECS::Read<Components::WorldTransform>>().Each(
        [&](const Components::RainBlocker& box, const Components::WorldTransform& transform)
        {
            if (field.Count == kMaxRainShelters || box.Width <= 0 || box.Height <= 0 || box.Depth <= 0)
                return;
            const Vector3 x = Vector3(transform.Basis[0]) * box.Width;
            const Vector3 y = Vector3(transform.Basis[1]) * box.Height;
            const Vector3 z = Vector3(transform.Basis[2]) * box.Depth;
            const Vector3 yz = Vector3::Cross(y, z);
            const float determinant = Vector3::Dot(x, yz);
            if (std::abs(determinant) < 1e-10f)
                return;
            const Vector3 position = transform.GetPosition() - Mathematics::WorldPosition{};
            auto& shelter = field.Boxes[field.Count++];
            const Vector3 normals[] = {yz, Vector3::Cross(z, x), Vector3::Cross(x, y)};
            for (int i = 0; i < 3; ++i)
            {
                const Vector3 row = normals[i] * (1.0f / determinant);
                shelter.Rows[i] = {row, -Vector3::Dot(row, position)};
            }
        });
    return field;
}
}
