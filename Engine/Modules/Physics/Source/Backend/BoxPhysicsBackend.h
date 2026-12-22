#pragma once

#include "Physics/Backend/IPhysicsBackend.h"
#include "GenerationalVector/GenerationalVector.h"
#include "Logger/Logger.h"

namespace GameEngine::Physics
{
/// Owns one native world. Native adapters supply the planar or spatial geometry.
template<class Native>
class BoxPhysicsBackend final : public IPhysicsBackend
{
    using Shape = typename Native::Shape;
    using BodyId = typename Native::BodyId;
    struct Part
    {
        std::variant<BoxShapeDef, SphereShapeDef, CapsuleShapeDef> geometry;
        Vector3 offset{};
        Quaternion rotation = Quaternion::Identity();
    };
    using Parts = std::vector<Part>;
    struct Body
    {
        BodyId id{};
        ContactBody contact{};
        double depth{};
        bool sensor{};
        bool dynamic{};
    };

    typename Native::WorldId m_World{};
    LayerCollisionMatrix m_Layers;
    GenerationalVector::GenerationalVector<Parts> m_Shapes;
    GenerationalVector::GenerationalVector<std::unique_ptr<Body>> m_Bodies;
    bool m_EventsPending = false;
    bool m_WarnedController = false;
    std::array<bool, std::variant_size_v<ShapeDefinition>> m_WarnedCollider{};
    struct ActiveContact
    {
        typename Native::ContactId id{};
        ContactEvent event{};
    };
    FastHashMap<uint64, ActiveContact> m_Contacts;
    ContactCallback m_Contact;
    TriggerCallback m_Trigger;

    Body* Find(BodyHandle handle) const
    {
        const auto* body = m_Bodies.Get(handle);
        return body ? body->get() : nullptr;
    }
    static Body* Owner(Shape shape)
    {
        if (!Native::ShapeValid(shape))
            return nullptr;
        return static_cast<Body*>(Native::GetUserData(Native::GetBody(shape)));
    }

public:
    ~BoxPhysicsBackend() override { Shutdown(); }
    bool Initialize(const PhysicsWorldSettings& settings,
                    [[maybe_unused]] JobSystem::WorkStealingThreadPool* pool) override
    {
        m_Layers = settings.layerCollisionMatrix;
        auto def = Native::DefaultWorldDef();
        def.gravity = Native::Vector(settings.gravity);
        m_World = Native::CreateWorld(&def);
        if (!Native::WorldValid(m_World))
            return false;
        Logger::Log::Info("[Physics] {} backend initialized", Native::Name);
        return true;
    }
    void Shutdown() override
    {
        if (Native::WorldValid(m_World))
            Native::DestroyWorld(m_World);
        m_World = {};
    }
    void Step(float32 dt, int32 steps) override
    {
        if (dt > 0)
        {
            Native::Step(m_World, dt, std::max(steps, 1));
            m_EventsPending = true;
        }
    }
    void OptimizeBroadphase() override {}

    ShapeHandle CreateShape(const ShapeDefinition& def, const Vector3& scale) override
    {
        Parts parts;
        if (const auto* box = std::get_if<BoxShapeDef>(&def))
        {
            const auto scaled = box->Scaled(scale);
            if (!Native::ValidBox(scaled.halfExtents))
                return {};
            parts.push_back({scaled});
        }
        else if (const auto* sphere = std::get_if<SphereShapeDef>(&def))
        {
            const SphereShapeDef scaled{sphere->radius * Native::SphereScale(scale)};
            if (!(scaled.radius > 0))
                return {};
            parts.push_back({scaled});
        }
        else if (const auto* capsule = std::get_if<CapsuleShapeDef>(&def))
        {
            const auto scaled = capsule->Scaled(scale);
            if (!(scaled.radius > 0 && scaled.halfHeight >= 0))
                return {};
            parts.push_back({scaled});
        }
        else if (const auto* plane = std::get_if<PlaneShapeDef>(&def))
        {
            const Vector3 projected = Native::UnpackVector(Native::Vector(plane->normal));
            const float length = projected.Length();
            if (!(length > 0 && plane->halfExtent > 0))
                return {};
            const Vector3 normal = projected * (1.f / length);
            const auto rotation = Quaternion(glm::quat(glm::vec3(0, 1, 0), glm::vec3(normal.x, normal.y, normal.z)));
            const float extent = plane->halfExtent;
            parts.push_back({BoxShapeDef{{extent, extent, extent}}, normal * (-plane->d / length - extent), rotation});
        }
        else if (const auto* compound = std::get_if<CompoundShapeDef>(&def))
        {
            for (const auto& child : compound->children)
            {
                const auto* source = m_Shapes.Get(child.shape);
                if (!source)
                    return {};
                for (auto part : *source)
                {
                    part.offset = child.position + child.rotation.Rotate(part.offset);
                    part.rotation = child.rotation * part.rotation;
                    parts.push_back(std::move(part));
                }
            }
        }
        else
        {
            if (!std::exchange(m_WarnedCollider[def.index()], true))
                Logger::Log::Warning("[Physics] Collider type {} requires the Jolt backend", def.index());
            return {};
        }
        return parts.empty() ? ShapeHandle{} : m_Shapes.Create(std::move(parts));
    }
    void DestroyShape(ShapeHandle h) override { if (m_Shapes.IsValid(h)) m_Shapes.Destroy(h); }
    bool IsShapeValid(ShapeHandle h) const override { return m_Shapes.IsValid(h); }
    HeightFieldShapeBuilder GetHeightFieldShapeBuilder() const override
    {
        return [](const HeightFieldShapeDef&) -> std::shared_ptr<const PreparedHeightFieldShape> { return {}; };
    }
    bool UpdateHeightFieldRegion(BodyHandle, ShapeHandle, const float32*, uint32, uint32, uint32, uint32, uint32,
                                 std::span<const float32>) override { return false; }
    float32 GetContactDistance() const override { return Native::ContactDistance(); }
    BodyHandle CreateBody(const BodySettings& settings) override
    {
        const auto* parts = m_Shapes.Get(settings.shape);
        if (!parts || settings.layer >= kMaxCollisionLayers)
            return {};
        auto body = std::make_unique<Body>();
        auto def = Native::DefaultBodyDef();
        def.type = Native::Motion(settings.motionType);
        def.position = Native::Position(settings.position);
        def.rotation = Native::Rotation(settings.rotation);
        def.linearVelocity = Native::Vector(settings.linearVelocity);
        def.angularVelocity = Native::Angular(settings.angularVelocity);
        def.gravityScale = settings.gravityScale;
        def.linearDamping = std::max(0.f, settings.linearDamping);
        def.angularDamping = std::max(0.f, settings.angularDamping);
        def.enableSleep = settings.allowSleep;
        def.isAwake = settings.startAwake;
        def.isBullet = settings.continuousCollision;
        def.userData = body.get();
        body->id = Native::CreateBody(m_World, &def);
        if (!Native::BodyValid(body->id))
            return {};
        body->depth = settings.position.Z;
        body->sensor = settings.isSensor;
        body->dynamic = settings.motionType == MotionType::Dynamic;
        auto shape = Native::DefaultShapeDef();
        // Jolt's automatic mass uses 1000 kg/m³. The planar solver assumes one meter of depth.
        constexpr float kDefaultDensity = 1000.f;
        if (body->dynamic && settings.mass <= 0)
            shape.density = kDefaultDensity;
        Native::Material(shape, settings);
        shape.enablePreSolveEvents = m_Modify != nullptr;
        shape.isSensor = settings.isSensor;
        shape.enableContactEvents = true;
        shape.enableSensorEvents = true;
        // The filter bits are 64-bit; a 32-bit shift would warn under C4334.
        shape.filter.categoryBits = uint64_t{1} << settings.layer;
        shape.filter.maskBits = m_Layers.mask[settings.layer];
        for (const auto& part : *parts)
        {
            const auto id = std::visit([&body, &shape, &part](const auto& geometry) {
                return Native::Attach(body->id, shape, geometry, part.offset, part.rotation);
            }, part.geometry);
            if (!Native::ShapeValid(id))
            {
                Native::DestroyBody(body->id);
                return {};
            }
        }
        if (body->dynamic)
            Native::SetMass(body->id, settings);
        auto handle = m_Bodies.Create(std::move(body));
        Find(handle)->contact = {handle, settings.userData, settings.contactFlags, settings.materialIndex,
                                 settings.friction, settings.restitution};
        return handle;
    }
    void DestroyBody(BodyHandle h) override
    {
        if (auto* b = Find(h))
        {
            Native::DestroyBody(b->id);
            m_Bodies.Destroy(h);
        }
    }
    bool IsBodyValid(BodyHandle h) const override { return Find(h) != nullptr; }
    Transform GetBodyTransform(BodyHandle h) const override
    {
        if (auto* b = Find(h))
            return {Native::UnpackPosition(Native::GetPosition(b->id), b->depth), Native::UnpackRotation(Native::GetRotation(b->id))};
        return {};
    }
    WorldPosition GetCenterOfMassPosition(BodyHandle h) const override
    {
        if (auto* b = Find(h))
            return Native::UnpackPosition(Native::GetCenter(b->id), b->depth);
        return {};
    }
    void SetBodyTransform(BodyHandle h, const Transform& t, ActivationMode activation) override
    {
        if (auto* b = Find(h))
        {
            Native::SetTransform(b->id, Native::Position(t.position), Native::Rotation(t.rotation));
            b->depth = t.position.Z;
            if (activation == ActivationMode::Activate)
                Native::SetAwake(b->id, true);
        }
    }
    void MoveKinematic(BodyHandle h, const Transform& t, float32 dt) override
    {
        if (auto* b = Find(h); b && dt > 0)
        {
            Native::SetTarget(b->id, {Native::Position(t.position), Native::Rotation(t.rotation)}, dt, true);
            b->depth = t.position.Z;
        }
    }

    Vector3 GetLinearVelocity(BodyHandle handle) const override
    {
        if (auto* body = Find(handle))
            return Native::UnpackVector(Native::GetLinearVelocity(body->id));
        return {};
    }
    void SetLinearVelocity(BodyHandle handle, const Vector3& value) override
    {
        if (auto* body = Find(handle))
            Native::SetLinearVelocity(body->id, Native::Vector(value));
    }
    void GetLinearVelocities(std::span<const BodyHandle> bodies, std::span<Vector3> outVelocities) const override
    {
        for (size_t i = 0; i < bodies.size() && i < outVelocities.size(); ++i)
            outVelocities[i] = GetLinearVelocity(bodies[i]);
    }

    Vector3 GetAngularVelocity(BodyHandle handle) const override
    {
        if (auto* body = Find(handle))
            return Native::UnpackAngular(Native::GetAngularVelocity(body->id));
        return {};
    }
    void SetAngularVelocity(BodyHandle handle, const Vector3& value) override
    {
        if (auto* body = Find(handle))
            Native::SetAngularVelocity(body->id, Native::Angular(value));
    }

    void AddForce(BodyHandle handle, const Vector3& value) override
    {
        if (auto* body = Find(handle))
            Native::Force(body->id, Native::Vector(value), true);
    }

    void AddTorque(BodyHandle handle, const Vector3& value) override
    {
        if (auto* body = Find(handle))
            Native::Torque(body->id, Native::Angular(value), true);
    }

    void AddImpulse(BodyHandle handle, const Vector3& value) override
    {
        if (auto* body = Find(handle))
            Native::Impulse(body->id, Native::Vector(value), true);
    }

    void AddForceAtPosition(BodyHandle handle, const Vector3& value, const WorldPosition& point) override
    {
        if (auto* body = Find(handle))
            Native::ForceAt(body->id, Native::Vector(value), Native::Position(point), true);
    }

    void AddImpulseAtPosition(BodyHandle handle, const Vector3& value, const WorldPosition& point) override
    {
        if (auto* body = Find(handle))
            Native::ImpulseAt(body->id, Native::Vector(value), Native::Position(point), true);
    }
    void GetDynamicBodiesInAABB(const WorldBox& box, std::vector<BodyBounds>& out) const override
    {
        out.clear();
        m_Bodies.ForEach([&box, &out](BodyHandle handle, const std::unique_ptr<Body>& body) {
            if (!body->dynamic)
                return;
            const WorldBox bounds = Native::UnpackWorldBox(Native::Bounds(body->id), body->depth);
            if (Native::Intersects(bounds, box))
                out.push_back({handle, bounds});
        });
    }
    void ActivateBodiesInAABB(const WorldBox& box) override
    {
        std::vector<BodyBounds> bodies;
        GetDynamicBodiesInAABB(box, bodies);
        for (const auto& entry : bodies)
            Native::SetAwake(Find(entry.body)->id, true);
    }
    bool RayCastAll(const RayCastQuery& query, std::vector<RayCastResult>& hits, uint32 limit) const override
    {
        hits.clear();
        const auto translation = query.direction.NormalizeOrZero() * query.maxDistance;
        if (!limit || !(query.maxDistance > 0) || Native::ProjectedLength(translation) <= 0)
            return false;
        auto collect = [&hits, &query](Shape shape, auto point, auto normal, float fraction) {
            const auto* body = Owner(shape);
            if (body && !(query.filter.ignoreSensors && body->sensor))
                hits.push_back({body->contact.body, Native::UnpackPosition(point, body->depth),
                                Native::UnpackVector(normal), fraction * query.maxDistance, body->contact.userData});
            return 1.f;
        };
        Native::Cast(m_World, query, translation, collect);
        std::sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) { return a.distance < b.distance; });
        if (hits.size() > limit)
            hits.resize(limit);
        return !hits.empty();
    }
    bool RayCast(const RayCastQuery& query, RayCastResult& out) const override
    {
        out = {};
        const auto translation = query.direction.NormalizeOrZero() * query.maxDistance;
        if (!(query.maxDistance > 0) || Native::ProjectedLength(translation) <= 0)
            return false;
        auto closest = [&query, &out](Shape shape, auto point, auto normal, float fraction) {
            const auto* body = Owner(shape);
            if (!body || (query.filter.ignoreSensors && body->sensor))
                return -1.f;
            out = {body->contact.body, Native::UnpackPosition(point, body->depth), Native::UnpackVector(normal),
                   fraction * query.maxDistance, body->contact.userData};
            return fraction;
        };
        Native::Cast(m_World, query, translation, closest);
        return out.HasHit();
    }
    bool BoxOverlap(const BoxOverlapQuery& query, std::vector<OverlapResult>& hits, uint32 limit) const override
    {
        hits.clear();
        if (!limit || !Native::ValidBox(query.halfExtents))
            return false;
        auto collect = [&query, &hits, limit](Shape shape) {
            const auto* body = Owner(shape);
            if (body && !(query.filter.ignoreSensors && body->sensor) &&
                std::none_of(hits.begin(), hits.end(), [body](const auto& hit) { return hit.body == body->contact.body; }))
                hits.push_back({body->contact.body, body->contact.userData});
            return hits.size() < limit;
        };
        Native::Overlap(m_World, query, collect);
        return !hits.empty();
    }
    bool SphereOverlap(const SphereOverlapQuery& query, std::vector<OverlapResult>& hits, uint32 limit) const override
    {
        hits.clear();
        if (!limit || !std::isfinite(query.radius) || query.radius <= 0.0f)
            return false;
        auto collect = [&query, &hits, limit](Shape shape) {
            const auto* body = Owner(shape);
            if (body && !(query.filter.ignoreSensors && body->sensor) &&
                std::none_of(hits.begin(), hits.end(), [body](const auto& hit) { return hit.body == body->contact.body; }))
                hits.push_back({body->contact.body, body->contact.userData});
            return hits.size() < limit;
        };
        Native::OverlapSphere(m_World, query, collect);
        return !hits.empty();
    }
    bool SphereCast(const SphereCastQuery& query, RayCastResult& out) const override
    {
        out = {};
        if (!std::isfinite(query.radius) || query.radius <= 0.0f)
            return false;
        const auto translation = query.direction.NormalizeOrZero() * query.maxDistance;
        if (!(query.maxDistance > 0) || Native::ProjectedLength(translation) <= 0)
            return false;
        auto closest = [&query, &out](Shape shape, auto point, auto normal, float fraction) {
            const auto* body = Owner(shape);
            if (!body || (query.filter.ignoreSensors && body->sensor))
                return -1.f;
            out = {body->contact.body, Native::UnpackPosition(point, body->depth), Native::UnpackVector(normal),
                   fraction * query.maxDistance, body->contact.userData};
            return fraction;
        };
        Native::CastSphere(m_World, query, translation, closest);
        return out.HasHit();
    }
    bool CapsuleCast(const CapsuleCastQuery& query, RayCastResult& out) const override
    {
        out = {};
        if (!std::isfinite(query.radius) || query.radius <= 0.0f || !std::isfinite(query.halfHeight) || query.halfHeight < 0.0f)
            return false;
        const auto translation = query.direction.NormalizeOrZero() * query.maxDistance;
        if (!(query.maxDistance > 0) || Native::ProjectedLength(translation) <= 0)
            return false;
        auto closest = [&query, &out](Shape shape, auto point, auto normal, float fraction) {
            const auto* body = Owner(shape);
            if (!body || (query.filter.ignoreSensors && body->sensor))
                return -1.f;
            out = {body->contact.body, Native::UnpackPosition(point, body->depth), Native::UnpackVector(normal),
                   fraction * query.maxDistance, body->contact.userData};
            return fraction;
        };
        Native::CastCapsule(m_World, query, translation, closest);
        return out.HasHit();
    }
    void SetBodyContactFlags(BodyHandle handle, uint32 flags) override
    {
        if (auto* body = Find(handle))
            body->contact.contactFlags = flags;
    }
    void SetContactCallback(ContactCallback callback) override { m_Contact = std::move(callback); }
    void SetTriggerCallback(TriggerCallback callback) override { m_Trigger = std::move(callback); }
    void ProcessEvents() override
    {
        if (!std::exchange(m_EventsPending, false))
            return;
        std::vector<ContactEvent> contacts;
        std::vector<TriggerEvent> triggers;
        if (m_Contact)
        {
            const auto events = Native::Contacts(m_World);
            for (int i = 0; i < events.beginCount; ++i)
            {
                const auto& begin = events.beginEvents[i];
                const auto* a = Owner(begin.shapeIdA);
                const auto* b = Owner(begin.shapeIdB);
                if (a && b)
                {
                    auto& contact = m_Contacts[ContactKey(begin.contactId)];
                    contact.id = begin.contactId;
                    contact.event = {a->contact.body, b->contact.body, a->contact.userData,
                                     b->contact.userData, ContactState::Begin};
                }
            }
            for (auto& [key, active] : m_Contacts)
            {
                if (!Native::ContactValid(active.id))
                    continue;
                auto& event = active.event;
                if (auto* body = Find(event.bodyA))
                    Native::ReadContact(active.id, *body, event);
                contacts.push_back(event);
                event.state = ContactState::Persist;
            }
            for (int i = 0; i < events.endCount; ++i)
            {
                const auto entry = m_Contacts.find(ContactKey(events.endEvents[i].contactId));
                if (entry == m_Contacts.end())
                    continue;
                auto event = entry->second.event;
                event.state = ContactState::End;
                event.impulse = 0;
                contacts.push_back(event);
                m_Contacts.erase(entry);
            }
        }
        if (m_Trigger)
        {
            const auto events = Native::Sensors(m_World);
            auto add = [&triggers](const auto& event, bool entering) {
                const auto* a = Owner(event.sensorShapeId);
                const auto* b = Owner(event.visitorShapeId);
                if (a && b)
                    triggers.push_back({a->contact.body, b->contact.body, a->contact.userData, b->contact.userData, entering});
            };
            for (int i = 0; i < events.beginCount; ++i)
                add(events.beginEvents[i], true);
            for (int i = 0; i < events.endCount; ++i)
                add(events.endEvents[i], false);
        }
        for (const auto& contact : contacts)
            if (m_Contact) m_Contact(contact);
        for (const auto& trigger : triggers)
            if (m_Trigger) m_Trigger(trigger);
    }
    void SetSurfaceMixCallbacks(SurfaceMixCallback friction, SurfaceMixCallback restitution) override
    {
        Native::SetFrictionMix(m_World, friction);
        Native::SetRestitutionMix(m_World, restitution);
    }
    void SetContactModifyCallback(ContactModifyCallback callback, void* context) override
    {
        const bool enabled = callback != nullptr;
        const bool changed = enabled != (m_Modify != nullptr);
        m_Modify = callback;
        m_Context = context;
        if (!changed)
            return;
        Native::SetPreSolve(m_World, this, enabled);
        std::vector<Shape> shapes;
        m_Bodies.ForEach([enabled, &shapes](BodyHandle, const std::unique_ptr<Body>& body) {
            shapes.resize(Native::ShapeCount(body->id));
            const int count = Native::GetShapes(body->id, shapes.data(), static_cast<int>(shapes.size()));
            for (int index = 0; index < count; ++index)
                Native::EnablePreSolve(shapes[index], enabled);
        });
    }
    ContactModification Modify(Shape shapeA, Shape shapeB, auto point, auto normal) const
    {
        auto* a = Owner(shapeA);
        auto* b = Owner(shapeB);
        if (!a || !b || !m_Modify)
            return {true, 0, 0, false};
        auto velocity = Native::UnpackVector(Native::PointVelocity(b->id, point)) -
                        Native::UnpackVector(Native::PointVelocity(a->id, point));
        return m_Modify(m_Context, a->contact, b->contact, Native::UnpackVector(normal), velocity);
    }
    CharacterHandle CreateCharacter(const CharacterSettings&) override
    {
        if (!std::exchange(m_WarnedController, true))
            Logger::Log::Warning("[Physics] Character controllers require the Jolt backend");
        return {};
    }
    void DestroyCharacter(CharacterHandle) override {}
    bool IsCharacterValid(CharacterHandle) const override { return false; }
    Transform GetCharacterTransform(CharacterHandle) const override { return {}; }
    void SetCharacterPosition(CharacterHandle, const WorldPosition&) override {}
    Vector3 GetCharacterLinearVelocity(CharacterHandle) const override { return {}; }
    void SetCharacterLinearVelocity(CharacterHandle, const Vector3&) override {}
    bool IsCharacterGrounded(CharacterHandle) const override { return false; }
    Vector3 GetCharacterGroundNormal(CharacterHandle) const override { return {0, 1, 0}; }

private:
    static uint64 ContactKey(typename Native::ContactId id)
    {
        return (uint64{id.generation} << 32) | static_cast<uint32>(id.index1);
    }
    ContactModifyCallback m_Modify = nullptr;
    void* m_Context = nullptr;
};
}
