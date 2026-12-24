// Paint in the original rock's persistent surface coordinates, then conform the
// saved meshes to the selected resolution with the same deformation as the Inspector.
import { execFileSync } from 'node:child_process';
import { readFileSync, writeFileSync } from 'node:fs';
import { basename, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { Matrix3, Vector3 } from 'three';
import { readModel, surfaceLookup } from './model.mjs';

const [requestFile, directory] = process.argv.slice(2);
const input = JSON.parse(readFileSync(requestFile));
const base = readModel(input.original),
    current = readModel(input.current);
const baseHit = surfaceLookup(base),
    currentHit = surfaceLookup(current);
const host = new Matrix3().fromArray(input.hostBasis),
    inverse = host.clone().invert();
const mirror = (v) => v.setX(-v.x);
const position = [],
    indices = Array.from(base.indices);
for (let i = 0; i < base.position.length; i += 3)
    position.push(...mirror(new Vector3().fromArray(base.position, i)).applyMatrix3(host).toArray());
if (host.determinant() > 0)
    for (let i = 0; i < indices.length; i += 3)
        [indices[i + 1], indices[i + 2]] = [indices[i + 2], indices[i + 1]];
const patches = [];
const stamps = input.stamps.map((stamp) => {
    const point = mirror(new Vector3(...stamp.position).applyMatrix3(inverse));
    const from = currentHit(point),
        to = baseHit(point);
    const local = mirror(point.add(to.point).sub(from.point));
    patches.push({
        position: local.toArray(),
        basis: inverse.clone().multiply(new Matrix3().fromArray(stamp.basis)).toArray(),
    });
    return { ...stamp, position: local.applyMatrix3(host).toArray(), face: to.face };
});
writeFileSync(requestFile, JSON.stringify({ position, indices, stamps, instanceData: input.instanceData }));
execFileSync(process.execPath, [
    fileURLToPath(new URL('../moss/paint.mjs', import.meta.url)),
    requestFile,
    directory,
]);
const baked = JSON.parse(readFileSync(requestFile));
patches.forEach((p, i) => {
    const entry = input.instanceData ? baked[i] : { model: baked[i] };
    p.model = entry?.model ? join(directory, entry.model) : null;
    if (input.instanceData) p.tufts = entry?.tufts ?? [];
});
writeFileSync(
    requestFile,
    JSON.stringify({
        assets: input.assets,
        original: input.original,
        from: 0,
        to: current.doc.asset.extras.segments,
        patches,
        paintOnly: true,
        instanceData: input.instanceData,
    }),
);
execFileSync(process.execPath, [fileURLToPath(new URL('./generate.mjs', import.meta.url)), requestFile]);
const painted = JSON.parse(readFileSync(requestFile)).patches;
writeFileSync(requestFile, JSON.stringify(painted.map((p) => input.instanceData ? { model: p.model ? basename(p.model) : null, tufts: p.tufts ?? [] } : (p.model ? basename(p.model) : null))));
