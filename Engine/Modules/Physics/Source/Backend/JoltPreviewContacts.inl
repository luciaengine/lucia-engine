// Contact-only adapter for Jolt's 5.7 StateRecorder. Keep the stream private to
// this backend. The preview protocol carries checked scalars and scene names,
// never an opaque recorder payload, process handles or native struct layouts.
// Fail closed for contact transfers on a different dependency layout.
static constexpr bool kKnownRecorder = JPH_VERSION_MAJOR == 5 && JPH_VERSION_MINOR == 7;

namespace
{
const auto kContactState = JPH::EStateRecorderState::Global | JPH::EStateRecorderState::Contacts;

JPH::SubShapeIDPair ContactKey(JPH::BodyID a, JPH::BodyID b, const ContactSnapshot& pair)
{
    JPH::SubShapeID left, right;
    left.SetValue(pair.KeyA);
    right.SetValue(pair.KeyB);
    return b < a ? JPH::SubShapeIDPair(b, right, a, left) : JPH::SubShapeIDPair(a, left, b, right);
}

Vector3 ReadLocalPoint(JPH::StateRecorderImpl& stream)
{
    JPH::Float3 v{};
    stream.Read(v);
    return {v.x, v.y, v.z};
}

JPH::Float3 LocalPoint(const Vector3& v)
{
    return {v.x, v.y, v.z};
}

// Only restore contacts between selected entities. Preserve the receiver's
// unrelated pairs, including CCD, via a separate local recorder part.
class OutsideScope final : public JPH::StateRecorderFilter
{
public:
    std::vector<JPH::BodyID> Ids;
    bool ShouldSaveContact(const JPH::BodyID& a, const JPH::BodyID& b) const override
    {
        return !std::binary_search(Ids.begin(), Ids.end(), a) || !std::binary_search(Ids.begin(), Ids.end(), b);
    }
};
}

bool JoltPhysicsBackend::Impl::ReadPairs(std::vector<ContactSnapshot>& pairs, size_t limit) const
{
    pairs.clear();
    if (pairCache.empty())
        return true;
    if (!kKnownRecorder || pairCache.size() > limit)
        return false;
    pairs.reserve(pairCache.size());
    // An older preview can be switched again while still paused. Its first
    // step has not generated any manifolds yet. Preserve only what it sent.
    if (restoredPairs.size() == pairCache.size() && std::all_of(pairCache.begin(), pairCache.end(),
        [](const auto& entry) { return entry.second.awaitingStep && entry.second.eventOnly; }))
    {
        for (const auto& [key, c] : pairCache)
        {
            auto& out = pairs.emplace_back();
            out.bodyA = c.handle1;
            out.bodyB = c.handle2;
            out.point = c.lastPoint;
            out.normal = c.lastNormal;
        }
        return true;
    }
    JPH::StateRecorderImpl stream;
    physicsSystem.SaveState(stream, kContactState);
    stream.Rewind();
    auto mask = JPH::EStateRecorderState::None;
    float step = 0;
    JPH::Vec3 gravity;
    uint32 count = 0;
    stream.Read(mask);
    stream.Read(step);
    stream.Read(gravity);
    stream.Read(count);
    if (stream.IsFailed() || mask != kContactState || !(step > 0) || !std::isfinite(step))
    {
        Logger::Log::Warning("[Physics] Invalid preview contact header (step {}, {} pairs)", step, count);
        return false;
    }
    for (uint32 i = 0; i < count; ++i)
    {
        JPH::BodyPair bodiesKey;
        JPH::Float3 translation, rotation;
        uint32 manifolds = 0;
        stream.Read(bodiesKey);
        stream.Read(translation);
        stream.Read(rotation);
        stream.Read(manifolds);
        if (stream.IsFailed() || manifolds > limit - pairs.size())
            return false;
        for (uint32 j = 0; j < manifolds; ++j)
        {
            JPH::SubShapeIDPair key;
            uint16 points = 0;
            JPH::Float3 normal;
            stream.Read(key);
            stream.Read(points);
            stream.Read(normal);
            if (stream.IsFailed() || points == 0 || points > 4)
            {
                Logger::Log::Warning("[Physics] Unsupported preview manifold with {} points", points);
                return false;
            }
            const auto found = pairCache.find(key);
            if (found == pairCache.end())
            {
                Logger::Log::Warning("[Physics] No matching event for solver contact {} of {} body pairs ({} events)",
                                     i + 1, count, pairCache.size());
                return false;
            }
            const auto& c = found->second;
            auto& out = pairs.emplace_back();
            out.bodyA = c.handle1;
            out.bodyB = c.handle2;
            out.KeyA = key.GetSubShapeID1().GetValue();
            out.KeyB = key.GetSubShapeID2().GetValue();
            out.point = c.lastPoint;
            out.normal = c.lastNormal;
            out.Step = step;
            out.Friction = ReadLocalPoint(stream);
            out.Points.resize(points);
            for (auto& point : out.Points)
            {
                point.LocalA = ReadLocalPoint(stream);
                point.LocalB = ReadLocalPoint(stream);
                stream.Read(point.Impulse);
            }
        }
    }
    uint32 ccd = 0;
    stream.Read(ccd);
    // CCD-only callbacks have no portable warm start.
    if (stream.IsFailed() || ccd != 0)
        return false;
    if (pairs.size() == pairCache.size())
        return true;

    // A cached event can outlive the last solver step for a separated pair.
    // Every recorded manifold already matched its exact event above. Ignore
    // extra events only if Jolt confirms those bodies are separated. A
    // missing child on a still-touching compound must still fail the switch.
    size_t active = 0;
    for (const auto& [key, event] : pairCache)
        if (event.awaitingStep || physicsSystem.WereBodiesInContact(key.GetBody1ID(), key.GetBody2ID()))
            ++active;
    if (pairs.size() != active)
        Logger::Log::Warning("[Physics] Incomplete preview contacts ({} manifolds, {} active events)",
                             pairs.size(), active);
    return pairs.size() == active;
}

static bool RestoreContactImpulses(JPH::PhysicsSystem& system,
    const GenerationalVector::GenerationalVector<JPH::BodyID>& bodies,
    std::span<const BodyHandle> scope, std::span<const ContactSnapshot> pairs)
{
    if (!kKnownRecorder)
        return false;
    struct Manifold
    {
        JPH::SubShapeIDPair Key;
        const ContactSnapshot* Contact;
        bool Flip;
    };

    OutsideScope outside;
    outside.Ids.reserve(scope.size());
    for (const auto handle : scope)
    {
        const auto* id = bodies.Get(handle);
        if (!id)
            return false;
        outside.Ids.push_back(*id);
    }
    std::sort(outside.Ids.begin(), outside.Ids.end());
    FlatMap<JPH::BodyPair, std::vector<Manifold>> groups;
    for (const auto& pair : pairs)
    {
        if (pair.Points.empty())
            continue; // Earlier event-only snapshot.
        const auto* a = bodies.Get(pair.bodyA);
        const auto* b = bodies.Get(pair.bodyB);
        if (!a || !b || *a == *b || pair.Points.size() > 4 || pair.Step != pairs.front().Step)
            return false;
        const auto key = ContactKey(*a, *b, pair);
        groups.GetOrInsert({key.GetBody1ID(), key.GetBody2ID()}).push_back({key, &pair, *b < *a});
    }

    JPH::StateRecorderImpl local, incoming;
    system.SaveState(local, JPH::EStateRecorderState::Contacts, &outside);
    if (groups.Empty())
        incoming.Write(JPH::EStateRecorderState::Contacts);
    else
    {
        incoming.Write(kContactState);
        incoming.Write(pairs.front().Step); // Jolt scales the first warm start by the step ratio.
        incoming.Write(system.GetGravity());
    }
    incoming.Write(static_cast<uint32>(groups.Size()));
    for (const auto& [key, manifolds] : groups)
    {
        incoming.Write(key);
        // Invalidate the broad pair reuse test. Recompute narrow-phase geometry
        // locally, matching cached impulses only to coincident local anchors.
        incoming.Write(JPH::Float3{1.e15f, 0, 0});
        incoming.Write(JPH::Float3{0, 0, 0});
        incoming.Write(static_cast<uint32>(manifolds.size()));
        const auto inverse = system.GetBodyInterface().GetRotation(key.mBodyB).Conjugated();
        for (const auto& entry : manifolds)
        {
            const auto& pair = *entry.Contact;
            incoming.Write(entry.Key);
            incoming.Write(static_cast<uint16>(pair.Points.size()));
            const auto normal = ToJoltVec3(pair.normal);
            JPH::Float3 localNormal;
            (inverse * (entry.Flip ? -normal : normal)).StoreFloat3(&localNormal);
            incoming.Write(localNormal);
            // Reversing the normal also negates Jolt's first tangent. The
            // second tangent stays fixed, so only its impulse changes sign.
            incoming.Write(pair.Friction.x);
            incoming.Write(entry.Flip ? -pair.Friction.y : pair.Friction.y);
            incoming.Write(pair.Friction.z);
            for (const auto& point : pair.Points)
            {
                incoming.Write(LocalPoint(entry.Flip ? point.LocalB : point.LocalA));
                incoming.Write(LocalPoint(entry.Flip ? point.LocalA : point.LocalB));
                incoming.Write(point.Impulse);
            }
        }
    }
    incoming.Write(uint32{0});
    if (local.IsFailed() || incoming.IsFailed())
        return false;
    local.Rewind();
    incoming.Rewind();
    local.SetIsLastPart(false);
    return system.RestoreState(local) && system.RestoreState(incoming) && !incoming.IsFailed();
}

namespace
{
// Hash immutable geometry or joint settings only during a switch.
class PreviewSignature final : public JPH::StreamOut
{
public:
    uint64 Value = Hashing::kFnv1a64OffsetBasis;
    void WriteBytes(const void* data, size_t count) override { Value = Hashing::Fnv1a64(data, count, Value); }
    bool IsFailed() const override { return false; }
};

bool LocalFace(const JPH::Shape& mesh, JPH::SubShapeID key, MeshContact& face)
{
    JPH::Shape::SupportingFace vertices;
    mesh.GetSupportingFace(key, JPH::Vec3::sAxisY(), JPH::Vec3::sReplicate(1), JPH::Mat44::sIdentity(), vertices);
    if (vertices.size() != 3)
        return false;
    for (size_t i = 0; i < 3; ++i)
        face.Vertices[i] = FromJoltVec3(vertices[i]);
    return true;
}
}

bool JoltPhysicsBackend::Impl::MeshSignature(BodyHandle body, uint64& signature) const
{
    const auto* id = bodies.Get(body);
    if (!id)
        return false;
    const JPH::BodyLockRead lock(physicsSystem.GetBodyLockInterface(), *id);
    const auto* mesh = lock.Succeeded() ? lock.GetBody().GetShape() : nullptr;
    if (!mesh || mesh->GetSubType() != JPH::EShapeSubType::Mesh)
        return false;
    PreviewSignature hash;
    mesh->SaveBinaryState(hash);
    signature = hash.Value;
    return true;
}

bool JoltPhysicsBackend::Impl::ReadFace(BodyHandle body, uint32 key, MeshContact& face) const
{
    const auto* id = bodies.Get(body);
    if (!id)
        return false;
    const JPH::BodyLockRead lock(physicsSystem.GetBodyLockInterface(), *id);
    const auto* mesh = lock.Succeeded() ? lock.GetBody().GetShape() : nullptr;
    JPH::SubShapeID sub;
    sub.SetValue(key);
    return mesh && mesh->GetSubType() == JPH::EShapeSubType::Mesh && LocalFace(*mesh, sub, face);
}

bool JoltPhysicsBackend::Impl::FindFace(BodyHandle body, const MeshContact& face, uint32& key) const
{
    const auto* id = bodies.Get(body);
    if (!id)
        return false;
    const JPH::BodyLockRead lock(physicsSystem.GetBodyLockInterface(), *id);
    const auto* mesh = lock.Succeeded() ? lock.GetBody().GetShape() : nullptr;
    if (!mesh || mesh->GetSubType() != JPH::EShapeSubType::Mesh)
        return false;
    const auto a = ToJoltVec3(face.Vertices[0]);
    const auto b = ToJoltVec3(face.Vertices[1]);
    const auto c = ToJoltVec3(face.Vertices[2]);
    const auto n = (b - a).Cross(c - a);
    if (!(n.LengthSq() > 0) || !std::isfinite(n.LengthSq()))
        return false;
    const auto offset = n.Normalized() * std::max(.0001f, (b - a).Length() * .001f);
    const JPH::RayCast ray{(a + b + c) / 3.f + offset, -2.f * offset};
    JPH::RayCastResult hit;
    MeshContact local;
    if (!mesh->CastRay(ray, {}, hit) || !LocalFace(*mesh, hit.mSubShapeID2, local))
        return false;
    for (size_t i = 0; i < 3; ++i)
        if (ToJoltVec3(local.Vertices[i]) != ToJoltVec3(face.Vertices[i]))
            return false;
    key = hit.mSubShapeID2.GetValue();
    return true;
}
