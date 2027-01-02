import { beam, random, up, xyz } from '../crossings/geometry.js'
import { cabin } from '../river/house.js'
import { bar, heart, iron, knee, oak, plank, wear } from '../river/parts.js'
import { box, frame, piece } from '../workshop/mill-parts.js'
import { brake, finishMachine, journal, level, sides, survey } from './parts.js'
import { tackle } from './hoist.js'

export const houseLimits = [5.8,8.2]
const floor = 2.612, high = floor + 2.561, axle = floor + 1.073
const legs = 1.573, apron = 1.414, axleZ = .626
const madder = 0x8e4731, board = 0x836044

// An open lower storey carries the loading floor. The front joists
// continue out past the gable on four housed knees.
function loft(f, rear, front, half, posts) {
  const {m,p,tie,foot,plane,u,v} = f
  const head=floor-.478, sill=floor-.252
  for (const x of posts) {
    tie('loft-tie',x,(sill+head)/2,-half,half,.277,sill-head)
    for (const s of sides) {
      const z=legs*s
      foot(x,z,.614,.573)
      f.board('loft-post',x,0,x,head,z,.246,.262,heart)
      const cross=frame(p(x,0,0),v,up,u.clone().negate()), face=legs-.123
      knee(m,'loft-knee',cross,[face*s,head-.93],[.616*s,head],.158,.183,[-face,face,0,head])
      if (m.full) bar(m,'loft-peg',p(x-.153,head-.088,z),p(x+.151,head-.088,z),.044,'wood',wear)
    }
  }
  const a=front+.112
  tie('gallery-bolster',a,.973,-1.774,1.774,.224,.217,oak)
  for(const s of sides) {
    const z=legs*s
    for(const x of [posts[0],posts.at(-1)]) {
      const dir=x===posts[0]?1:-1, d=x+dir*.131
      knee(m,'gallery-knee',plane(z),[d,head-.759],[d+dir*.668,sill],.132,.161,
        [posts[0]+.131,posts.at(-1)-.131,.31,sill])
    }
    for (const k of [axleZ,legs]) {
      const d=k*s
      knee(m,'jetty-brace',plane(d),[a,1.0815],[front+1.173,sill],.151,.155,
        [front,front+apron,1.0815,sill],plank)
      f.board('loft-joist',rear,sill+.096,front+apron,sill+.096,d,.169,.192,oak)
    }
    f.board('loft-joist',rear,sill+.096,front,sill+.096,s*(half-.094),.169,.192,oak)
    bar(m,'gallery-bolt',p(front-.271,.973,z),p(front+.25,.973,z),.051)
  }
  function boards(from,to,w) {
    const n=Math.max(1,Math.ceil((to-from)/f.density(.212,.393,1.362)))
    for(let i=0;i<n;i++) {
      const d=(to-from)/n
      tie('loft-board',from+(i+.5)*d,floor-.03,-w,w,d-.003,.06,i%4===0?wear:plank)
    }
  }
  boards(rear,front,half+.019)
  boards(front,front+apron,1.949)
  const corners=[p(rear,floor,-half),p(front,floor,-half),p(front,floor,half),p(rear,floor,half)]
  m.plan.surfaces.push({id:'loft',role:'deck',points:corners.map(xyz),below:.252})
  const at=(x,z,y)=>p(x+(rear+front)/2,y,z)
  cabin(m,{at,u,v},{length:front-rear,width:2*half,floor,height:2.84,pitch:.794,loft:true})
}

function hood(f,front,end) {
  const {m,p,u,v,tie} = f, cap=high+.394
  const gable=frame(p(0,0,0),v,up,u.clone().negate())
  const low=front+.061, back=front+.386, nose=end+.294
  const strip=(role,s,x,X,d,h,color) => {
    const a=Math.min(0,s*.65), b=Math.max(0,s*.65)
    const y=z=>cap+.354-.75*Math.abs(z)+d
    return piece(m,role,'wood',color,gable,[[a,y(a)],[b,y(b)],[b,y(b)+h],[a,y(a)+h]],
      -x,-X,{grain:Math.atan(-s*.75)})
  }
  for(const x of [back,end-.19]) {
    tie('hood-tie',x,cap-.045,-.472,.472,.119,.09)
    piece(m,'hood-gable','wood',oak,gable,[[-.472,cap],[.472,cap],[0,cap+.354]],-x+.03,-x-.03)
    for (const s of sides) {
      f.board('hood-post',x,high+.139,x,cap-.09,s*.17,.118,.119)
      strip('hood-rafter',s,x-.052,x+.052,0,.099,heart)
    }
  }
  for(const s of sides) {
    const n=f.density(13,8,2)
    for(let i=0;i<n;i++) {
      const w=(nose-low)/n, x=low+i*w
      strip('hood-board',s,x,x+w,.099,.037,i%4===2?heart:board)
    }
    strip('hood-bargeboard',s,nose,nose+.041,-.031,.176,madder)
  }
}

function hanger(f, front, half, end) {
  const {m,p,u,tie} = f, gap=(2*half-.14)/6-.07, level=high-.139
  tie('jib-lintel',front-.07,level-.096,-gap,gap,.14,.192,heart)
  tie('jib-bolster',front+.088,floor+1.667,-gap-.133,gap+.133,.176,.177)
  const inside=front-.976
  tie('jib-anchor',inside,level-.098,-half+.14,half-.14,.181,.196)
  for(const s of sides) {
    const z=s*(gap+.07)
    bar(m,'bolster-bolt',p(front-.164,floor+1.662,z),p(front+.205,floor+1.662,z),.053)
    f.board('anchor-post',inside,floor,inside,level-.196,s*(half-.23),.18,.181)
    const n=f.density(6,4,1), w=.692/n
    for(let i=0;i<n;i++) {
      const d=gap+.169+w*(i+.5)
      f.board('loading-shutter',front+.031,floor+.063,front+.031,level-.31,d*s,w-.004,.062,
        i%2 ? 0x7b402b : madder)
    }
    for(const y of [floor+.305,level-.527]) {
      const a=p(front+.071,y,s*(gap+.043)), b=p(front+.071,y,s*(gap+.832))
      beam(m,'shutter-hinge','metal',iron,a,b,.018,.062,{across:u})
      const z=s*(gap+.043)
      beam(m,'hinge-block','metal',iron,p(front,y-.068,z),p(front+.071,y-.068,z),.077,.052,{across:f.v})
      bar(m,'hinge-pintle',a.clone().addScaledVector(up,-.093),a.clone().addScaledVector(up,.053),.039)
      if(m.full) for(const t of [.18,.52,.89]) {
        const c=a.clone().lerp(b,t)
        bar(m,'hinge-nail',c,c.clone().addScaledVector(u,.024),.026)
      }
    }
  }
  hood(f,front,end)
  return sides.map(s=>{
    const z=s*.17
    knee(m,'hoist-strut',f.plane(z),[front+.083,floor+1.7555],[end-.338,level],
      .119,.126,[front,end-.188,floor+1.7555,level],oak)
    return f.board('hoist-rail',front-1.159,high,end+.176,high,z,.16,.278,plank)
  })
}

export function buildHouseHoist(kind, points, o, heightAt) {
  const site=survey(kind,points,o,heightAt,houseLimits,158)
  const rear=-site.length/2, front=site.length/2-2.553, end=front+2.248, x=front+.733
  const half=2.245+.146*random(site.seed+65)
  const posts=[rear+.142,front-.131]
  if(front-rear>4.46)posts.splice(1,0,(front+rear)/2)
  const f=level(site,posts.flatMap(x=>sides.map(s=>[x,legs*s])),.42)
  loft(f,rear,front,half,posts)
  const rails=hanger(f,front,half,end)
  const low=f.bed(end+.136,0)-f.base+.793
  const {h,rotor}=tackle(f,o,{x,y:axle,end,high,low,double:false,rails})
  for(const s of sides) {
    const z=s*axleZ
    f.board('winch-sill',x-.706,floor+.066,x+.606,floor+.066,z,.268,.132,heart)
    f.board('winch-post',x,floor+.132,x,axle-.36,z,.219,.205)
    const cap=f.board('winch-cap',x-.694,axle-.27,x+.523,axle-.27,z,.292,.18)
    journal(f,h.drum,x,axle,z,.094,cap)
    for(const a of sides) {
      const d=x+a*.1025
      knee(f.m,'winch-knee',f.plane(z),[x+a*.431,floor+.132],[d,axle-.491],.088,.143,
        [a<0?x-.564:d,a<0?d:x+.525,floor+.132,axle-.36],plank)
    }
    rotor.drum('winch-hub',.135,Math.min(s*.354,s*.45),Math.max(s*.354,s*.45),oak)
  }
  const edge=-axleZ-.377
  rotor.drum('winch-axle',.094,edge+.119,-.45,iron,'metal',16)
  rotor.drum('winch-axle',.094,.45,.946,iron,'metal',16)
  rotor.part('crank-arm','metal',iron,box(-.092,.423,-.049,.049),0,.946,1.029)
  rotor.part('winch-grip','wood',wear,rotor.disc(.038,10).map(([x,y])=>[.373+x,y]),0,1.029,1.388,{grain:'n'})
  h.brake=brake(f,rotor,x,axle,edge,o.brake)
  h.landing=xyz(f.p(front,floor,0))
  f.m.plan[kind]=h
  return finishMachine(f)
}
