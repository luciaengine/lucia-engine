import initJolt from 'jolt-physics/wasm-compat';

function createWorld(Jolt) {
    const pair = new Jolt.ObjectLayerPairFilterTable(2);
    pair.EnableCollision(0, 1);
    pair.EnableCollision(1, 1);
    const broadPhase = new Jolt.BroadPhaseLayerInterfaceTable(2, 2);
    for (const index of [0, 1]) {
        const layer = new Jolt.BroadPhaseLayer(index);
        broadPhase.MapObjectToBroadPhaseLayer(index, layer);
        Jolt.destroy(layer);
    }
    const objectVsBroadPhase = new Jolt.ObjectVsBroadPhaseLayerFilterTable(broadPhase, 2, pair, 2);
    const settings = new Jolt.JoltSettings();
    settings.mObjectLayerPairFilter = pair;
    settings.mBroadPhaseLayerInterface = broadPhase;
    settings.mObjectVsBroadPhaseLayerFilter = objectVsBroadPhase;
    try {
        // JoltInterface takes ownership of all three filters.
        return new Jolt.JoltInterface(settings);
    } finally {
        Jolt.destroy(settings);
    }
}

function createShape(Jolt, spec) {
    if (spec.radius !== undefined) return new Jolt.SphereShape(spec.radius);
    const half = new Jolt.Vec3(...spec.halfExtents);
    try {
        return new Jolt.BoxShape(half, Math.min(0.05, Math.min(...spec.halfExtents) * 0.5));
    } finally {
        Jolt.destroy(half);
    }
}

function createBody(Jolt, bodyInterface, row, object) {
    const spec = row.body;
    const shape = createShape(Jolt, spec);
    shape.AddRef();
    const position = new Jolt.RVec3(object.position.x, object.position.y, object.position.z);
    const rotation = new Jolt.Quat(object.quaternion.x, object.quaternion.y, object.quaternion.z, object.quaternion.w);
    const motion = spec.moving ? Jolt.EMotionType_Dynamic : Jolt.EMotionType_Static;
    const settings = new Jolt.BodyCreationSettings(shape, position, rotation, motion, spec.layer);
    const [vx, vy, vz] = spec.linearVelocity;
    const [ax, ay, az] = spec.angularVelocity;
    const linear = new Jolt.Vec3(vx, vy, -vz);
    const angular = new Jolt.Vec3(-ax, -ay, az);
    try {
        settings.mFriction = spec.friction;
        settings.mRestitution = spec.restitution;
        settings.mLinearDamping = spec.linearDamping;
        settings.mAngularDamping = spec.angularDamping;
        settings.mAllowSleeping = spec.allowSleep;
        settings.mGravityFactor = spec.gravityScale;
        settings.mMotionQuality = spec.continuous ? Jolt.EMotionQuality_LinearCast : Jolt.EMotionQuality_Discrete;
        settings.mOverrideMassProperties = Jolt.EOverrideMassProperties_CalculateInertia;
        settings.mMassPropertiesOverride.mMass = spec.mass;
        settings.mLinearVelocity = linear;
        settings.mAngularVelocity = angular;
        const body = bodyInterface.CreateBody(settings);
        if (Jolt.getPointer(body) === 0) throw new Error('Could not create PhysicsBody ' + row.id);
        const id = body.GetID();
        const active = spec.moving && spec.startAwake ? Jolt.EActivation_Activate : Jolt.EActivation_DontActivate;
        bodyInterface.AddBody(id, active);
        return { id, object, moving: spec.moving };
    } finally {
        Jolt.destroy(linear);
        Jolt.destroy(angular);
        Jolt.destroy(settings);
        Jolt.destroy(position);
        Jolt.destroy(rotation);
        shape.Release();
    }
}

export default async function createPhysics(spec, rows, entities) {
    const Jolt = await initJolt();
    const world = createWorld(Jolt);
    const system = world.GetPhysicsSystem();
    const bodyInterface = system.GetBodyInterface();
    const [x, y, z] = spec.gravity;
    const gravity = new Jolt.Vec3(x, y, -z);
    system.SetGravity(gravity);
    Jolt.destroy(gravity);
    const bodies = [];
    const moving = [];
    function dispose() {
        for (const { id } of bodies) {
            bodyInterface.RemoveBody(id);
            bodyInterface.DestroyBody(id);
        }
        Jolt.destroy(world);
    }
    try {
        for (const row of rows) {
            if (!row.body) continue;
            const body = createBody(Jolt, bodyInterface, row, entities.get(row.id));
            bodies.push(body);
            if (body.moving) moving.push(body);
        }
    } catch (error) {
        dispose();
        throw error;
    }
    return {
        step(seconds) {
            world.Step(seconds, spec.collisionSteps);
            for (const { id, object } of moving) {
                const position = bodyInterface.GetPosition(id);
                const rotation = bodyInterface.GetRotation(id);
                object.position.set(position.GetX(), position.GetY(), position.GetZ());
                object.quaternion.set(rotation.GetX(), rotation.GetY(), rotation.GetZ(), rotation.GetW());
            }
        },
        dispose,
    };
}
