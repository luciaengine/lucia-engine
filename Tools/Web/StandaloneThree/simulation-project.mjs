import { flag, number, tuple } from './scene-values.mjs';

export const simulationFields = {
    physicsworldsettingscomponent: ['gravity', 'fixedtimestep', 'maxsubsteps', 'collisionsteps'],
    physicsbody: ['enabled', 'motiontype', 'mass', 'lineardamping', 'angulardamping', 'gravityscale', 'linearvelocity',
        'angularvelocity', 'materialfriction', 'materialrestitution', 'allowsleep', 'startawake', 'continuouscollision'],
    physicscollider: ['layer', 'overridematerial', 'materialfriction', 'materialrestitution'],
    boxcollidershape: ['halfextents'],
    spherecollidershape: ['radius'],
    navigationsurface: ['enabled', 'bakeddata', 'agentradius', 'agentheight', 'maxslope', 'stepheight', 'cellsize'],
    navigationagent: ['enabled', 'surface', 'speed', 'acceleration', 'turnspeed', 'stoppingdistance',
        'radius', 'height', 'avoidancequality', 'separationweight'],
    navigationsource: ['policy'],
};

export const simulationDefaults = {
    physicsworldsettingscomponent: {
        enabled: true, maxbodies: 65536, maxbodypairs: 65536, maxcontactconstraints: 65536,
        tempallocatorbytes: 67108864, numthreads: -1,
    },
    physicsbody: { centerofmassoffset: [0, 0, 0] },
    physicscollider: {
        enabled: true, groupid: 0, subgroupid: 0, belongstomask: 4294967295, collideswithmask: 4294967295,
        istrigger: false,
    },
    boxcollidershape: { enabled: true },
    spherecollidershape: { enabled: true },
    navigationsurface: {
        mode: new Set([0, 'Mesh']),
        gridtype: new Set([0, 'Square']),
        fitbounds: true,
        center: [0, 0, 0],
        extent: [50, 50, 50],
    },
    navigationagent: { smoothpaths: true, replaninterval: 2 },
};

const defaultStep = 1 / 60;
const maxActors = 4096;
const navigationSourcePolicies = new Map([['Auto', 0], ['Include', 1], ['Exclude', 2]]);

function integer(value, min, max) {
    if (!Number.isInteger(value)) throw new Error('Expected an integer property');
    return number(value, min, max);
}

function readNavigationPolicy(value) {
    if (value === undefined) return 0;
    if (typeof value === 'string') {
        const mapped = navigationSourcePolicies.get(value);
        if (mapped !== undefined) return mapped;
        throw new Error('Unsupported NavigationSource.policy: ' + value);
    }
    return integer(value, 0, 2);
}

function readWorld(props) {
    return {
        gravity: tuple(props.gravity ?? [0, -9.81, 0], 3, -1000, 1000),
        step: number(props.fixedtimestep ?? defaultStep, 1 / 240, 1 / 15),
        maxSteps: integer(props.maxsubsteps ?? 4, 1, 16),
        collisionSteps: integer(props.collisionsteps ?? 4, 1, 16),
    };
}

function readBody(props, row) {
    const body = props.physicsbody;
    const collider = props.physicscollider;
    const box = props.boxcollidershape;
    const sphere = props.spherecollidershape;
    if (!body && !collider && !box && !sphere) return;
    if (!body || !collider || Boolean(box) === Boolean(sphere)) {
        throw new Error('PhysicsBody requires PhysicsCollider and exactly one box or sphere shape');
    }
    const motion = integer(body.motiontype ?? 2, 0, 2);
    if (motion === 1) throw new Error('Kinematic PhysicsBody is unsupported');
    const moving = motion === 2;
    const layer = integer(collider.layer ?? (moving ? 1 : 0), 0, 1);
    if (!flag(body.enabled ?? true)) return;
    if (row.parent !== null) throw new Error('Physics bodies must be scene roots');
    const scale = tuple(row.scale, 3, 0.0001, 10000);
    const halfExtents = box ? tuple(box.halfextents ?? [0.5, 0.5, 0.5], 3, 0.0001, 10000)
        .map((half, axis) => number(half * scale[axis], 0.001, 10000)) : undefined;
    const radius = sphere ? number(number(sphere.radius ?? 0.5, 0.0001, 10000) * Math.max(...scale), 0.001, 10000) : undefined;
    const material = flag(collider.overridematerial ?? false) ? collider : body;
    row.body = {
        moving, layer, halfExtents, radius,
        mass: number(body.mass ?? 1, 0.001, 1e8),
        linearDamping: number(body.lineardamping ?? 0.05, 0, 100),
        angularDamping: number(body.angulardamping ?? 0.05, 0, 100),
        gravityScale: number(body.gravityscale ?? 1, -100, 100),
        friction: number(material.materialfriction ?? 0.5, 0, 100),
        restitution: number(material.materialrestitution ?? 0.1, 0, 1),
        linearVelocity: tuple(body.linearvelocity ?? [0, 0, 0], 3, -1000, 1000),
        angularVelocity: tuple(body.angularvelocity ?? [0, 0, 0], 3, -1000, 1000),
        allowSleep: flag(body.allowsleep ?? true),
        startAwake: flag(body.startawake ?? true),
        continuous: flag(body.continuouscollision ?? false),
    };
}

function readSurface(props, id) {
    return {
        id,
        cellSize: number(props.cellsize ?? 0.5, 0.05, 5),
        agentRadius: number(props.agentradius ?? 0.5, 0.01, 50),
        agentHeight: number(props.agentheight ?? 1.8, 0.01, 50),
        maxSlope: number(props.maxslope ?? 45, 0, 89),
        stepHeight: number(props.stepheight ?? 0.4, 0, 10),
    };
}

function readAgent(props, row) {
    if (!flag(props.enabled ?? true)) return;
    if (row.parent !== null || row.body) throw new Error('Navigation agents must be scene roots without an active physics body');
    const surface = typeof props.surface === 'string' ? props.surface : props.surface?.entity;
    if (props.surface !== undefined && typeof surface !== 'string')
        throw new Error('NavigationAgent.surface must be a scene entity ID');
    row.agent = {
        surface,
        speed: number(props.speed ?? 3.5, 0, 100),
        acceleration: number(props.acceleration ?? 8, 0, 100),
        turnSpeed: number(props.turnspeed ?? 360, 0, 3600),
        stoppingDistance: number(props.stoppingdistance ?? 0.1, 0, 20),
        radius: number(props.radius ?? 0.5, 0.01, 50),
        height: number(props.height ?? 2, 0.01, 50),
        avoidanceQuality: integer(props.avoidancequality ?? 3, 0, 3),
        separationWeight: number(props.separationweight ?? 2, 0, 100),
    };
}

export function projectSimulation(catalog, entities, sceneFile) {
    let world;
    let navigation;
    let bodyCount = 0;
    for (const [index, raw] of catalog.entities.entries()) {
        const { properties: props } = raw;
        const row = entities[index];
        try {
            if (props.physicsworldsettingscomponent) {
                if (world) throw new Error('Expected one PhysicsWorldSettingsComponent');
                world = readWorld(props.physicsworldsettingscomponent);
            }
            readBody(props, row);
            if (props.navigationagent || (props.physicsbody && (props.physicsbody.motiontype ?? 2) !== 0))
                row.movesOnItsOwn = true;
            if (row.body) ++bodyCount;
            if (props.navigationsurface && flag(props.navigationsurface.enabled ?? true)) {
                if (navigation) throw new Error('Expected one enabled NavigationSurface');
                navigation = readSurface(props.navigationsurface, row.id);
            }
            if (props.navigationagent) readAgent(props.navigationagent, row);
            if (props.navigationsource) row.navigationPolicy = readNavigationPolicy(props.navigationsource.policy);
        } catch (error) {
            throw new Error(sceneFile + ' [' + row.id + '] ' + error.message, { cause: error });
        }
    }

    const agents = entities.filter(row => row.agent);
    if (bodyCount > maxActors || agents.length > maxActors) throw new Error(sceneFile + ' exceeds the simulation actor limit');
    for (const row of agents) {
        if (!navigation || (row.agent.surface && row.agent.surface !== navigation.id))
            throw new Error(sceneFile + ' [' + row.id + '] needs the exported NavigationSurface');
        if (row.agent.radius > navigation.agentRadius)
            throw new Error(sceneFile + ' [' + row.id + '] radius exceeds the NavigationSurface bake radius');
    }
    if (!bodyCount && !navigation) return undefined;
    return {
        physics: bodyCount ? world ?? readWorld({}) : undefined,
        navigation,
    };
}
