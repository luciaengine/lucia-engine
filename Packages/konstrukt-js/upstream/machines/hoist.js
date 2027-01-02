import { CatmullRomCurve3 } from 'three'
import { beam, strand, up, xyz } from '../crossings/geometry.js'
import { bar, heart, iron, measure, oak, plank, wear } from '../river/parts.js'
import { box } from '../workshop/mill-parts.js'
import { halfBarrel, liftLimit, rigLine } from './line.js'
import { idsFrom, sides, spindle, vector } from './parts.js'

const ironwork = 0x56493a

// Two cheek beams support each end of the fixed pulley pins. The running
// faces leave the full rope diameter clear between the wooden flanges.
function sheave(f, h, pulley, rails, cheeks, half) {
  const {m,u,v} = f, {pivot,radius:r} = pulley, p = vector(pivot)
  const {drum,part,disc} = spindle(f,pulley), w = h.line.diameter / 2 + .006
  drum('sheave-groove',r - h.line.diameter/2,-w,w,heart)
  pulley.bearings=[]
  for(const [i,s] of sides.entries()) {
    const d = s*(w+.025)
    drum('sheave-flange',r+.032,Math.min(d,s*w),Math.max(d,s*w),oak)
    drum('sheave-journal',.038,Math.min(d,s*half),Math.max(d,s*half),iron,'metal',12)
    if (m.full) for (let k=0;k<4;k++) {
      const t = d+s*.007
      part('sheave-peg','wood',wear,disc(.012,6).map(([x,y])=>[x+r*.69,y]),
        k*Math.PI/2,Math.min(t,d),Math.max(t,d))
    }
    const position = p.clone().addScaledVector(v,s*half)
    const plate = cheeks[i]
    pulley.bearings.push({ id:plate.id, position:xyz(position) })
    if (!rails) continue
    const a = p.clone().addScaledVector(v,s*(half+.167))
    const b = a.clone().addScaledVector(v,s*.038)
    beam(m,'jib-strap','metal',iron,a.clone().addScaledVector(u,-.151),a.clone().addScaledVector(u,.151),
      .014,.153,{across:v})
    bar(m,'jib-pin',a,b,.092,'metal',iron,{},12)
    if (m.full) for (const dir of sides) {
      const head = a.clone().addScaledVector(u,dir*.121)
      bar(m,'jib-rivet',head,head.clone().addScaledVector(v,s*.017),.029)
    }
  }
}

function hook(f,h) {
  const {m,u,v} = f, start = m.plan.parts.length
  const block = vector(h.block), offset = h.lower ? .345 : .084
  const point = (x,y,z=0) => block.clone().addScaledVector(u,x).addScaledVector(up,-y).addScaledVector(v,z)
  let cheeks
  if (h.lower) {
    cheeks = sides.map(s => {
      const a = s*.082
      const plate = beam(m,'hook-cheek','wood',plank,point(0,-.116,a),point(0,.353,a),.046,.147,{across:v})
      if(m.plan.detail !== 'low') {
        beam(m,'cheek-strap','metal',iron,point(0,-.094,s*.111),point(0,.353,s*.111),.012,.067,{across:v})
        for(const y of [0,.291]) bar(m,'hook-pin',point(0,y,s*.117),point(0,y,s*.132),.058)
      }
      return plate
    })
    // The flat underside bears on the full head of the swivel,
    // including when the cheeks and pins use distance geometry.
    beam(m,'hook-bar','metal',iron,point(0,offset-.042,-.059),point(0,offset-.042,.059),
      .107,.084,{across:u,bevel:.007})
  } else bar(m,'rope-ferrule',point(0,0),point(0,offset),.069)
  bar(m,'hook-swivel',point(0,offset),point(0,offset+.074),.087,'metal',ironwork,{},12)
  const scale = h.lower ? 1 : .776, d = offset+.074
  const arc = [[0,0],[0,.063],[-.086,.164],[-.091,.219],[-.048,.276],[.044,.292],
    [.124,.25],[.152,.18],[.126,.115]]
  const path = new CatmullRomCurve3(arc.map(([x,y])=>point(scale*x,d+scale*y))).getPoints(f.density(24,16,10))
  strand(m,'lifting-hook',iron,path,.064*scale,{material:'metal',stripe:false,sides:f.density(10,7,5),
    startSocket:up.clone().negate(),taper:t=>1+.21*Math.sin(Math.PI*t)-.712*Math.max(0,(t-.68)/.32)})
  h.hook = xyz(point(.027*scale,d+.259*scale))
  h.hookIds = idsFrom(m,start)
  if (h.lower) sheave(f,h,h.lower,false,cheeks,.059)
}

// Shaft, lead and head are all measured on the same longitudinal plane.
// The shorter household windlass uses a single fall. The crane returns a
// second fall to the stirrup under the jib.
export function tackle(f, o, {x,y,end,high,low,double,rails}) {
  const {m,p,v} = f
  const radius = double ? .249 : .164, z = 0, pulley = double ? .182 : .136, lower = double ? .213 : 0
  const diameter = double ? .036 : .026, top = high - (double ? .991 : .476)
  low = Math.max(low, top - liftLimit(radius, diameter, double ? 2 : 1))
  const maxLift = top - low
  if (maxLift < .36) throw new RangeError('The ground leaves too little room for the hoist.')
  const lift = measure(o.lift,'lift',0,maxLift,.27*maxLift)
  const head = (x,y,r) => ({ pivot:xyz(p(x,y,z)), radius:r })
  const hookX = end + pulley - lower
  const h = { lift,maxLift,lowY:f.base+low,lowerRadius:lower,drum:{...head(x,y,radius),axis:xyz(v),bearings:[]},
    heel:head(x-radius+pulley,high,pulley),head:head(end,high,pulley) }
  if (double) {
    const a = hookX-lower, b = high-.352
    const ferrule = p(a,b-.107,z)
    h.tie = xyz(ferrule)
    for (const s of sides) {
      const mid = s*.083
      beam(m,'stirrup','metal',iron,p(a,b-.063,mid),p(a,high-.026,mid),.014,.078,{across:v})
    }
    beam(m,'standing-pin','metal',iron,p(a,b,-.076),p(a,b,.076),.079,.064,{across:f.u,bevel:.006})
    bar(m,'standing-ferrule',ferrule,p(a,b-.032,z),.065)
  }
  rigLine(f,h,diameter)
  sheave(f,h,h.head,true,rails,.09)
  sheave(f,h,h.heel,true,rails,.09)
  hook(f,h)
  const rotor = spindle(f,h.drum), barrel = radius - h.line.diameter/2
  const flats = f.density(32,20,12)
  rotor.drum('winding-drum',barrel,-halfBarrel,halfBarrel,plank,'wood',flats)
  for(const s of sides) {
    const a = halfBarrel*s, b = .354*s
    rotor.drum('drum-cheek',radius+.071,Math.min(a,b),Math.max(a,b),heart)
    if(m.full) for (let i=0;i<8;i++) {
      const c=b+s*.011
      rotor.part('drum-peg','wood',wear,rotor.disc(.019,8).map(([x,y])=>[x+radius,y]),
        i*Math.PI/4,Math.min(b,c),Math.max(b,c))
    }
  }
  const a = vector(h.rope.ends[0]).sub(h.drum.pivot).dot(v), half = h.line.diameter*.49
  rotor.part('rope-dog','metal',iron,box(barrel*Math.cos(Math.PI/flats),radius+half,0,.066),Math.PI,a-half,a+half)
  return {h,rotor}
}
