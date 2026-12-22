#include "BoxPhysicsBackend.h"
#include "Mathematics/Interpolation.h"
#include "BoxPhysicsFactory.h"
#include <box3d/box3d.h>
#include <box3d/constants.h>

namespace GameEngine::Physics
{
namespace
{
struct Box3D
{
    static constexpr auto Name = "Box3D";
    using ContactId = b3ContactId;
    static constexpr auto ContactValid = b3Contact_IsValid;
    using WorldId = b3WorldId;
    using BodyId = b3BodyId;
    using Shape = b3ShapeId;
    static constexpr auto WorldValid = b3World_IsValid;
    static constexpr auto BodyValid = b3Body_IsValid;
    static constexpr auto ShapeValid = b3Shape_IsValid;
    static constexpr auto Step = b3World_Step;
    static constexpr auto ShapeCount = b3Body_GetShapeCount;
    static constexpr auto GetShapes = b3Body_GetShapes;
    static constexpr auto EnablePreSolve = b3Shape_EnablePreSolveEvents;
    static constexpr auto GetBody = b3Shape_GetBody;
    static constexpr auto GetUserData = b3Body_GetUserData;
    static constexpr auto GetCenter = b3Body_GetWorldCenterOfMass;
    static constexpr auto SetTarget = b3Body_SetTargetTransform;
    static constexpr auto Force = b3Body_ApplyForceToCenter;
    static constexpr auto Torque = b3Body_ApplyTorque;
    static constexpr auto Impulse = b3Body_ApplyLinearImpulseToCenter;
    static constexpr auto ForceAt = b3Body_ApplyForce;
    static constexpr auto ImpulseAt = b3Body_ApplyLinearImpulse;
    static constexpr auto Bounds = b3Body_ComputeAABB;
    static constexpr auto Contacts = b3World_GetContactEvents;
    static constexpr auto Sensors = b3World_GetSensorEvents;
    static constexpr auto PointVelocity = b3Body_GetWorldPointVelocity;
    static constexpr auto DefaultWorldDef = b3DefaultWorldDef;
    static constexpr auto CreateWorld = b3CreateWorld;
    static constexpr auto DestroyWorld = b3DestroyWorld;
    static constexpr auto DefaultBodyDef = b3DefaultBodyDef;
    static constexpr auto CreateBody = b3CreateBody;
    static constexpr auto DestroyBody = b3DestroyBody;
    static constexpr auto DefaultShapeDef = b3DefaultShapeDef;
    static constexpr auto GetPosition = b3Body_GetPosition;
    static constexpr auto GetRotation = b3Body_GetRotation;
    static constexpr auto SetAwake = b3Body_SetAwake;
    static constexpr auto SetTransform = b3Body_SetTransform;
    static constexpr auto GetLinearVelocity = b3Body_GetLinearVelocity;
    static constexpr auto SetLinearVelocity = b3Body_SetLinearVelocity;
    static constexpr auto GetAngularVelocity = b3Body_GetAngularVelocity;
    static constexpr auto SetAngularVelocity = b3Body_SetAngularVelocity;

    static b3Vec3 Vector(const Vector3& v) { return {v.x, v.y, v.z}; }
    static Vector3 UnpackVector(b3Vec3 v) { return {v.x, v.y, v.z}; }
    static b3Vec3 Angular(const Vector3& v) { return Vector(v); }
    static Vector3 UnpackAngular(b3Vec3 v) { return UnpackVector(v); }
    static b3Pos Position(const WorldPosition& p)
    {
        using Scalar = decltype(b3Pos::x);
        return {static_cast<Scalar>(p.X), static_cast<Scalar>(p.Y), static_cast<Scalar>(p.Z)};
    }
    static WorldPosition UnpackPosition(b3Pos p, [[maybe_unused]] double depth)
    {
        return {p.x, p.y, p.z};
    }
    static b3Quat Rotation(const Quaternion& rotation)
    {
        const auto& q = rotation.GetGLM();
        return {{q.x, q.y, q.z}, q.w};
    }
    static Quaternion UnpackRotation(b3Quat q)
    {
        return {q.s, q.v.x, q.v.y, q.v.z};
    }
    static b3BodyType Motion(MotionType type)
    {
        if (type == MotionType::Dynamic) return b3_dynamicBody;
        if (type == MotionType::Kinematic) return b3_kinematicBody;
        return b3_staticBody;
    }
    static float ContactDistance() { return B3_SPECULATIVE_DISTANCE; }
    static float SphereScale(const Vector3& scale) { return std::max({scale.x, scale.y, scale.z}); }
    static bool ValidBox(const Vector3& v) { return v.x > 0 && v.y > 0 && v.z > 0; }
    static float ProjectedLength(const Vector3& v) { return b3Length(Vector(v)); }
    static WorldBox UnpackWorldBox(b3AABB bounds, [[maybe_unused]] double depth)
    {
        const WorldPosition center{
            (static_cast<double>(bounds.lowerBound.x) + static_cast<double>(bounds.upperBound.x)) * 0.5,
            (static_cast<double>(bounds.lowerBound.y) + static_cast<double>(bounds.upperBound.y)) * 0.5,
            (static_cast<double>(bounds.lowerBound.z) + static_cast<double>(bounds.upperBound.z)) * 0.5};
        const Vector3 halfExtents{
            (bounds.upperBound.x - bounds.lowerBound.x) * 0.5f,
            (bounds.upperBound.y - bounds.lowerBound.y) * 0.5f,
            (bounds.upperBound.z - bounds.lowerBound.z) * 0.5f};
        return {center, halfExtents};
    }
    static bool Intersects(const WorldBox& a, const WorldBox& b)
    {
        return std::abs(a.Center.X - b.Center.X) <= static_cast<double>(a.HalfExtents.x) + b.HalfExtents.x &&
               std::abs(a.Center.Y - b.Center.Y) <= static_cast<double>(a.HalfExtents.y) + b.HalfExtents.y &&
               std::abs(a.Center.Z - b.Center.Z) <= static_cast<double>(a.HalfExtents.z) + b.HalfExtents.z;
    }
    static constexpr auto SetFrictionMix = b3World_SetFrictionCallback;
    static constexpr auto SetRestitutionMix = b3World_SetRestitutionCallback;
    static void Material(b3ShapeDef& def, const BodySettings& settings)
    {
        def.baseMaterial.userMaterialId = settings.materialIndex;
        def.baseMaterial.friction = std::max(0.f, settings.friction);
        def.baseMaterial.restitution = Math::Clamp01(settings.restitution);
    }
    static void SetMass(BodyId id, const BodySettings& settings)
    {
        auto mass = b3Body_GetMassData(id);
        if (!(mass.mass > 0))
            return;
        if (settings.mass > 0)
        {
            mass.inertia = b3MulSM(settings.mass / mass.mass, mass.inertia);
            mass.mass = settings.mass;
        }
        mass.center = b3Add(mass.center, Vector(settings.centerOfMassOffset));
        b3Body_SetMassData(id, mass);
    }
    static Shape Attach(BodyId id, const b3ShapeDef& def, const BoxShapeDef& box, const Vector3& offset, const Quaternion& rotation)
    {
        const auto& h = box.halfExtents;
        auto hull = b3MakeTransformedBoxHull(h.x, h.y, h.z, {Vector(offset), Rotation(rotation)});
        return b3CreateHullShape(id, &def, &hull.base);
    }
    static Shape Attach(BodyId id, const b3ShapeDef& def, const SphereShapeDef& shape, const Vector3& offset, const Quaternion&)
    {
        const b3Sphere sphere{Vector(offset), shape.radius};
        return b3CreateSphereShape(id, &def, &sphere);
    }
    static Shape Attach(BodyId id, const b3ShapeDef& def, const CapsuleShapeDef& shape, const Vector3& offset, const Quaternion& rotation)
    {
        Vector3 axis{};
        if (shape.axis == CapsuleAxis::X) axis.x = shape.halfHeight;
        if (shape.axis == CapsuleAxis::Y) axis.y = shape.halfHeight;
        if (shape.axis == CapsuleAxis::Z) axis.z = shape.halfHeight;
        const auto extent = rotation.Rotate(axis);
        if (ProjectedLength(extent) < 0.0001f)
            return Attach(id, def, SphereShapeDef{shape.radius}, offset, rotation);
        const b3Capsule capsule{Vector(offset - extent), Vector(offset + extent), shape.radius};
        return b3CreateCapsuleShape(id, &def, &capsule);
    }
    template<class Callback>
    static void Cast(WorldId world, const RayCastQuery& query, const Vector3& translation, Callback& callback)
    {
        auto filter = b3DefaultQueryFilter();
        filter.maskBits = query.filter.layerMask;
        auto hit = [](Shape shape, b3Pos point, b3Vec3 normal, float fraction, uint64_t, int, int, void* context) {
            return (*static_cast<Callback*>(context))(shape, point, normal, fraction);
        };
        b3World_CastRay(world, Position(query.origin), Vector(translation), filter, hit, &callback);
    }
    template<class Callback>
    static void Overlap(WorldId world, const BoxOverlapQuery& query, Callback& callback)
    {
        auto filter = b3DefaultQueryFilter();
        filter.maskBits = query.filter.layerMask;
        const auto& h = query.halfExtents;
        b3BoxHull hull = b3MakeTransformedBoxHull(h.x, h.y, h.z, {{}, Rotation(query.rotation)});
        b3ShapeProxy proxy{hull.boxPoints, 8, 0};
        auto hit = [](Shape shape, void* context) { return (*static_cast<Callback*>(context))(shape); };
        b3World_OverlapShape(world, Position(query.center), &proxy, filter, hit, &callback);
    }
    template<class Callback>
    static void OverlapSphere(WorldId world, const SphereOverlapQuery& query, Callback& callback)
    {
        auto filter = b3DefaultQueryFilter();
        filter.maskBits = query.filter.layerMask;
        const b3Vec3 center{0.0f, 0.0f, 0.0f};
        const b3ShapeProxy proxy{&center, 1, query.radius};
        auto hit = [](Shape shape, void* context) { return (*static_cast<Callback*>(context))(shape); };
        b3World_OverlapShape(world, Position(query.center), &proxy, filter, hit, &callback);
    }
    template<class Callback>
    static void CastSphere(WorldId world, const SphereCastQuery& query, const Vector3& translation, Callback& callback)
    {
        auto filter = b3DefaultQueryFilter();
        filter.maskBits = query.filter.layerMask;
        const b3Vec3 center{0.0f, 0.0f, 0.0f};
        const b3ShapeProxy proxy{&center, 1, query.radius};
        auto hit = [](Shape shape, b3Pos point, b3Vec3 normal, float fraction, uint64_t, int, int, void* context) {
            return (*static_cast<Callback*>(context))(shape, point, normal, fraction);
        };
        b3World_CastShape(world, Position(query.origin), &proxy, Vector(translation), filter, hit, &callback);
    }
    template<class Callback>
    static void CastCapsule(WorldId world, const CapsuleCastQuery& query, const Vector3& translation, Callback& callback)
    {
        auto filter = b3DefaultQueryFilter();
        filter.maskBits = query.filter.layerMask;
        const Vector3 extent = query.rotation.Rotate(Vector3(0.0f, query.halfHeight, 0.0f));
        const b3Vec3 points[2] = {Vector(Vector3(-extent.x, -extent.y, -extent.z)), Vector(extent)};
        const b3ShapeProxy proxy{points, query.halfHeight > 1e-4f ? 2 : 1, query.radius};
        auto hit = [](Shape shape, b3Pos point, b3Vec3 normal, float fraction, uint64_t, int, int, void* context) {
            return (*static_cast<Callback*>(context))(shape, point, normal, fraction);
        };
        b3World_CastShape(world, Position(query.origin), &proxy, Vector(translation), filter, hit, &callback);
    }
    static void ReadContact(ContactId id, const auto& body, ContactEvent& event)
    {
        const auto data = b3Contact_GetData(id);
        if (data.manifoldCount == 0) return;
        const auto& manifold = data.manifolds[0];
        if (!manifold.pointCount) return;
        const auto& point = manifold.points[0];
        event.point = UnpackPosition(b3OffsetPos(GetCenter(body.id), point.anchorA), body.depth);
        event.normal = UnpackVector(manifold.normal);
        event.impulse = point.normalImpulse;
    }
    template<class Backend>
    static void SetPreSolve(WorldId world, Backend* backend, bool enabled)
    {
        auto callback = [](Shape a, Shape b, b3Pos point, b3Vec3 normal, void* context) {
            return static_cast<Backend*>(context)->Modify(a, b, point, normal).accept;
        };
        b3World_SetPreSolveCallback(world, enabled ? +callback : nullptr, backend);
    }
};
}
std::unique_ptr<IPhysicsBackend> CreateBox3DBackend()
{
    return std::make_unique<BoxPhysicsBackend<Box3D>>();
}
}
