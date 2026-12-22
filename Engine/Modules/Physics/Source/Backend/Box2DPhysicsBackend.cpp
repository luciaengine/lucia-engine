#include "BoxPhysicsBackend.h"
#include "Mathematics/Interpolation.h"
#include "BoxPhysicsFactory.h"
#include <box2d/box2d.h>
#include <box2d/constants.h>

namespace GameEngine::Physics
{
namespace
{
struct Box2D
{
    static constexpr auto Name = "Box2D";
    using ContactId = b2ContactId;
    static constexpr auto ContactValid = b2Contact_IsValid;
    using WorldId = b2WorldId;
    using BodyId = b2BodyId;
    using Shape = b2ShapeId;
    static constexpr auto WorldValid = b2World_IsValid;
    static constexpr auto BodyValid = b2Body_IsValid;
    static constexpr auto ShapeValid = b2Shape_IsValid;
    static constexpr auto Step = b2World_Step;
    static constexpr auto ShapeCount = b2Body_GetShapeCount;
    static constexpr auto GetShapes = b2Body_GetShapes;
    static constexpr auto EnablePreSolve = b2Shape_EnablePreSolveEvents;
    static constexpr auto GetBody = b2Shape_GetBody;
    static constexpr auto GetUserData = b2Body_GetUserData;
    static constexpr auto GetCenter = b2Body_GetWorldCenter;
    static constexpr auto SetTarget = b2Body_SetTargetTransform;
    static constexpr auto Force = b2Body_ApplyForceToCenter;
    static constexpr auto Torque = b2Body_ApplyTorque;
    static constexpr auto Impulse = b2Body_ApplyLinearImpulseToCenter;
    static constexpr auto ForceAt = b2Body_ApplyForce;
    static constexpr auto ImpulseAt = b2Body_ApplyLinearImpulse;
    static constexpr auto Bounds = b2Body_ComputeBounds;
    static constexpr auto Contacts = b2World_GetContactEvents;
    static constexpr auto Sensors = b2World_GetSensorEvents;
    static constexpr auto PointVelocity = b2Body_GetWorldPointVelocity;
    static constexpr auto DefaultWorldDef = b2DefaultWorldDef;
    static constexpr auto CreateWorld = b2CreateWorld;
    static constexpr auto DestroyWorld = b2DestroyWorld;
    static constexpr auto DefaultBodyDef = b2DefaultBodyDef;
    static constexpr auto CreateBody = b2CreateBody;
    static constexpr auto DestroyBody = b2DestroyBody;
    static constexpr auto DefaultShapeDef = b2DefaultShapeDef;
    static constexpr auto GetPosition = b2Body_GetPosition;
    static constexpr auto GetRotation = b2Body_GetRotation;
    static constexpr auto SetAwake = b2Body_SetAwake;
    static constexpr auto SetTransform = b2Body_SetTransform;
    static constexpr auto GetLinearVelocity = b2Body_GetLinearVelocity;
    static constexpr auto SetLinearVelocity = b2Body_SetLinearVelocity;
    static constexpr auto GetAngularVelocity = b2Body_GetAngularVelocity;
    static constexpr auto SetAngularVelocity = b2Body_SetAngularVelocity;

    static b2Vec2 Vector(const Vector3& v) { return {v.x, v.y}; }
    static Vector3 UnpackVector(b2Vec2 v) { return {v.x, v.y, 0}; }
    static float Angular(const Vector3& v) { return v.z; }
    static Vector3 UnpackAngular(float v) { return {0, 0, v}; }
    static b2Pos Position(const WorldPosition& p)
    {
        using Scalar = decltype(b2Pos::x);
        return {static_cast<Scalar>(p.X), static_cast<Scalar>(p.Y)};
    }
    static WorldPosition UnpackPosition(b2Pos p, [[maybe_unused]] double depth)
    {
        return {p.x, p.y, depth};
    }
    static b2Rot Rotation(const Quaternion& rotation)
    {
        const auto& q = rotation.GetGLM();
        return b2MakeRot(std::atan2(2.f * (q.w * q.z + q.x * q.y), 1.f - 2.f * (q.y * q.y + q.z * q.z)));
    }
    static Quaternion UnpackRotation(b2Rot q)
    {
        return Quaternion::FromAxisAngle({0, 0, 1}, b2Rot_GetAngle(q));
    }
    static b2BodyType Motion(MotionType type)
    {
        if (type == MotionType::Dynamic) return b2_dynamicBody;
        if (type == MotionType::Kinematic) return b2_kinematicBody;
        return b2_staticBody;
    }
    static float ContactDistance() { return B2_SPECULATIVE_DISTANCE; }
    static float SphereScale(const Vector3& scale) { return std::max({scale.x, scale.y}); }
    static bool ValidBox(const Vector3& v) { return v.x > 0 && v.y > 0; }
    static float ProjectedLength(const Vector3& v) { return b2Length(Vector(v)); }
    static WorldBox UnpackWorldBox(b2AABB bounds, double depth)
    {
        const WorldPosition center{
            (static_cast<double>(bounds.lowerBound.x) + static_cast<double>(bounds.upperBound.x)) * 0.5,
            (static_cast<double>(bounds.lowerBound.y) + static_cast<double>(bounds.upperBound.y)) * 0.5,
            depth};
        const Vector3 halfExtents{
            (bounds.upperBound.x - bounds.lowerBound.x) * 0.5f,
            (bounds.upperBound.y - bounds.lowerBound.y) * 0.5f,
            0.0f};
        return {center, halfExtents};
    }
    static bool Intersects(const WorldBox& a, const WorldBox& b)
    {
        return std::abs(a.Center.X - b.Center.X) <= static_cast<double>(a.HalfExtents.x) + b.HalfExtents.x &&
               std::abs(a.Center.Y - b.Center.Y) <= static_cast<double>(a.HalfExtents.y) + b.HalfExtents.y;
    }
    static constexpr auto SetFrictionMix = b2World_SetFrictionCallback;
    static constexpr auto SetRestitutionMix = b2World_SetRestitutionCallback;
    static void Material(b2ShapeDef& def, const BodySettings& settings)
    {
        def.material.userMaterialId = settings.materialIndex;
        def.material.friction = std::max(0.f, settings.friction);
        def.material.restitution = Math::Clamp01(settings.restitution);
    }
    static void SetMass(BodyId id, const BodySettings& settings)
    {
        auto mass = b2Body_GetMassData(id);
        if (!(mass.mass > 0))
            return;
        if (settings.mass > 0)
        {
            mass.rotationalInertia *= settings.mass / mass.mass;
            mass.mass = settings.mass;
        }
        mass.center = b2Add(mass.center, Vector(settings.centerOfMassOffset));
        b2Body_SetMassData(id, mass);
    }
    static Shape Attach(BodyId id, const b2ShapeDef& def, const BoxShapeDef& box, const Vector3& offset, const Quaternion& rotation)
    {
        const auto& h = box.halfExtents;
        auto polygon = b2MakeOffsetBox(h.x, h.y, Vector(offset), Rotation(rotation));
        return b2CreatePolygonShape(id, &def, &polygon);
    }
    static Shape Attach(BodyId id, const b2ShapeDef& def, const SphereShapeDef& shape, const Vector3& offset, const Quaternion&)
    {
        const b2Circle sphere{Vector(offset), shape.radius};
        return b2CreateCircleShape(id, &def, &sphere);
    }
    static Shape Attach(BodyId id, const b2ShapeDef& def, const CapsuleShapeDef& shape, const Vector3& offset, const Quaternion& rotation)
    {
        Vector3 axis{};
        if (shape.axis == CapsuleAxis::X) axis.x = shape.halfHeight;
        if (shape.axis == CapsuleAxis::Y) axis.y = shape.halfHeight;
        if (shape.axis == CapsuleAxis::Z) axis.z = shape.halfHeight;
        const auto extent = rotation.Rotate(axis);
        if (ProjectedLength(extent) < 0.0001f)
            return Attach(id, def, SphereShapeDef{shape.radius}, offset, rotation);
        const b2Capsule capsule{Vector(offset - extent), Vector(offset + extent), shape.radius};
        return b2CreateCapsuleShape(id, &def, &capsule);
    }
    template<class Callback>
    static void Cast(WorldId world, const RayCastQuery& query, const Vector3& translation, Callback& callback)
    {
        auto filter = b2DefaultQueryFilter();
        filter.maskBits = query.filter.layerMask;
        auto hit = [](Shape shape, b2Pos point, b2Vec2 normal, float fraction, void* context) {
            return (*static_cast<Callback*>(context))(shape, point, normal, fraction);
        };
        b2World_CastRay(world, Position(query.origin), Vector(translation), filter, hit, &callback);
    }
    template<class Callback>
    static void Overlap(WorldId world, const BoxOverlapQuery& query, Callback& callback)
    {
        auto filter = b2DefaultQueryFilter();
        filter.maskBits = query.filter.layerMask;
        const auto& h = query.halfExtents;
        auto box = b2MakeOffsetBox(h.x, h.y, {}, Rotation(query.rotation));
        auto proxy = b2MakeProxy(box.vertices, box.count, 0);
        auto hit = [](Shape shape, void* context) { return (*static_cast<Callback*>(context))(shape); };
        b2World_OverlapShape(world, Position(query.center), &proxy, filter, hit, &callback);
    }
    template<class Callback>
    static void OverlapSphere(WorldId world, const SphereOverlapQuery& query, Callback& callback)
    {
        auto filter = b2DefaultQueryFilter();
        filter.maskBits = query.filter.layerMask;
        const b2Vec2 center{0.0f, 0.0f};
        const b2ShapeProxy proxy = b2MakeProxy(&center, 1, query.radius);
        auto hit = [](Shape shape, void* context) { return (*static_cast<Callback*>(context))(shape); };
        b2World_OverlapShape(world, Position(query.center), &proxy, filter, hit, &callback);
    }
    template<class Callback>
    static void CastSphere(WorldId world, const SphereCastQuery& query, const Vector3& translation, Callback& callback)
    {
        auto filter = b2DefaultQueryFilter();
        filter.maskBits = query.filter.layerMask;
        const b2Vec2 center{0.0f, 0.0f};
        const b2ShapeProxy proxy = b2MakeProxy(&center, 1, query.radius);
        auto hit = [](Shape shape, b2Pos point, b2Vec2 normal, float fraction, void* context) {
            return (*static_cast<Callback*>(context))(shape, point, normal, fraction);
        };
        b2World_CastShape(world, Position(query.origin), &proxy, Vector(translation), filter, hit, &callback);
    }
    template<class Callback>
    static void CastCapsule(WorldId world, const CapsuleCastQuery& query, const Vector3& translation, Callback& callback)
    {
        auto filter = b2DefaultQueryFilter();
        filter.maskBits = query.filter.layerMask;
        const Vector3 extent = query.rotation.Rotate(Vector3(0.0f, query.halfHeight, 0.0f));
        const b2Vec2 points[2] = {Vector(Vector3(-extent.x, -extent.y, -extent.z)), Vector(extent)};
        const b2ShapeProxy proxy = b2MakeProxy(points, query.halfHeight > 1e-4f ? 2 : 1, query.radius);
        auto hit = [](Shape shape, b2Pos point, b2Vec2 normal, float fraction, void* context) {
            return (*static_cast<Callback*>(context))(shape, point, normal, fraction);
        };
        b2World_CastShape(world, Position(query.origin), &proxy, Vector(translation), filter, hit, &callback);
    }
    static void ReadContact(ContactId id, const auto& body, ContactEvent& event)
    {
        const auto data = b2Contact_GetData(id);
        const auto& manifold = data.manifold;
        if (!manifold.pointCount) return;
        const auto& point = manifold.points[0];
        event.point = UnpackPosition(b2OffsetPos(GetCenter(body.id), point.anchorA), body.depth);
        event.normal = UnpackVector(manifold.normal);
        event.impulse = point.normalImpulse;
    }
    template<class Backend>
    static void SetPreSolve(WorldId world, Backend* backend, bool enabled)
    {
        auto callback = [](Shape a, Shape b, b2Manifold* manifold, void* context) {
            if (!manifold->pointCount) return;
            auto point = b2OffsetPos(GetCenter(GetBody(a)), manifold->points[0].anchorA);
            if (!static_cast<Backend*>(context)->Modify(a, b, point, manifold->normal).accept)
                manifold->pointCount = 0;
        };
        auto continuous = [](Shape a, Shape b, b2Pos point, b2Vec2 normal, void* context) {
            return static_cast<Backend*>(context)->Modify(a, b, point, normal).accept;
        };
        b2World_SetPreSolveCallback(world, enabled ? +callback : nullptr, enabled ? +continuous : nullptr, backend);
    }
};
}
std::unique_ptr<IPhysicsBackend> CreateBox2DBackend()
{
    return std::make_unique<BoxPhysicsBackend<Box2D>>();
}
}
