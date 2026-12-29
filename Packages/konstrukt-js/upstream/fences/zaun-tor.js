import { frame, dist, mix, box, writer, auditParts, touchDistance } from './zaun-solids.js';
import { terrainSampler } from './zaun-terrain.js';
import { bounds } from './anschluss-flaechen.js';
// Closed farm gate: applied diagonal brace from lower hinge to upper latch.
// Frame and infill occupy one depth layer; the brace bears on its front face.
// Straps lie on the timber faces, not embedded in them.
export function gatePlan(left, right, settings) {
  const f = frame(left, right), inset = settings.inset ?? .55, width = f.l - 2 * inset;
  if (width < .85 - 1e-9 || width > 3.8 + 1e-9)
    throw Error('Gate requires 0.85–3.8 m clear width between posts.');
  const parts = [], contacts = [], slope = settings.slope, height = settings.height || 1.25;
  // Survey small fittings close to the origin. At map-scale coordinates
  // rounding at a shared strap face can otherwise look like a crossing.
  const origin=settings.measured?left:{x:0,z:0};
  const pos = (x, z = 0) => ({ x: (left.x-origin.x) + f.t.x * x + f.n.x * z, z: (left.z-origin.z) + f.t.z * x + f.n.z * z });
  const placed=p=>({...p,x:p.x+origin.x,z:p.z+origin.z});
  const grid=settings.terrain;
  const local=settings.measured&&grid ? {...settings,terrain:{...grid,x:grid.x-origin.x,z:grid.z-origin.z}} : settings;
  const addBox = (id, kind, x0, x1, z0, z1, y0, y1, buried = false) => {
    const p = { id, kind, buried, surface: box(pos(x0, (z0 + z1) / 2), pos(x1, (z0 + z1) / 2), z1 - z0, y0, y1) };
    parts.push(p);
    return p;
  };
  const terrain = terrainSampler(local);
  const lp = inset - .08;
  const rp = f.l - lp;
  const base = Math.max(...terrain.surface(bounds(box(pos(lp), pos(rp), .3, 0, 1))).flatMap(t => t.points.map(p => p.y))) + .16;
  addBox('gate-post-L', 'wood', lp - .08, lp + .08, -.08, .08, terrain.height(pos(lp).x, pos(lp).z) - .65, base + height + .1, true);
  addBox('gate-post-R', 'wood', rp - .08, rp + .08, -.08, .08, terrain.height(pos(rp).x, pos(rp).z) - .65, base + height + .1, true);
  const x0 = lp + .12, x1 = rp - .12, z0 = .005, z1 = .08, b = .095;
  addBox('gate-stile-hinge', 'wood', x0, x0 + b, z0, z1, base, base + height);
  addBox('gate-stile-latch', 'wood', x1 - b, x1, z0, z1, base, base + height);
  const ys = [0, (height - b) / 2, height - b];
  for (let i = 0; i < ys.length; i++)
    addBox(`gate-rail-${i}`, 'wood', x0 + b, x1 - b, z0, z1, base + ys[i], base + ys[i] + b);
  const w = writer(), s = (height - b) / (x1 - x0 - b), half = .052 * Math.sqrt(1 + s * s);
  // Clip a diagonal strip against the outer leaf rectangle; endpoints have real
  // contact patches on the two stiles and the two horizontal frame members.
  let poly = [{ x: x0, y: base }, { x: x1, y: base }, { x: x1, y: base + height }, { x: x0, y: base + height }];
  for (const sign of [-1, 1]) {
    const next = [], value = p => half - sign * (p.y - (base + b / 2 + s * (p.x - x0 - b / 2)));
    for (let i = 0; i < poly.length; i++) {
      const a = poly[i], b = poly[(i + 1) % poly.length], da = value(a), db = value(b);
      if (da >= 0)
        next.push(a);
      if (da * db < 0) {
        const t = da / (da - db);
        next.push({ x: a.x + (b.x - a.x) * t, y: a.y + (b.y - a.y) * t });
      }
    }
    poly = next;
  }
  const p = (v, z) => ({ ...pos(v.x, z), y: v.y });
  const center = poly.reduce((v, p) => ({ x: v.x + p.x / poly.length, y: v.y + p.y / poly.length }), { x: 0, y: 0 });
  for (let i = 0; i < poly.length; i++) {
    const a = poly[i], b = poly[(i + 1) % poly.length];
    w.quad(p(a, z1), p(b, z1), p(b, z1 + .04), p(a, z1 + .04));
    w.tri(p(center, z1), p(b, z1), p(a, z1));
    w.tri(p(center, z1 + .04), p(a, z1 + .04), p(b, z1 + .04));
  }
  parts.push({ id: 'gate-diagonal', 'kind': 'wood', surface: w.finish() });
  // Low-cost strap hardware on the back, leaving the front brace collision-free.
  const pivotX=lp+.095,strapBack=-.010,keeperX=rp-.095;
  for (const [i, y] of [base + .045, base + height - .045].entries()) {
    addBox(`hinge-fixed-${i}`, 'metal', lp - .05, pivotX, -.095, -.08, y - .024, y + .024);
    addBox(`hinge-neck-${i}`, 'metal', lp + .08, pivotX, -.08, z0, y - .024, y + .024);
    addBox(`hinge-strap-${i}`, 'metal', pivotX, x0 + .38, strapBack, z0, y - .024, y + .024);
  }
  const latchY = base + height * .55;
  addBox('gate-latch', 'metal', x1 - .12, keeperX, strapBack, z0, latchY, latchY + .04);
  addBox('gate-keeper-neck', 'metal', keeperX, rp - .08, -.08, z0, latchY, latchY + .04);
  addBox('gate-keeper', 'metal', keeperX, rp + .03, -.095, -.08, latchY, latchY + .04);
  // The latch's keeper sits behind the post; the latch stops at its near side.
  // No decorative fastener shafts intersect the timber.
  const joints = [];
  for (const id of ['gate-rail-0', 'gate-rail-1', 'gate-rail-2', 'gate-diagonal'])
    for (const stile of ['gate-stile-hinge', 'gate-stile-latch'])
      joints.push([id, stile]);
  for (const i of [0, 1])
    joints.push([`hinge-fixed-${i}`, 'gate-post-L'], [`hinge-neck-${i}`, `hinge-fixed-${i}`], [`hinge-strap-${i}`, `hinge-neck-${i}`], ['gate-stile-hinge', `hinge-strap-${i}`]);
  joints.push(['gate-latch', 'gate-stile-latch'], ['gate-latch', 'gate-keeper-neck'], ['gate-keeper-neck', 'gate-keeper'], ['gate-keeper', 'gate-post-R']);
  for (const [member, support] of joints)
    contacts.push({
      member, support, ...touchDistance(parts.find(p => p.id === member).surface, parts.find(p => p.id === support).surface)
    });
  const result = {
    parts, contacts, points: [placed(pos(lp)), placed(pos(rp))], diagnostics: auditParts(parts, contacts, local), construction: { gateClearWidth: width, gate: 'closed' }
  };
  if (settings.measured) {
    // New surface arrays keep the local bounds cache separate.
    for (const part of parts) part.surface=part.surface.map(t=>({...t,points:t.points.map(placed)}));
    result.contacts=contacts.map(placed);
    const fitting = (id, support, x, at, y) => ({
      id, support, position: { ...placed(pos(x, -.0025)), y }, mountPoint: { ...placed(pos(at, -.08)), y }
    });
    // The hinges and latch meet the moving leaf at the neck/strap seam.
    // Reserve the entire strap and keeper zones on the rear board face.
    result.fittings = {
      hinges: [base + .045, base + height - .045].map((y,i) =>
        fitting('hinge-neck-' + i, 'gate-post-L', pivotX, lp + .0225, y)),
      latch: fitting('gate-latch', 'gate-post-R', keeperX, rp - .0325, latchY + .02),
      infill: { from: { ...placed(pos(x0 + .382, z0)), y:base }, to: { ...placed(pos(x1 - .122, z0)), y:base },
        height, normal: { x:-f.n.x, y:0, z:-f.n.z } }
    };
    // Pivot about the rear edge of the strap, not the middle of its
    // mating face. The latter would cut the fixed neck on the first turn.
    const hinge={...placed(pos(pivotX,strapBack)),y:base},tip={...placed(pos(x1,strapBack)),y:base};
    const direction={x:-f.n.x,y:0,z:-f.n.z},leafWidth=x1-pivotX;
    const moving=parts.filter(p=>/^gate-(stile|rail|diagonal|latch)|^hinge-strap-/.test(p.id));
    for (const p of moving) p.parent='leaf-0';
    const span=keeperX-pivotX,depth=z1+.04-strapBack;
    const maxAngle=terrain.grid ? swingLimit(terrain.height,pos,pivotX,strapBack,base,leafWidth,depth) : 90;
    result.fittings.swing={hinge,direction,maxAngle,span,depth,strapDepth:z0-strapBack};
    const middle=pos(f.l/2),groundY=terrain.height(middle.x,middle.z);
    result.gates=[{id:'gate-0',mode:'single',at:f.l/2,width,position:{...placed(middle),y:groundY},direction,
      lift:base-groundY,clearance:result.diagnostics.minimumGroundGapM,clearWidth:0,maxAngle,
      leaves:[{id:'leaf-0',width:leafWidth,hinge,tip,angle:0,partIds:moving.map(p=>p.id)}]}];
  }
  return result;
}

// Use the same height snapshot as the static joinery. Include the rear
// face of 24 mm boards and the front edge of the applied diagonal.
function swingLimit(ground,pos,x,z,base,length,depth){
  const along=Math.ceil(length/.08);
  for(let degree=1;degree<=90;degree++){
    const a=degree*Math.PI/180,c=Math.cos(a),s=Math.sin(a);
    for(let i=0;i<=along;i++){
      const u=length*i/along;
      for(const d of [-.009,.055,depth]){
        const q=pos(x+u*c+d*s,z-u*s+d*c);
        if(ground(q.x,q.z)>base-.01)return degree-1;
      }
    }
  }
  return 90;
}
