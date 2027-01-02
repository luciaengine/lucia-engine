import { Color, Vector3 } from 'three';
import { dimension, hash } from './solid.js';
import { endSupport } from './joints.js';

const stones = { limestone: 0xdcd1bb, sandstone: 0xc9977b, travertine: 0xe7cd9e };
const distance = (a, b) => Math.hypot(a.x - b.x, a.z - b.z);
const level = (p, y) => ({ x: p.x, y, z: p.z });
const unit = (a, b, d) => ({ x: (b.x - a.x) / d, z: (b.z - a.z) / d });
const flat = (p, d, x, y, z) => new Vector3(p.x + d.x*x - d.z*z, y, p.z + d.z*x + d.x*z);

function settings(o, width, height) {
  const { style = 'turned', stone = 'limestone', spheres = true } = o;
  if (!['turned', 'panel'].includes(style)) throw new RangeError('Choose turned or panel infill.');
  if (!Object.hasOwn(stones, stone)) throw new RangeError('Choose limestone, sandstone or travertine.');
  if (typeof spheres !== 'boolean') throw new TypeError('Expected spheres to be a boolean.');
  return { style, stone, spheres, width, height, bay: dimension(o.bay, 2.45, 1.2, 4),
    spacing: dimension(o.spacing, .25, .18, .42), bays: [] };
}

function chord(a, b) {
  const length = distance(a, b);
  if (length < .14) throw new RangeError('Leave room for the pier or widen the bend.');
  const d = unit(a,b,length);
  return { a, b, length, d, at: (x,y,z) => flat(a,d,x,y,z) };
}

// Solid rails span straight chords. Shorten bays on bends so the stonework
// follows the prepared path without inheriting every tiny pointer movement.
function groundBays(site, spec) {
  const { plan, at, ground } = site;
  const { width, bay, height } = spec;
  const sections = [];
  plan.footings = [];
  const first = at(0), datum = ground(first), step = height * .08;
  function fit(start, end, a, b) {
    const mid = (start + end)/2, p = at(mid);
    const bends = t => {
      const q=at(start+(end-start)*t);
      return Math.hypot(q.x-a.x-(b.x-a.x)*t,q.z-a.z-(b.z-a.z)*t)>Math.max(.125,width*.8);
    };
    if (end-start > 1.1 && [.25,.5,.75].some(bends)) {
      fit(start, mid, a, p);
      fit(mid, end, p, b);
      return;
    }
    const span = chord(a,b);
    let low = Infinity, high = -Infinity;
    const n = Math.max(2,Math.ceil(span.length/.2));
    for (let i=0;i<=n;i++) for (const z of [-width/2,0,width/2]) {
      const q = span.at(span.length*i/n,0,z), y = ground(q);
      low = Math.min(low,y);
      high = Math.max(high,y);
    }
    span.base = datum + Math.ceil((high-datum)/step - 1e-8)*step;
    span.bottom = low-.08;
    sections.push(span);
  }
  const n = Math.max(plan.closed ? 5 : 1,Math.round(plan.length/bay));
  for (let i=0;i<n;i++) {
    const a=plan.length*i/n, b=plan.length*(i+1)/n;
    fit(a,b,at(a),i===n-1 && plan.closed ? first : at(b));
  }
  return sections;
}

// The wall supplies finished, level bearing chords. Joining adjacent caps is
// allowed only when the whole plinth stays inside their available shoulders.
export function crownSpans(crowns, bay, width=.2) {
  if (!crowns?.length || !Number.isFinite(bay) || bay<.14 || !(width>0)) {
    throw new RangeError('A parapet needs a wall crown, a bay length and a bearing width.');
  }
  const spans=[];
  // Divide each level run at the largest departure from its chord. Equal
  // spacing within the resulting runs avoids a short leftover end bay.
  function divide(first,last) {
    const a=crowns[first].from, b=crowns[last].to, length=distance(a,b);
    let split=-1, deviation=1;
    if (length<.14 && first<last) split=Math.floor((first+last)/2);
    else for (let i=first;i<last;i++) {
      const q=crowns[i].to;
      const t=Math.max(0,Math.min(1,((b.x-a.x)*(q.x-a.x)+(b.z-a.z)*(q.z-a.z))/(length*length)));
      const miss=Math.hypot(q.x-a.x-t*(b.x-a.x),q.z-a.z-t*(b.z-a.z));
      const allowance=(Math.min(crowns[i].width,crowns[i+1].width)-width)*.45 + 1e-6;
      if (miss/allowance>deviation) {
        deviation=miss/allowance;
        split=i;
      }
    }
    if (split!==-1) {
      divide(first,split);
      divide(split+1,last);
      return;
    }
    const n=Math.max(1,Math.round(length/bay));
    const at=i=>({ x:a.x+(b.x-a.x)*i/n, y:a.y, z:a.z+(b.z-a.z)*i/n });
    for (let i=0;i<n;i++) spans.push({from:i ? at(i) : a,to:i+1===n ? b : at(i+1)});
  }
  let begin=0;
  for (const [i,c] of crowns.entries()) {
    const {from,to}=c;
    if (![from?.x,from?.y,from?.z,to?.x,to?.y,to?.z,c.width].every(Number.isFinite) ||
        from.y!==to.y || c.width+1e-7<width || distance(from,to)<1e-5 ||
        (i && distance(crowns[i-1].to,from)>1e-6)) {
      throw new RangeError('Provide consecutive, level crown segments wide enough for the plinth.');
    }
    if (i && crowns[i-1].to.y!==from.y) {
      divide(begin,i-1);
      begin=i;
    }
  }
  divide(begin,crowns.length-1);
  return spans;
}

// Every face starts at the same vertex on the next horizontal ring. The
// midpoints on six-sided piers are mitres, shared by both adjoining chords.
function loft(batch, profile, outline, carve) {
  let prev;
  for (const [i,row] of profile.entries()) {
    const ring=outline(...row);
    const cap=!i || i===profile.length-1;
    const center=cap ? ring.reduce((p,q)=>p.add(q),new Vector3()).divideScalar(ring.length) : null;
    for (let j=0;j<ring.length;j++) {
      const k=(j+1)%ring.length;
      if (i && carve && i===5 && j%3!==2) {
        if (j%3===0) carve(prev,ring,j);
      } else if (i) batch.quad(prev[j],ring[j],ring[k],prev[k], row[3] ?? 1);
      if (!i) batch.tri(center,ring[j],ring[k],.76);
      else if (cap) batch.tri(center,ring[k],ring[j]);
    }
    prev=ring;
  }
}

function course(batch, span, start, end, profile) {
  loft(batch,profile,(y,r)=>[
    span.at(start,y,-r),span.at(end,y,-r),span.at(end,y,r),span.at(start,y,r)
  ]);
}

// Relative height, radius and square foot/abacus. The belly and neck use
// smooth circular normals, retaining hard arrises on the square beds.
const turned = [
  [0,.92,1],[.012,1,1],[.072,1,1],[.083,.91,1],[.083,.86],
  [.097,.95],[.115,.96],[.132,.86],[.14,.66],[.163,.58],
  [.192,.59],[.219,.74],[.264,.94],[.308,.99],[.352,.97],
  [.413,.87],[.493,.67],[.574,.54],[.655,.48],[.713,.48],
  [.733,.53],[.748,.68],[.772,.71],[.79,.57],[.814,.59],
  [.84,.73],[.86,.87],[.884,.93],[.896,.86],[.909,.82],
  [.909,.91,1],[.92,1,1],[.989,1,1],[1,.92,1]
];
const simple = [0,2,4,6,9,10,13,16,18,19,21,24,27,30,31,33].map(i=>turned[i]);
// Keep the square beds, foot, belly, neck and head. The narrow decorative
// rings read as one shoulder in the distance.
const distant = [0,2,4,9,13,16,19,22,24,27,30,33].map(i=>turned[i]);

function turning(batch, axis, low, profile, radius, height, point, sphere=false) {
  const count=low ? 8 : 12;
  const directions=Array.from({length:count},(_,j)=>{
    const a=-Math.PI/4 + j*2*Math.PI/count;
    return { x:Math.cos(a), z:Math.sin(a) };
  });
  let prev;
  for (const [i,[t,scale,square]] of profile.entries()) {
    const a=profile[Math.max(0,i-1)], b=profile[Math.min(profile.length-1,i+1)];
    const dy=(b[0]-a[0])*height, dr=(b[1]-a[1])*radius;
    const y=t*height, r=scale*radius;
    const ring=directions.map(({x,z})=>{
      const d=square ? r/Math.max(Math.abs(x),Math.abs(z)) : r;
      const p=point(d*x,y,d*z);
      p.normal=new Vector3(dy*(axis.x*x-axis.z*z),-dr,dy*(axis.z*x+axis.x*z)).normalize();
      if (sphere && t>.57) p.normal.set(axis.x*x*scale-axis.z*z*scale,t-1.5,axis.z*x*scale+axis.x*z*scale).normalize();
      p.tone = sphere ? .94+.06*Math.min(t,1) : .81+.19*Math.min(1,7*t,7*(1-t));
      return p;
    });
    const center=point(0,y,0);
    for(let j=0;j<count;j++) {
      const k=(j+1)%count;
      if (!i) batch.tri(center,ring[j],ring[k]);
      else if (!r) batch.tri(prev[j],ring[j],prev[k],1,1);
      else {
        // The socket meets the underside of a finial at a sharp edge.
        const shoulder=sphere && t>.57 && a[0]<=.57;
        const smooth=!square && !a[2] && !shoulder ? .91 : 0;
        batch.quad(prev[j],ring[j],ring[k],prev[k],1,smooth);
        if (i===profile.length-1) batch.tri(center,ring[k],ring[j]);
      }
    }
    prev=ring;
  }
}

// Carve both sides of each monolithic screen panel. A deep shadow line
// surrounds an inset raised tablet, with the same reveal on the reverse.
function field(batch, span, start, end, lower, upper, depth, low) {
  const size=Math.min(end-start,upper-lower);
  const relief=low ? [[0,1],[.086,1],[.098,.63],[.175,.63],[.181,.86]] :
    [[0,.94],[.009,1],[.078,1],[.087,.93],[.088,.7],[.102,.63],
      [.16,.63],[.169,.68],[.171,.81],[.18,.86]];
  const edges=[];
  for(const sign of [-1,1]) {
    let outer;
    for(const [i,[setback,projection]] of relief.entries()) {
      const t=size*setback, z=sign*depth*projection;
      const ring=[span.at(start+t,lower+t,z), span.at(end-t,lower+t,z),
        span.at(end-t,upper-t,z),span.at(start+t,upper-t,z)];
      const tone=.59+.41*projection;
      if (!outer) edges.push(ring);
      else for(let j=0;j<4;j++) {
        const k=(j+1)%4;
        const face=[outer[j],outer[k],ring[k],ring[j]];
        if(sign<0)face.reverse();
        batch.quad(...face,tone);
      }
      if(i===relief.length-1)batch.quad(...(sign<0 ? ring.reverse() : ring),.98);
      outer=ring;
    }
  }
  for(let j=0;j<4;j++) {
    const k=(j+1)%4;
    batch.quad(edges[0][j],edges[0][k],edges[1][k],edges[1][j],.87);
  }
}

function junction(before, after, spec) {
  const terminal=!before || !after;
  const left=before ?? after, right=after ?? before;
  const a=left.d,b=right.d;
  const dot=1+a.x*b.x+a.z*b.z;
  if (dot<.35) throw new RangeError('Widen the turn to fit the corner pilaster.');
  const miter={ x:-(a.z+b.z)/dot, z:(a.x+b.x)/dot };
  const bend=Math.abs(a.x*b.z-a.z*b.x)/dot;
  const panel=spec.style==='panel';
  const nominal=panel ? Math.min(.13*spec.height,.43*spec.width) : Math.min(.205*spec.height,.66*spec.width);
  const arm=Math.min(Math.min(left.length,right.length)*(terminal ? .17 : .32),
    Math.max(nominal,bend*spec.width*.58));
  if (arm <= bend*spec.width*.54) throw new RangeError('Leave room for the pier at the corner.');
  const origin=!before ? right.at(arm,0,0) : !after ? left.at(left.length-arm,0,0) : after.a;
  const leftEnd=(s,y,t)=>flat(origin,a,-s,y,t);
  const rightEnd=(s,y,t)=>flat(origin,b,s,y,t);
  const middle=(y,t)=>new Vector3(origin.x+miter.x*t,y,origin.z+miter.z*t);
  function shape(y, scale, radius) {
    const x=arm*scale;
    return [
      leftEnd(x,y,-radius),middle(y,-radius),rightEnd(x,y,-radius),
      rightEnd(x,y,radius),middle(y,radius),leftEnd(x,y,radius)
    ];
  }
  // Keep the fill layout on its established seat; the plinth has its own
  // full-width bearing cut so its outside face does not lap the pier.
  return { left,right,arm,shape,bend,origin,seat:arm*(terminal ? 1.88 : .88),
    bearing:arm*(terminal ? 2 : 1) };
}

// Carry a single recessed tablet across the mitre of a turned-stone pier.
// Each reveal shares both its outer perimeter and the six inside edges.
function tablet(batch,shape,r,lower,upper) {
  const loop=(a,b,j)=>[a[j],b[j],b[j+1],b[j+2],a[j+2],a[j+1]];
  return (a,b,j)=>{
    let rim=loop(a,b,j);
    for (const [cut,size,depth,tone] of [[.095,.69,1,1],[.112,.65,.885,.68],[.17,.54,.885,.8],[.185,.51,.952,1]]) {
      const dy=(upper-lower)*cut;
      const inset=loop(shape(lower+dy,size,r*depth),shape(upper-dy,size,r*depth),j);
      for (let i=0;i<6;i++) {
        const k=(i+1)%6;
        batch.quad(rim[i],rim[k],inset[k],inset[i],tone);
      }
      rim=inset;
    }
    batch.quad(rim[0],rim[1],rim[2],rim[5]);
    batch.quad(rim[5],rim[2],rim[3],rim[4]);
  };
}

function pilaster(make, pier, index, spec, low, mounted) {
  const {left,right,arm,shape,origin}=pier;
  const {height:h,width:w,style,spheres}=spec;
  const base=Math.max(left.base,right.base);
  const bottom=mounted ? base : pier.bottom;
  const panel=style==='panel';
  const cap=base+h*(panel ? .934 : .962);
  const end=base+h*(panel ? 1.034 : 1.104);
  const r=w*(panel ? .39 : .46);
  // A stepped wall supports each half of a pilaster at its own elevation.
  // The shim ends at the mitre. No wall callback or buried second post.
  if(mounted && left.base!==right.base) {
    const lo=Math.min(left.base,right.base);
    // Sink each bearing face slightly into its adjoining stone. This gives
    // the joint a real seat without leaving coplanar faces at the crown.
    const embed=Math.min(.002,Math.max(.0005,(base-lo)*.2));
    const indices=left.base<right.base ? [0,1,4,5] : [1,2,3,4];
    loft(make('pier-step',{pier:index,...(pier.jointEnd?{jointEnd:pier.jointEnd,terminalSupport:true}:{}),
      bottomY:lo-embed,topY:base+embed,bearingEmbed:embed},.83),[[lo-embed],[base+embed]], y=>{
      const ring=shape(y,.99,Math.max(.001,w*.5-.004));
      return indices.map(i=>ring[i]);
    });
  }
  const header={pier:index,...(pier.jointEnd?{jointEnd:pier.jointEnd,terminalSupport:true}:{}),position:level(origin,base)};
  const shaft=[
    [bottom,1,w*.5],[base+.104*h,1,w*.5],[base+.13*h,.956,r*1.04],
    [base+.145*h,.956,r*1.04],[base+.16*h,.9,r],
    [cap-.056*h,.9,r],[cap-.04*h,.934,r*1.035],[cap,.934,r*1.035]
  ];
  const post=make('pilaster',{...header,bottomY:bottom,topY:cap});
  const carved=!panel && !low && arm>.125 && pier.bend*r<arm*.4;
  loft(post,shaft,shape,carved && tablet(post,shape,r,shaft[4][0],shaft[5][0]));
  const ledge=w*(panel ? .512 : .59);
  const trim=[
    [cap,.964,r*1.055],[cap+(end-cap)*.22,.975,r*1.08],
    [cap+(end-cap)*.42,1.055,ledge*.948,.78],
    [cap+(end-cap)*.51,1.13,ledge,.86],
    [end-.013*h,1.13,ledge],[end,1.064,ledge*.923]
  ];
  loft(make('pier-cap',{...header,bottomY:cap,topY:end},1.06),low ? [trim[0],trim[3],trim[5]] : trim,shape);
  if(!spheres)return;
  const radius=Math.min(.114*h,.365*w,.76*arm), n=low ? 7 : 12;
  const profile=[[0,.82],[.14,.82],[.225,.53],[.34,.46],[.42,.58],[.54,.59]];
  for(let i=0;i<n;i++) {
    const t=-1.13 + (Math.PI/2+1.13)*i/n;
    profile.push([1.5+Math.sin(t),Math.cos(t)]);
  }
  profile.push([2.5,0]);
  const part=make('finial',{...header,bottomY:end,topY:end+2.5*radius,radius},1.04);
  turning(part,right.d,low,profile,radius,radius,(x,y,z)=>flat(origin,right.d,x,y+end,z),true);
}

function infill(make, span, begin, finish, index, spec, low, compact, jointEnd) {
  const {height:h,width:w,style}=spec;
  const panel=style==='panel';
  const {base,bottom}=span;
  const x0=begin.seat,x1=span.length-finish.seat;
  const plinthStart=begin.bearing,plinthEnd=span.length-finish.bearing;
  const foot=base+h*(panel ? .108 : .175);
  const top=base+h, head=top-h*(panel ? .106 : .148);
  const endData={bay:index,from:level(span.a,base),to:level(span.b,base),...(jointEnd?{jointEnd}:{})};
  const bottomProfile=[
    [bottom,w*.5],[base+.39*(foot-base),w*.5],
    [base+.5*(foot-base),w*.438],[base+.57*(foot-base),w*.432,0,.86],
    [base+.735*(foot-base),w*.432],[foot-.021*h,w*.478],[foot-.009*h,w*.478],[foot,w*.446]
  ];
  const railProfile=[
    [head,w*.356],[head+.24*(top-head),w*.356],
    [head+.3*(top-head),w*.41],[head+.39*(top-head),w*.41,0,.81],
    [head+.51*(top-head),w*.458],[head+.58*(top-head),w*.473],
    [top-.021*h,w*.473],[top-.007*h,w*.45],[top,w*.412]
  ];
  const decimate=p=>low ? [p[0],p[2],p.at(-3),p.at(-1)] : p;
  const plinth=make('plinth',{...endData,bottomY:bottom,topY:foot},.87);
  course(plinth,span,plinthStart,plinthEnd,decimate(bottomProfile));
  const rail=make('handrail',{...endData,bottomY:head,topY:top},1.065);
  course(rail,span,x0,x1,decimate(railProfile));
  const fields={bay:index,...(jointEnd?{jointEnd}:{}),bottomY:foot,topY:head};
  const clear=x1-x0;
  let count;
  if(panel) {
    count=Math.max(1,Math.round(clear/(h*.76)));
    for(let i=0;i<count;i++) {
      const a=x0+clear*i/count,b=x0+clear*(i+1)/count;
      const part=make('recessed-panel',{...fields,from:span.at(a,foot,0),to:span.at(b,foot,0)});
      field(part,span,a,b,foot,head,w*.316,low);
    }
  } else {
    count=Math.max(1,Math.round(clear/Math.max(spec.spacing,h*.16)-.25));
    const pitch=clear/(count+.24);
    const radius=Math.min(.345*w,.087*h,pitch*.386);
    for(let i=0;i<count;i++) {
      const s=x0+pitch*(i+.62);
      const part=make('baluster',{...fields,position:span.at(s,foot,0),radius});
      turning(part,span.d,compact,low ? distant : compact ? simple : turned,radius,head-foot,(x,y,z)=>span.at(s+x,foot+y,z));
    }
  }
  spec.bays.push({from:endData.from,to:endData.to,width:w,count});
}

function assemble(site,spec,bays,mounted) {
  const {plan}=site, low=plan.detail==='low', closed=plan.closed;
  const count=bays.length;
  const piers=Array.from({length:closed ? count : count+1},(_,i)=>
    junction(i ? bays[i-1] : closed ? bays.at(-1) : null,bays[i] ?? null,spec));
  if(!closed) {
    piers[0].jointEnd='start';
    piers.at(-1).jointEnd='end';
  }
  if (!mounted) for (const pier of piers) {
    if(pier.jointEnd&&endSupport(plan,pier.jointEnd)!=='terminal')continue;
    const bed=pier.shape(0,1,spec.width/2).map(p=>level(p,site.ground(p)));
    pier.bottom=Math.min(pier.left.bottom,pier.right.bottom,...bed.map(p=>p.y-.08));
    for(const position of bed) plan.footings.push({position,embed:position.y-pier.bottom});
  }
  let seed=plan.seed;
  const make=(role,fields,scale=1)=>site.member(role,fields,new Color(stones[spec.stone])
    .multiplyScalar(scale*(.946+.108*hash(++seed)/4294967296)));
  piers.forEach((p,i)=>{
    if(p.jointEnd&&endSupport(plan,p.jointEnd)!=='terminal')return;
    pilaster(make,p,i,spec,low,mounted);
  });
  // On large combined walls reserve space for all the rails before selecting
  // the turning profile. Material batches allow 500,000 triangles each.
  const cost=plan.parts.reduce((n,p)=>n+p.triangleCount,0);
  const compact=low || (mounted && cost+count*160+plan.length/spec.spacing*24*turned.length>490000);
  bays.forEach((b,i)=>infill(make,b,piers[i],piers[(i+1)%piers.length],i,spec,low,compact,
    !closed&&i===0?'start':!closed&&i===count-1?'end':undefined));
  plan.balustrade=spec;
}

export function balustrade(site,options={}) {
  const spec=settings(options,site.plan.width,site.plan.height);
  assemble(site,spec,groundBays(site,spec),false);
}

export function parapet(site,options,crowns) {
  const spec=settings(options,dimension(options.width,.34,.22,.58),dimension(options.height,1.08,.68,1.65));
  const bays=crownSpans(crowns,spec.bay,spec.width).map(({from,to})=>{
    const span=chord(from,to);
    span.base=span.bottom=from.y;
    return span;
  });
  assemble(site,spec,bays,true);
}
