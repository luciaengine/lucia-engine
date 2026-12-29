// Split chestnut pales, posts and bindings. All parts use mesh geometry so
// wire thickness survives close inspection, shadows and glTF export.

const EPSILON = 1e-8;
const clamp = (value, min, max) => Math.max(min, Math.min(max, value));

function hash01(value) {
  const x = Math.sin(value * 77.731 + 11.913) * 43758.5453;
  return x - Math.floor(x);
}

function createTriangleWriter(THREE, record) {
  const positions = [], colors = [], uvs = [];
  const addTriangle = (a, b, c, color, uvA = [0, 0], uvB = [0, 0], uvC = [0, 0]) => {
    for (const point of [a, b, c]) positions.push(point.x, point.y, point.z);
    for (let index = 0; index < 3; index += 1) colors.push(color.r, color.g, color.b);
    for (const [v, u] of [uvA, uvB, uvC]) uvs.push(u, v);
  };
  const addQuad = (a, b, c, d, color, uvA = [0, 0], uvB = [0, 1], uvC = [1, 1], uvD = [1, 0]) => {
    addTriangle(a, b, c, color, uvA, uvB, uvC);
    addTriangle(a, c, d, color, uvA, uvC, uvD);
  };
  const finish = () => {
    const geometry = new THREE.BufferGeometry();
    geometry.setAttribute('position', new THREE.Float32BufferAttribute(positions, 3));
    geometry.setAttribute('color', new THREE.Float32BufferAttribute(colors, 3));
    geometry.setAttribute('uv', new THREE.Float32BufferAttribute(uvs, 2));
    geometry.computeVertexNormals();
    geometry.computeBoundingBox();
    geometry.computeBoundingSphere();
    return geometry;
  };
  let vertexStart = 0;
  let triangleStart = 0;
  function complete(part) {
    const triangleCount = (positions.length - vertexStart) / 9;
    record?.(part, positions, vertexStart, triangleStart, triangleCount);
    vertexStart = positions.length;
    triangleStart += triangleCount;
  }
  return { addTriangle, addQuad, finish, complete, get triangleCount() { return positions.length / 9; } };
}

function colorFor(THREE, style, index, seed, role = 'stakete') {
  const palettes = {
    'kastanie-hell': role === 'pfosten' ? '#a78355' : '#c9a66e',
    'kastanie-natur': role === 'pfosten' ? '#70543d' : '#89694d',
    hasel: role === 'pfosten' ? '#806c54' : '#a38c70',
    vergraut: role === 'pfosten' ? '#706f68' : '#88877d'
  };
  const variation = (hash01(seed * 41 + index * 29 + (role === 'pfosten' ? 9 : 0)) - 0.5) * (style === 'vergraut' ? 0.07 : 0.11);
  return new THREE.Color(palettes[style] || palettes['kastanie-hell']).offsetHSL((hash01(index * 13 + seed) - 0.5) * 0.018, -0.015, variation);
}

function splitProfile(width, depth, index, seed) {
  const asymmetry = (hash01(seed * 17 + index * 31) - 0.5) * 0.12;
  return [
    [-0.50 * width, (-0.10 + asymmetry) * depth],
    [(-0.34 + asymmetry) * width, -0.50 * depth],
    [(0.31 + asymmetry * 0.4) * width, -0.48 * depth],
    [0.50 * width, (0.05 - asymmetry) * depth],
    [(0.29 - asymmetry) * width, 0.50 * depth],
    [(-0.32 - asymmetry * 0.3) * width, 0.46 * depth]
  ];
}

function ringPoints(member, profile, fraction, y, seed) {
  const bendEnvelope = fraction * fraction * (3 - 2 * fraction);
  const centerX = member.x + member.tangent.x * member.bendTangentM * bendEnvelope + member.normal.x * member.bendNormalM * bendEnvelope;
  const centerZ = member.z + member.tangent.z * member.bendTangentM * bendEnvelope + member.normal.z * member.bendNormalM * bendEnvelope;
  return profile.map(([localX, localZ], vertex) => {
    const rough = 1 + (hash01(seed * 67 + Number(member.id.split('-').at(-1)) * 43 + vertex * 19 + Math.round(fraction * 37)) - 0.5) * 0.075;
    return {
      x: centerX + member.tangent.x * localX * rough + member.normal.x * localZ * rough,
      y,
      z: centerZ + member.tangent.z * localX * rough + member.normal.z * localZ * rough
    };
  });
}

function emitStakete(THREE, writer, member, index, settings) {
  const color = colorFor(THREE, settings.holzbild, index, settings.seed, 'stakete');
  const endColor = color.clone().offsetHSL(0.01, -0.035, 0.11);
  const profile = splitProfile(member.widthM, member.depthM, index, settings.seed);
  const headScale = 0.78 + hash01(settings.seed * 131 + index * 73) * 0.62;
  const headHeight = member.headShape === 'handgehauen' ? clamp(member.widthM * 1.18 * headScale, 0.045, 0.12) : clamp(member.widthM * 0.18, 0.007, 0.015);
  const bodyTopY = member.topY - headHeight;
  const fractions = [0, 0.36, 0.72, 1];
  const rings = fractions.map(fraction => ringPoints(member, profile, fraction, member.baseY + (bodyTopY - member.baseY) * fraction, settings.seed));
  for (let ring = 0; ring < rings.length - 1; ring += 1) {
    for (let side = 0; side < profile.length; side += 1) {
      const next = (side + 1) % profile.length;
      const faceColor = color.clone().offsetHSL(0, 0, (hash01(index * 59 + side * 17 + settings.seed) - 0.5) * 0.08);
      writer.addQuad(rings[ring][side], rings[ring + 1][side], rings[ring + 1][next], rings[ring][next], faceColor,
        [side * member.widthM, rings[ring][side].y], [side * member.widthM, rings[ring + 1][side].y],
        [(side + 1) * member.widthM, rings[ring + 1][next].y], [(side + 1) * member.widthM, rings[ring][next].y]);
    }
  }
  const bottomCenter = { x: member.x, y: member.baseY, z: member.z };
  for (let side = 0; side < profile.length; side += 1) writer.addTriangle(bottomCenter, rings[0][side], rings[0][(side + 1) % profile.length], color);

  const topRing = rings.at(-1);
  if (member.headShape === 'handgehauen') {
    const tipSide = hash01(settings.seed * 89 + index * 61) > 0.5 ? 1 : -1;
    const tip = {
      x: member.x + member.tangent.x * (member.bendTangentM + tipSide * member.widthM * 0.12) + member.normal.x * member.bendNormalM,
      y: member.topY,
      z: member.z + member.tangent.z * (member.bendTangentM + tipSide * member.widthM * 0.12) + member.normal.z * member.bendNormalM
    };
    for (let side = 0; side < profile.length; side += 1) writer.addTriangle(topRing[side], tip, topRing[(side + 1) % profile.length], endColor,
      [side / profile.length, bodyTopY], [0.5, member.topY], [(side + 1) / profile.length, bodyTopY]);
  } else {
    const capProfile = profile.map(([x, z]) => [x * 0.84, z * 0.84]);
    const cap = ringPoints(member, capProfile, 1, member.topY, settings.seed + 101);
    for (let side = 0; side < profile.length; side += 1) {
      const next = (side + 1) % profile.length;
      writer.addQuad(topRing[side], cap[side], cap[next], topRing[next], color);
    }
    const capCenter = {
      x: member.x + member.tangent.x * member.bendTangentM + member.normal.x * member.bendNormalM,
      y: member.topY,
      z: member.z + member.tangent.z * member.bendTangentM + member.normal.z * member.bendNormalM
    };
    for (let side = 0; side < profile.length; side += 1) writer.addTriangle(capCenter, cap[(side + 1) % profile.length], cap[side], endColor);
  }
}

function emitRoundPost(THREE, writer, post, index, settings) {
  const segments = 8, radius = post.diameterM * 0.5;
  const color = colorFor(THREE, settings.holzbild, index, settings.seed, 'pfosten');
  const endColor = color.clone().offsetHSL(0.008, -0.045, 0.10);
  const chamfer = clamp(post.diameterM * 0.08, 0.008, 0.014);
  const bodyTopY = post.topY - chamfer;
  const bottom = [], upper = [], cap = [];
  for (let segment = 0; segment < segments; segment += 1) {
    const angle = segment / segments * Math.PI * 2;
    const noise = 1 + (hash01(settings.seed * 113 + index * 37 + segment * 17) - 0.5) * 0.08;
    const x = Math.cos(angle), z = Math.sin(angle);
    bottom.push({ x: post.x + x * radius * noise, y: post.footY, z: post.z + z * radius * noise });
    upper.push({ x: post.x + x * radius * noise, y: bodyTopY, z: post.z + z * radius * noise });
    cap.push({ x: post.x + x * Math.max(0.01, radius * noise - chamfer), y: post.topY, z: post.z + z * Math.max(0.01, radius * noise - chamfer) });
  }
  for (let side = 0; side < segments; side += 1) {
    const next = (side + 1) % segments;
    const faceColor = color.clone().offsetHSL(0, 0, (hash01(index * 23 + side * 7) - 0.5) * 0.07);
    writer.addQuad(bottom[side], upper[side], upper[next], bottom[next], faceColor, [side * radius, post.footY], [side * radius, bodyTopY], [(side + 1) * radius, bodyTopY], [(side + 1) * radius, post.footY]);
    writer.addQuad(upper[side], cap[side], cap[next], upper[next], faceColor);
  }
  const topCenter = { x: post.x, y: post.topY, z: post.z };
  const bottomCenter = { x: post.x, y: post.footY, z: post.z };
  for (let side = 0; side < segments; side += 1) {
    const next = (side + 1) % segments;
    writer.addTriangle(topCenter, cap[next], cap[side], endColor);
    writer.addTriangle(bottomCenter, bottom[side], bottom[next], color);
  }
}

function normalize3(vector) {
  const length = Math.hypot(vector.x, vector.y, vector.z) || 1;
  return { x: vector.x / length, y: vector.y / length, z: vector.z / length };
}

function add3(a, b, scale = 1) { return { x: a.x + b.x * scale, y: a.y + b.y * scale, z: a.z + b.z * scale }; }

function emitPrismBetween(writer, from, to, width, height, color) {
  const forward = normalize3({ x: to.x - from.x, y: to.y - from.y, z: to.z - from.z });
  const side = normalize3({ x: forward.z, y: 0, z: -forward.x });
  const up = normalize3({
    x: side.y * forward.z - side.z * forward.y,
    y: side.z * forward.x - side.x * forward.z,
    z: side.x * forward.y - side.y * forward.x
  });
  const corners = (center, sign) => {
    const shifted = add3(center, forward, sign);
    return [
      add3(add3(shifted, side, -width * 0.5), up, -height * 0.5),
      add3(add3(shifted, side, width * 0.5), up, -height * 0.5),
      add3(add3(shifted, side, width * 0.5), up, height * 0.5),
      add3(add3(shifted, side, -width * 0.5), up, height * 0.5)
    ];
  };
  const overlap = Math.min(0.02, Math.hypot(to.x - from.x, to.y - from.y, to.z - from.z) * 0.03);
  const a = corners(from, -overlap), b = corners(to, overlap);
  writer.addQuad(a[0], b[0], b[1], a[1], color);
  writer.addQuad(a[1], b[1], b[2], a[2], color.clone().offsetHSL(0, 0, 0.035));
  writer.addQuad(a[2], b[2], b[3], a[3], color.clone().offsetHSL(0, 0, 0.07));
  writer.addQuad(a[3], b[3], b[0], a[0], color.clone().offsetHSL(0, 0, -0.035));
  writer.addQuad(a[0], a[1], a[2], a[3], color);
  writer.addQuad(b[3], b[2], b[1], b[0], color);
}

function tensionedHeight(plan, station, fraction) {
  const posts = plan.pfosten;
  const heightAt = post => post.contact.maximumY + plan.settings.hoeheM * fraction;
  const last = posts[posts.length - 1];
  if (plan.closed && station > last.station + EPSILON) {
    const first = posts[0];
    const t = clamp((station - last.station) / Math.max(EPSILON, plan.runningM - last.station), 0, 1);
    return heightAt(last) + (heightAt(first) - heightAt(last)) * t;
  }
  let upper = posts.findIndex(post => post.station >= station - EPSILON);
  if (upper < 0) upper = posts.length - 1;
  if (upper === 0) return heightAt(posts[0]);
  const a = posts[upper - 1], b = posts[upper];
  const t = clamp((station - a.station) / Math.max(EPSILON, b.station - a.station), 0, 1);
  return heightAt(a) + (heightAt(b) - heightAt(a)) * t;
}

function connectorPoint(plan, stakete, fraction, sideOffset = 0) {
  const y = tensionedHeight(plan, stakete.station, fraction);
  const bendFraction = clamp(fraction, 0, 1);
  return {
    x: stakete.x + stakete.tangent.x * stakete.bendTangentM * bendFraction + stakete.normal.x * (stakete.bendNormalM * bendFraction + sideOffset),
    y,
    z: stakete.z + stakete.tangent.z * stakete.bendTangentM * bendFraction + stakete.normal.z * (stakete.bendNormalM * bendFraction + sideOffset)
  };
}

function emitCrossRails(THREE, writer, plan) {
  const color = colorFor(THREE, plan.settings.holzbild, 911, plan.settings.seed, 'pfosten').offsetHSL(0, -0.025, 0.025);
  const intervals = plan.closed ? plan.pfosten.length : plan.pfosten.length - 1;
  for (const row of plan.verbindungen) {
    for (let index = 0; index < intervals; index += 1) {
      const a = plan.pfosten[index], b = plan.pfosten[(index + 1) % plan.pfosten.length];
      // The near face enters the back of each pale by 4 mm. The opposite
      // face bears in the post instead of passing through its centre.
      const depth = .052;
      const offset = (a.diameterM * .52 + .56 * plan.settings.staketeTiefeM + a.bandSurfaceClearanceM)
        - (.5 * plan.settings.staketeTiefeM - .004 + depth / 2);
      const side = plan.settings.montageseite === 'rechts' ? -1 : 1;
      const seat = p => ({
        x: p.x - side * p.normal.x * offset,
        y: p.contact.maximumY + plan.settings.hoeheM * row.fraction,
        z: p.z - side * p.normal.z * offset
      });
      emitPrismBetween(writer, seat(a), seat(b), depth, .065, color);
      writer.complete({ ...row, id: row.id + '-' + index, bay: index, from: seat(a), to: seat(b) });
    }
  }
}

function buildBindingGeometry(THREE, plan, record) {
  const writer = createTriangleWriter(THREE, record);
  const wire = plan.settings.verbindung === 'draht';
  const color = new THREE.Color(wire ? 0x686b68 : 0x75624b);
  const intervals = plan.closed ? plan.staketen.length : plan.staketen.length - 1;
  for (const row of plan.verbindungen) {
    // Two strands meet on opposite sides of each pale. Solid strands avoid
    // renderer-specific line width and remain visible in depth passes.
    const inset = row.thicknessM * .3;
    for (let i = 0; i < intervals; i++) {
      const a = plan.staketen[i], b = plan.staketen[(i + 1) % plan.staketen.length];
      for (const sign of [-1, 1]) {
        const seat = p => connectorPoint(plan, p, row.fraction, sign * (p.depthM * .48 + inset));
        emitPrismBetween(writer, seat(a), seat(b), row.thicknessM, row.thicknessM, color);
      }
    }
    writer.complete(row);
  }
  return { geometry: writer.finish(), triangles: writer.triangleCount };
}

export function kompiliereStaketenzaun(THREE, plan, record) {
  if (!plan?.staketen?.length || !plan?.pfosten?.length) {
    return { woodGeometry: null, connectorGeometry: null, lineGeometry: null, metrics: { drawCalls: 0, triangles: 0, vertices: 0, lineSegments: 0 } };
  }
  const writer = createTriangleWriter(THREE, record);
  plan.staketen.forEach((member, index) => {
    emitStakete(THREE, writer, member, index, plan.settings);
    writer.complete(member);
  });
  plan.pfosten.forEach((post, index) => {
    emitRoundPost(THREE, writer, post, index, plan.settings);
    writer.complete(post);
  });
  if (plan.settings.verbindung === 'querholz') emitCrossRails(THREE, writer, plan);
  const woodTriangles = writer.triangleCount;
  const woodGeometry = writer.finish();
  const connector = plan.settings.verbindung === 'querholz' ? null : buildBindingGeometry(THREE, plan, record);
  const connectorGeometry = connector?.geometry ?? null;
  const connectorTriangles = connector?.triangles ?? 0;
  const vertices = woodGeometry.attributes.position.count + (connectorGeometry?.attributes.position.count || 0);
  return {
    woodGeometry,
    connectorGeometry,
    metrics: Object.freeze({
      drawCalls: connector ? 2 : 1,
      triangles: woodTriangles + connectorTriangles,
      woodTriangles,
      connectorTriangles,
      vertices,
      members: plan.staketen.length + plan.pfosten.length + plan.verbindungen.length,
      staketen: plan.staketen.length,
      pfosten: plan.pfosten.length,
      quality: 'design'
    })
  };
}
