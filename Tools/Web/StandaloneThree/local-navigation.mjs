import { Quaternion, Vector3 } from 'three';
import { Crowd, importNavMesh, init } from '@recast-navigation/core';

const up = new Vector3(0, 1, 0);

function nearest(crowd, point, spec) {
    return crowd.navMeshQuery.findClosestPoint(point, {
        halfExtents: { x: spec.radius, y: spec.height, z: spec.radius },
    });
}

function distance(a, b) {
    return Math.hypot(a.x - b.x, a.y - b.y, a.z - b.z);
}

export default async function createNavigation(spec, rows, entities) {
    await init();
    const bytes = Uint8Array.from(atob(spec.data), value => value.charCodeAt(0));
    const { navMesh } = importNavMesh(bytes);
    const entries = rows.filter(row => row.agent);
    const crowd = new Crowd(navMesh, { maxAgents: Math.max(1, entries.length), maxAgentRadius: spec.agentRadius });
    const agents = new Map();
    const heading = new Quaternion();
    function dispose() {
        crowd.destroy();
        navMesh.destroy();
    }
    try {
        for (const row of entries) {
            const object = entities.get(row.id);
            const spec = row.agent;
            const start = nearest(crowd, object.position, spec);
            if (!start.success || !start.polyRef) throw new Error('Cannot place NavigationAgent ' + row.id);
            const agent = crowd.addAgent(start.point, {
                radius: spec.radius,
                height: spec.height,
                maxSpeed: spec.speed,
                maxAcceleration: spec.acceleration,
                obstacleAvoidanceType: spec.avoidanceQuality,
                separationWeight: spec.separationWeight,
            });
            if (agent.agentIndex < 0) throw new Error('Could not create NavigationAgent ' + row.id);
            object.position.set(start.point.x, start.point.y, start.point.z);
            agents.set(row.id, { agent, object, spec, goal: null });
        }
    } catch (error) {
        dispose();
        throw error;
    }
    return {
        setDestination(id, coordinates) {
            const binding = agents.get(id);
            if (!binding || !Array.isArray(coordinates) || coordinates.length !== 3) return false;
            const [x, y, z] = coordinates;
            if (![x, y, z].every(Number.isFinite)) return false;
            const target = nearest(crowd, { x, y, z }, binding.spec);
            if (!target.success || !target.polyRef) return false;
            const route = crowd.navMeshQuery.computePath(binding.agent.position(), target.point);
            const endpoint = route.path?.at(-1);
            // Detour can report a partial path as success when the destination is on another island.
            if (!route.success || !endpoint || distance(endpoint, target.point) > 0.001 ||
                !binding.agent.requestMoveTarget(target.point)) return false;
            binding.goal = target.point;
            return true;
        },
        step(seconds) {
            crowd.update(seconds);
            for (const binding of agents.values()) {
                const { agent, object, spec, goal } = binding;
                const point = agent.position();
                const velocity = agent.velocity();
                object.position.set(point.x, point.y, point.z);
                if (spec.turnSpeed && Math.hypot(velocity.x, velocity.z) > 0.001) {
                    heading.setFromAxisAngle(up, Math.atan2(-velocity.x, -velocity.z));
                    object.quaternion.rotateTowards(heading, spec.turnSpeed * (Math.PI / 180) * seconds);
                }
                if (goal && distance(point, goal) <= spec.stoppingDistance) {
                    agent.resetMoveTarget();
                    binding.goal = null;
                }
            }
        },
        dispose,
    };
}
