import { beam, random, tau, up, xyz } from '../crossings/geometry.js'
import { bar, heart, iron, knee, oak, plank, wear } from '../river/parts.js'
import { box } from '../workshop/mill-parts.js'
import { brake, finishMachine, journal, level, sides, survey } from './parts.js'
import { tackle } from './hoist.js'

export const treadwheelLimits = [6.4,8.6]
const axle = 2.69, upper = 5.771, bearingZ = [-.677,.677,2.38]
const front = bearingZ[2], wheelZ = (front + bearingZ[1])/2
const radius = 2.048, tread = 1.976, rim = 1.807, shaft = .203

// Six spokes bear on six flats. Two iron tyres bind the ends of the boards.
function wheel(f, rotor) {
  const {m,density,seed} = f, {part,turn} = rotor
  const n = 36, step = tau/n, w = Math.PI/n
  const wedge = (a,b,half=w) => [[a,-a*Math.tan(half)],[b,-b*Math.tan(half)],
    [b,b*Math.tan(half)],[a,a*Math.tan(half)]]
  const end = .544, ring = .462
  for (const [a,b] of [[.894,.902],[.97,front-.285],[front-.217,front-.202]])
    rotor.drum('tread-axle',shaft,a,b,heart,'wood',12,true)
  for(const s of sides) {
    const z = wheelZ+s*ring
    for(let i=0;i<6;i++) {
      const t = i*tau/6
      part('tread-spoke','wood',oak,box(shaft,rim,-.088,.088),t,z-.07,z+.07,{grain:t+turn})
      if(m.plan.detail !== 'low') {
        const a = z + s*.07, b = a + s*.023
        for(const x of [shaft+.071,rim-.115])
          part('spoke-pin','wood',wear,rotor.disc(.023,8).map(([X,Y])=>[X+x,Y]),t,Math.min(a,b),Math.max(a,b))
      }
    }
    for(let i=0;i<n;i++) {
      const t = i*step
      part('tread-felloe','wood',i%3 ? heart : oak,wedge(rim,tread),t,z-.07,z+.07,
        {grain:t+turn+Math.PI/2})
      if (m.plan.detail!=='low')
        part('wheel-tyre','metal',iron,wedge(radius,radius+.013),t,z-.029,z+.029)
    }
    if(m.full) for (let i=0;i<6;i++) {
      const t=i*tau/6, a=z+s*.07, b=a+s*.016
      part('spoke-strap','metal',iron,box(rim-.21,rim+.133,-.049,.049),t,Math.min(a,b),Math.max(a,b))
      part('strap-head','metal',iron,rotor.disc(.02,8).map(([X,Y])=>[X+rim+.087,Y]),t,
        Math.min(b,b+s*.013),Math.max(b,b+s*.013))
    }
  }
  for(let i=0;i<n;i++) {
    const t=i*step, wide=end+.029*random(seed+i*51)
    const gap=density(.0016,.001,.0006), [a,b,c,d]=wedge(tread,radius,w-gap)
    const shape=m.full ? [[a[0],a[1]+.016],[a[0]+.012,a[1]],b,c,[d[0]+.012,d[1]],[d[0],d[1]-.016]] : [a,b,c,d]
    part('tread','wood',i%5===1 ? wear : plank,shape,t,wheelZ-wide,wheelZ+wide,
      {grain:'n',tone:.798+.298*random(seed+i*17)})
  }
  for(const z of [.902,front-.285]) rotor.drum('axle-band',shaft+.021,z,z+.068,iron,'metal',16)
}

function horse(f, x, z) {
  const {m,board,p,v} = f, h = axle-.36
  const plane=f.plane(z)
  const cap=board('axle-cap',x-.701,h+.09,x+.701,h+.09,z,.292,.18,heart)
  for(const s of sides) {
    knee(m,'trestle-leg',plane,[x+s*1.126,.238],[x+s*.284,h],.213,.226,
      [x-1.304,x+1.304,.238,h],oak)
    if (m.full) for(const [w,y] of [[1.126,.16],[.284,h+.09]])
      bar(m,'trestle-peg',p(x+s*w,y,z-.16),p(x+s*w,y,z+.168),.047,'wood',wear)
  }
  if(m.plan.detail!=='low') for(const s of sides) {
    const a=1.126-.842*(1.363-.238)/(h-.238)
    beam(m,'trestle-band','metal',iron,p(x-a-.06,1.363,z+s*.12),p(x+a+.06,1.363,z+s*.12),
      .014,.068,{across:v})
    for(const dir of sides)
      bar(m,'trestle-pin',p(x+dir*a,1.363,z+s*.127),p(x+dir*a,1.363,z+s*.151),.042)
  }
  return cap
}

function tower(f,x,end) {
  const {m,board,p,tie,v} = f, level=upper-.139, q=1.518, head=level-.235
  for (const z of bearingZ) board('crane-sill',x-2.067,.119,x+2.067,.119,z,.299,.238,heart)
  for (const s of sides) {
    const a=x+s*1.803
    tie('sole-tie',a,-.123,-.97,front+.302,.311,.246)
    for (const z of [bearingZ[0],front]) f.foot(a,z,.637,.739,-.246)
    const h=x+s*q
    tie('head-tie',h,level-.1175,-.898,.898,.262,.235)
    for (const z of bearingZ.slice(0,2)) {
      board('crane-post',h,.238,h,head,z,.246,.262,oak)
      const plane=f.plane(z)
      const a=h-.131*s
      knee(m,'tower-knee',plane,[a,head-1.167],[a-s*.941,head-.21],.151,.189,
        [Math.min(a,x),Math.max(a,x),head-1.514,head-.21],plank)
      if (m.full) for(const y of [.158,head-.127]) {
        bar(m,'post-key',p(h,y,z-.164),p(h,y,z+.168),.046,'wood',wear)
      }
    }
  }
  for(const z of bearingZ.slice(0,2))
    board('tower-plate',x-q+.131,head-.105,x+q-.131,head-.105,z,.214,.21,heart)
  const y=3.463, b=x+q+.258
  tie('jib-bolster',b,y-.121,-.849,.849,.254,.242,heart)
  for(const s of sides) {
    const z=bearingZ[s>0?1:0]
    bar(m,'bolster-bolt',p(x+q-.145,y-.114,z),p(b+.16,y-.114,z),.052)
    if(m.full) {
      beam(m,'bolster-strap','metal',iron,p(x+q-.094,y-.114,z+s*.13),p(b+.099,y-.114,z+s*.13),
        .014,.079,{across:v})
      for(const a of [x+q-.047,b+.044]) bar(m,'strap-key',p(a,y-.114,z+s*.137),p(a,y-.114,z+s*.158),.037)
    }
  }
  return sides.map(s=>{
    const z=s*.17, rail=board('crane-jib',x-1.867,upper,end+.202,upper,z,.16,.278,plank)
    knee(m,'jib-strut',f.plane(z),[b,y],[end-.64,level],.185,.151,[b-.127,end-.215,y,level],oak)
    if(m.full) for(const a of [x-1.518,x+1.518,end-.64])
      bar(m,'jib-dowel',p(a,upper,z-.092),p(a,upper,z+.094),.039,'wood',wear)
    return rail
  })
}

export function buildTreadwheel(kind, points, o, heightAt) {
  const site=survey(kind,points,o,heightAt,treadwheelLimits,18)
  const x=-site.length/2+2.25, end=site.length/2-.397
  const feet=sides.flatMap(s=>[bearingZ[0],front].map(z=>[x+s*1.803,z]))
  const f=level(site,feet,.523)
  const caps=bearingZ.map(z=>horse(f,x,z))
  const rails=tower(f,x,end)
  const low=Math.max(.645,f.bed(end-.031,0)-f.base+1.047)
  const {h,rotor}=tackle(f,o,{x,y:axle,end,high:upper,low,double:true,rails})
  const edge=bearingZ[0]-.377
  rotor.drum('windlass-axle',.148,bearingZ[0]+.196,-.354)
  rotor.drum('windlass-axle',.148,.354,bearingZ[1]-.196)
  for(const [i,z] of bearingZ.entries()) {
    journal(f,h.drum,x,axle,z,.107,caps[i])
    const a=[edge+.119,z-.196,z-.202][i], b=[z+.196,.894,z+.197][i]
    rotor.drum('windlass-neck',.107,a,b,iron,'metal')
  }
  wheel(f,rotor)
  h.wheel={radius:radius/Math.cos(Math.PI/36),width:1.088,treads:36,
    pivot:xyz(f.p(x,axle,wheelZ)),ratio:1}
  h.brake=brake(f,rotor,x,axle,edge,o.brake)
  f.m.plan[kind]=h
  return finishMachine(f)
}
