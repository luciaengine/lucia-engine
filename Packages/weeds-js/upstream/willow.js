import { Color, Float32BufferAttribute, Vector3 } from 'three'
import { build, stream } from './branching.js'

const radial = (a, r, y) => new Vector3(Math.cos(a) * r, y, Math.sin(a) * r)
const up = new Vector3(0, 1, 0)
function batch() {
  const pos = [], nor = [], uv = [], col = [], sway = []
  return {
    add(p, n, c, t = 0, phase = 0, u = 0, v = 0, lo = t, hi = t) {
      pos.push(p.x, p.y, p.z); nor.push(n.x, n.y, n.z); col.push(c.r, c.g, c.b)
      uv.push(u, v); sway.push(t, phase, lo, hi)
    },
    finish() {
      return build(pos, nor, uv, col).setAttribute('willowSway', new Float32BufferAttribute(sway, 4))
    }
  }
}

// Keep the blade bases and summer colours. Reversible growth never moves a bud.
const seasons = ['spring','summer','autumn','winter']
function calendar(leaves, bases, season, bladeCount) {
  leaves.userData.species='willow'
  const { position, color } = leaves.attributes, summer = color.array.slice(), rest = position.array.slice()
  const gold = new Color(0xffad1a), lime = new Color(0xa5d733)
  leaves.computeBoundingBox(); leaves.computeBoundingSphere()
  function setSeason(value) {
    const s = typeof value === 'string' ? seasons.indexOf(value) : value
    if (!(s >= 0 && s <= 4 && Number.isFinite(s))) throw new RangeError('Expected spring through winter or 0 to 4')
    const size = s < 1 ? .68 + .32*s : s < 2 ? 1 : s < 3 ? 3-s : .68*(s-3)
    const tint = s < 1 || s > 3 ? lime : gold, mix = s < 1 ? .68*(1-s) : s > 3 ? .68 : Math.min(.86, s-1)
    const bloom = Math.max(0,1-Math.min(s,4-s)*1.8)*Math.min(1,size*3)
    leaves.setDrawRange(0, bloom ? position.count : size ? bladeCount : 0)
    for (let i = 0; i < position.count; i++) {
      const j = i*3, b = bases[i], k = mix * (.52 + summer[j+1]*.92)
      if (i>=bladeCount) {
        position.setXYZ(i,b.x+(rest[j]-b.x)*bloom,b.y+(rest[j+1]-b.y)*bloom,b.z+(rest[j+2]-b.z)*bloom)
        continue
      }
      position.setXYZ(i, b.x+(rest[j]-b.x)*size, b.y+(rest[j+1]-b.y)*size, b.z+(rest[j+2]-b.z)*size)
      color.setXYZ(i, summer[j]*(1-mix)+tint.r*k, summer[j+1]*(1-mix)+tint.g*k, summer[j+2]*(1-mix)+tint.b*k)
    }
    position.needsUpdate = color.needsUpdate = true
  }
  setSeason(season)
  return setSeason
}

export function willow({ seed, detail, trunk, crown, centre, rods, spread, girth = .54, height, leaf, green, bark, density, season = 1 }) {
  const level = ['close','full','mid','low','far'].indexOf(detail)
  if (level < 0) throw new RangeError('Unknown tree detail: ' + detail)
  const poll = rods !== undefined, far = level === 4, r = stream(seed*7919+13)
  const wood = batch(), leaves = batch(), bases = [], brown = new Color(bark), twig = new Color(0x746630)
  const flowers = []
  let nodes = 0
  // Transport the section along each limb. Longitudinal furrows deepen towards the foot.
  function limb(path, radius, sides, rough = 0, phase = 0, moving = false, offset = 0) {
    let last, axis = new Vector3(1,0,0)
    nodes += path.length
    for (let j = 0; j < path.length; j++) {
      const p = path[j], t = j/(path.length-1), d = path[Math.min(j+1,path.length-1)].clone().sub(path[Math.max(0,j-1)]).normalize()
      if (Math.abs(axis.dot(d)) > .99) axis = new Vector3(0,0,1)
      const cross = d.clone().cross(axis).normalize(), ring = []
      axis = cross.clone().cross(d)
      for (let i = 0; i < sides; i++) {
        const a = i*2*Math.PI/sides + rough*.09*Math.sin(t*5+seed)
        const n = axis.clone().multiplyScalar(Math.cos(a)).addScaledVector(cross,Math.sin(a))
        const groove = rough*(.5+.5*Math.cos(a*Math.min(11,Math.floor(sides/3))+t*3+1.6*Math.sin(a*3+5*t)))**3
        const q = p.clone().addScaledVector(n,radius(t)*(1-.18*groove+.07*rough*Math.sin(3*a+seed)))
        const c = (moving ? twig : brown).clone().multiplyScalar((moving?.81+.19*t:1.26-.26*t)*(1-.65*groove))
        ring.push(() => wood.add(q,n,c,moving ? offset+(1-offset)*t : 0,phase,i/sides,rough ? t : -1))
      }
      if (last) for (let i = 0; i < sides; i++) {
        const k = (i+1)%sides
        last[i](); last[k](); ring[i](); ring[i](); last[k](); ring[k]()
      }
      last = ring
    }
  }
  const steps = (n, fn) => Array.from({length:n+1}, (_,i) => fn(i/n))
  const lean = r()*6.28, stem = t => radial(lean,trunk*(.35*t+.034*Math.sin(t*4)),trunk*t-.09*(1-t))
  const head = stem(1), thick = t => girth*(1+.43*(1-t)**5+(poll?.71*t**5:-.29*t+.16*t**5))
  // One continuous surface from the tips of the buttresses to the fork.
  // Place the rings horizontally so a leaning bole never cuts across its foot.
  const sides = [240,112,48,20,6][level], rows = [82,40,16,8,3][level]
  const rings = []
  for (let j=0;j<=rows;j++) {
    const t = (j/rows)**1.22, centre = stem(t), ring = []
    for (let i=0;i<sides;i++) {
      const a = i*2*Math.PI/sides, u = a-lean
      const root = (.5+.5*Math.cos(7*u+.93*Math.sin(3*u)+.56*Math.sin(5*t)))**(4+10*(1-t)**9)
      const flare = (1-t)**10*root*(1.52+.8*Math.sin(4*u))
      const twist = a+.054*Math.sin(6*t+4*a)+.021*Math.sin(14*t-7*a)+.008*Math.sin(32*t+3*a)
      const grain = (poll?26:36)*twist+1.6*Math.sin(11*a+seed+3*t)+.64*Math.cos(17*a-5*t)
      const split = 23*twist+2.6*Math.sin(5*a+7*t-seed)
      const seam = (.5+.5*Math.sin(grain))**2
      const cleft = (.5+.5*Math.sin(split))**6
      const furrow = Math.max(seam,.86*cleft)*(.82+.18*Math.sin(t*21+7*u))
      let relief = flare+.058*Math.sin(5*u+2*t)+.052*Math.cos(3*u-3*t)
      if(level<3)relief -= (.078*furrow+.029*cleft)*Math.min(1,girth/.36)
      for (let k=0;k<5;k++) {
        const d = 2-2*Math.cos(u-2.4*k), h = (t-.26-.14*k)*trunk/girth
        relief += (.15+.09*Math.sin(k*9))*Math.exp(-12*d-2.8*h*h)
      }
      // A split on the tension side opens into the trunk. Warp the lip
      // along the grain so the callus and its recess share every edge.
      const dy = (t-(poll?.46:.59))*trunk/girth
      const wound = 2+2*Math.cos(u+.39+.16*dy+.044*Math.sin(dy*6+seed))
      const rim = wound*15+dy*dy*1.64+.11*Math.sin(19*a+dy)
      const hollow = level<3 ? 1/(1+Math.exp(12*(rim-.61))) : 0
      relief += .13*Math.exp(-4*(rim-1)**2)-.49*hollow
      if (poll) relief += (.06+.16*Math.cos(6*u+1.6*Math.sin(3*u)))*t**4
      const crownRise = far ? 0 : poll ? t**12 : t**10
      const q = centre.clone().add(radial(a,(thick(t)+girth*relief)*(1-(poll?.84:.48)*crownRise),girth*crownRise*(poll?.79+.18*Math.sin(6*u):1.05+.31*Math.sin(3*u))))
      const c = brown.clone().multiplyScalar((1.43+.22*t)*(1-.76*furrow)*(1-.92*hollow))
      ring.push({q,c})
    }
    rings.push(ring)
  }
  nodes += rows+1
  for (let j=0;j<=rows;j++) for (let i=0;i<sides;i++) {
    const k = (i+1)%sides, ring = rings[j], v = ring[i]
    const vertical = rings[Math.min(rows,j+1)][i].q.clone().sub(rings[Math.max(0,j-1)][i].q)
    const across = ring[k].q.clone().sub(ring[(i+sides-1)%sides].q)
    v.n = vertical.cross(across).normalize()
  }
  for (let j=0;j<rows;j++) for (let i=0;i<sides;i++) {
    const k = (i+1)%sides, a = rings[j], b = rings[j+1]
    for (const v of [a[i],b[i],a[k],a[k],b[i],b[k]]) wood.add(v.q,v.n,v.c,0,0,1,1)
  }
  // Roll the cambium back over the old cut. A dark inner wall surrounds
  // exposed heartwood, with the deepest cuts facing away from the crown.
  function scar(p, size, a, hollow, tilt) {
    const axis = radial(a,1,tilt).normalize(), side = radial(a+Math.PI/2,1,0)
    const rise = axis.clone().cross(side)
    const profile = [[-.87,.55,.72],[-.5,.92,.79],[-.1,1,.85],[.23,.94,.98],
      [.44,.8,1.18],[.5,.66,1.34],[.44,.54,1.12],[.33,.49,.54],
      [hollow?-.16:.3,.42,hollow?.09:.93],[.27,.34,hollow?.05:.62],[.27,.29,hollow?.05:.85],
      [.25,.19,hollow?.05:.55],[.25,.13,hollow?.05:.78],[.22,.001,hollow?.04:.43]]
    const n = [36,24,12,8][level]
    const path = profile.map(([h,w,tone],j)=>{
      const ring = []
      for(let i=0;i<n;i++){
        const u = i*2*Math.PI/n, d = side.clone().multiplyScalar(Math.cos(u)).addScaledVector(rise,1.16*Math.sin(u))
        const warp = .105*Math.sin(3*u+a)+.054*Math.cos(7*u-2*a)+.035*Math.sin(u*11+seed)
        const q = p.clone().addScaledVector(axis,size*(h+w*warp)).addScaledVector(d,size*w*(1+warp))
        const normal = d.normalize().multiplyScalar(Math.cos(j*.34)).addScaledVector(axis,Math.sin(j*.34)).normalize()
        if(j>7)normal.copy(axis)
        const c = (j>6 ? new Color(0x71533a) : brown.clone()).multiplyScalar(tone)
        ring.push(()=>wood.add(q,normal,c,0,0,0,j>6?-1:1))
      }
      return ring
    })
    for(let j=1;j<path.length;j++)for(let i=0;i<n;i++){
      const k=(i+1)%n, last=path[j-1], ring=path[j]
      last[i]();last[k]();ring[i]();ring[i]();last[k]();ring[k]()
    }
  }
  if (!far) {
    if(poll) scar(head,girth*1.42,lean,true,6)
    for (let k=0;k<2;k++) {
      const t=.4+.29*k, a=lean+2.4*(k+1)
      scar(stem(t).add(radial(a,thick(t)*1.03,0)),girth*(.27+.085*k),a,k===1,.42)
    }
  }
  function shoot(base, angle, reach, length, id, age = 1, phase = id*2.4, offset = 0) {
    const rng = stream(seed*1301+id*71), count = offset ? (level<2?3:2) : [14,10,7,5,2][level]
    const path = steps(count,t => base.clone().add(radial(angle,reach*(poll?t*(1.28-.28*t):1-(1-t)**(4.5+1.4*Math.sin(phase))),
      poll?length*t:length*((.18+.13*Math.cos(phase))*t*(1-t)-t**1.52))).add(radial(angle+1.57,(.11+.12*Math.sin(phase))*t*Math.sin(phase+t*8),0)))
    limb(path,t => (.009*age*(1-t)+.002)*[1,1,1.25,1.7,2][level],level?3:5,0,phase,true,offset)
    // Older rods carry short laterals. Their first ring inherits the parent bend.
    if (poll && !far && age > 1) {
      const forks = (age-1)*6
      for (let k=0;k<forks;k++) {
        const j = Math.round(count*(.29+.58*k/forks))
        shoot(path[j],angle+k*2.4,.28+.16*Math.sin(k+id),length*(.34-.15*j/count),1000+id*16+k,1,phase,j/count)
      }
    }
    const scale = [1,1,1.65,2.32,4][level], n = Math.round(length*density*(poll?49:32)/(scale*scale))
    for (let i=0;i<n;i++) {
      const t = (poll?.22:0)+(poll?.78:1)*(i+rng())/n, j = Math.floor(t*count)
      const b = path[j].clone().lerp(path[j+1],t*count-j), a = phase+i*2.4+rng()*.42
      const l = leaf[0]*scale*rng.range(.74,1.12)*(1-.33*t**5), w = leaf[1]*scale*.44*(1-.32*t**4)
      const end = b.clone().add(radial(a,.74,poll?rng.range(-.45,.8):rng.range(-.93,-.33)).setLength(l))
      const mid = b.clone().lerp(end,.42).addScaledVector(up,l*.08), side = radial(a+1.57,w,w*rng.range(-.54,.54))
      const left = mid.clone().sub(side), right = mid.clone().add(side)
      const c = new Color(rng.pick(green)).multiplyScalar(.81+.38*t+.22*Math.sin(phase))
      // Interpolate the same endpoint displacements as the stem under this bud.
      const lo = offset+(1-offset)*j/count, hi = offset+(1-offset)*(j+1)/count
      if (level<=1 && i%24===6 && id%3===0) flowers.push({b,a,t:offset+(1-offset)*t,phase,lo,hi})
      let ridge = b, prior = b
      function face(x,y,z) {
        const normal = y.clone().sub(x).cross(z.clone().sub(x)).normalize()
        for (const p of [x,y,z]) {
          const across = p===b || p===end || p===ridge || p===prior ? 0 : 1
          const along = level===0 ? Math.min(1,p.distanceTo(b)/l) : 0
          leaves.add(p,normal,c,offset+(1-offset)*t,phase,across,along,lo,hi)
          bases.push(b)
        }
      }
      if (!level && (poll || b.y < 3.4)) {
        let previous = b, l0 = b, r0 = b
        for (let k=1;k<=4;k++) {
          const u = k/4, bulge = Math.sin(u*Math.PI)
          const axis = b.clone().lerp(end,u).addScaledVector(up,l*.072*bulge)
          const l1 = axis.clone().addScaledVector(side,-bulge)
          const r1 = axis.clone().addScaledVector(side,bulge)
          axis.y += w*.27*bulge
          prior = previous; ridge = axis
          if (k>1) { face(previous,r0,axis); face(l0,previous,axis) }
          if (k<4) { face(axis,r0,r1); face(l0,axis,l1) }
          previous=axis; l0=l1; r0=r1
        }
      } else if (level<4) { face(b,right,left); face(left,right,end) }
      else face(b,right.clone().lerp(end,.35).add(side),left.clone().lerp(end,.35).sub(side))
    }
  }
  if (poll) {
    const cuts = []
    for(let i=0;i<8;i++){
      const a=lean+i*Math.PI/4+.17*Math.sin(seed+3*i)
      const size=girth*(.58+.29*Math.cos(i*2.7+seed)+.25*Math.sin(i)**2)
      const tilt=.24+.39*Math.sin(seed+i*6.9)
      const cut=head.clone().add(radial(a,girth*(1.52+.19*Math.sin(i)),girth*(-.17+.46*Math.cos(i*5))))
      if(!far)scar(cut,size,a,i%3===0,tilt)
      cuts.push({a,cut,size})
    }
    for (let i=0;i<rods;i++) {
      const {a:axis,cut,size}=cuts[i%cuts.length]
      const a = axis+r.range(-.56,.56), q = Math.sqrt((i+.5)/rods), age = 1+Math.floor(r()*3)
      const base = cut.clone().add(radial(axis,-size*.34,size*.47)).add(radial(a+1.57,size*.34*Math.sin(i*2.4),0))
      const len = (height-trunk)*(.49+.17*age)*r.range(.87,1.03)*(1-.13*q)
      const reach = len*q*spread*r.range(.71,1.52)
      if (!far || i%2===0) shoot(far ? head : base,a,reach,len,i,age)
    }
  } else {
    // Three leaders split at different heights. Secondary limbs depart
    // from rings along those leaders, never all from one point at the top.
    const leaders = []
    const form = stream(seed*913+7)
    for (let i=0;i<3;i++) {
      const a=lean+i*2.094+form.range(-.24,.24), start=stem(.62+.095*i)
      const length=trunk*form.range(1.12,1.58), spread=form.range(.59,1.24)
      const path=steps(10,t=>start.clone().add(radial(a,spread*(.025+t**1.36),length*t))
        .add(radial(a+1.57,.14*Math.sin(t*5+i)*t,0)))
      limb(far?[path[0],path[5],path[10]]:path,t=>girth*(.57-.35*t)*(.23+.77*Math.min(1,t*5)),[32,18,10,6,4][level],.53)
      leaders.push({a,path})
    }
    for (let i=0;i<8;i++) {
      const leader=leaders[i%3], start=leader.path[i<3?10:i<6?7:5]
      const a=leader.a+(i<3?.05:i<6?-.89:.8)+r.range(-.27,.27)
      const reach=crown[0]*r.range(.31,.74)
      const rise=centre+crown[1]*(i<3?.75:i<6?.59:.31)-start.y-reach*.39
      const curl=form.range(-.45,.54)
      const arm=steps(8,t=>start.clone().add(radial(a,reach*t**1.23,rise*(1-(1-t)**1.92)))
        .add(radial(a+1.57,curl*Math.sin(t*4.4),.12*Math.sin(t*7))))
      limb(far ? [start,arm[4],arm[8]] : arm,t=>.122*(1-t)**1.5+.036,level<2?14:5,.5)
      for (let j=0;j<7;j++) {
        const start = arm[j===6?8:3+j%5], dir = a+r.range(-1.85,1.85), out = r.range(1.02,2.14), lift = r.range(.48,1.59)
        const bow=form.range(.14,.66), sweep=form.range(-.46,.46)
        const branch = steps(8,t=>start.clone().add(radial(dir,out*t,lift*(1-(1-t)**2.4)-bow*t**3))
          .add(radial(dir+1.57,sweep*t*t,0)))
        if (!far) limb(branch,t=>.068-.055*t,level<2?7:3)
        for (let k=0;k<12;k++) {
          const base = branch[2+2*(k%4)], bearing = dir+r.range(-1.9,1.9), width = r.range(.38,1.43), len = (base.y-.22)*r.range(.16,.99)
          const phase = r()*6.28
          if (!far) {
            shoot(base,bearing,width,len,i*100+j*12+k,1,phase)
            if((k%3===0 || k===7) && j!==2) {
              const fork = branch[k===7?8:1+k%7]
              shoot(fork,bearing+.73,width*.71,len*.59,2000+i*100+j*12+k,1,phase+.81)
            }
          }
          else if (density && k<4) {
            // Four bent, tapering sprays follow real whip bearings. Vary their
            // roll and drop independently so no common lower edge survives.
            const b = k===0 ? start : base
            const mid = base.clone().add(radial(bearing,width*.68,.04-.48*Math.cos(phase)**2))
            const tip = base.clone().add(radial(bearing,width, -Math.min(base.y-.18,len*1.04)))
            const side = radial(phase,.285*Math.sqrt(density),.43*Math.sin(phase))
            const left = mid.clone().sub(side), right = mid.clone().add(side)
            const c = new Color(green[(i+j+k)%green.length])
            for (const p of [b,left,right,left,tip,right]) {
              const f = p===tip?1:p===b?0:.15
              leaves.add(p,radial(bearing,.49,.87),c,f,phase,p===left?-1:p===right?1:0,-1-f)
              bases.push(b)
            }
          }
        }
      }
    }
  }
  // Catkins share the leaf draw and the motion of the bud they emerge from.
  // Store them last so summer and autumn can stop at the last blade.
  const bladeCount = bases.length
  for (const {b,a,t,phase,lo,hi} of flowers) {
    const axis = radial(a,.62,.78), cross = radial(a+Math.PI/2,1,0), other = axis.clone().cross(cross)
    const n = level ? 3 : 6, length = .044+.012*Math.sin(phase+a)
    let last
    for (let j=0;j<=4;j++) {
      const row = [], centre = b.clone().addScaledVector(axis,length*j/4)
      for (let k=0;k<n;k++) {
        const u=k*2*Math.PI/n, normal=cross.clone().multiplyScalar(Math.sin(u)).addScaledVector(other,Math.cos(u))
        const p=centre.clone().addScaledVector(normal,[.001,.005,.006,.005,.0004][j])
        const c=new Color(j===0?0x9ca240:0xffdf77).multiplyScalar(.82+.24*Math.cos(k*4+j))
        row.push(()=>{leaves.add(p,normal,c,t,phase,0,0,lo,hi);bases.push(b)})
      }
      if(last)for(let k=0;k<n;k++){
        const l=(k+1)%n
        last[k]();row[k]();row[l]();last[k]();row[l]();last[l]()
      }
      last=row
    }
  }
  const blades = leaves.finish()
  return { wood: wood.finish(), leaves: blades, nodes, setSeason: calendar(blades,bases,season,bladeCount) }
}
