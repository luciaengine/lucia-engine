import { beam, up, xyz } from '../crossings/geometry.js'
import { bar, collar, heart, iron, oak, plank, timber, wear } from '../river/parts.js'
import { frame, piece } from '../workshop/mill-parts.js'
import { idsFrom, rad, samples, shift, sides, vector } from './parts.js'

const radius = .309, rod = 1.054, travel = 2.171, rail = .571, pin = .043
const journalZ = .513, crankZ = .813

export function sawPose(s, turn) {
  const horizontal = radius * Math.cos(turn), height = radius * Math.sin(turn)
  const along = Math.sqrt(rod*rod-horizontal*horizontal)
  const top = shift(s.pivot,up,height)
  const crank = top.clone().addScaledVector(up.clone().cross(s.axis),horizontal)
  return { crank:xyz(crank), pin:xyz(top.addScaledVector(up,-along)), angle:-Math.asin(horizontal/rod)/rad }
}

// A fixed length pitman has a square brass-lined eye at each end. The
// crank pin rotates with the shaft and the crosshead pin runs in a guide.
function pitman(f,s) {
  const {m,v,density} = f, first=m.plan.parts.length
  const a=vector(s.crank), b=vector(s.pin), y=b.clone().sub(a).normalize()
  const e=y.clone().cross(v), half=.083, n=density(24,16,8)
  const profile = inside => samples(n,i=>{
    const c=Math.cos(2*Math.PI*i/n), d=Math.sin(2*Math.PI*i/n)
    const w=inside ? pin/Math.cos(Math.PI/n) : half/Math.max(Math.abs(c),Math.abs(d))
    return [c*w,d*w]
  })
  s.eyes = [a,b].map(center=>collar(m,'pitman-eye','metal',0x907451,frame(center,e,y,v),
    profile(false),profile(true),-.059,.059).id)
  const x = a.clone().addScaledVector(y,half), X=b.clone().addScaledVector(y,-half)
  timber(m,'pitman',x,X,.118,.123,v,plank)
  if (m.plan.detail!=='low') for(const [i,p] of [a,b].entries()) for(const side of sides) {
    const u=p.clone().addScaledVector(v,.065*side)
    const at = d => u.clone().addScaledVector(y,(i?-1:1)*d)
    beam(m,'pitman-band','metal',iron,at(.058),at(.226),.012,.059,{across:v})
    if(m.full)bar(m,'pitman-key',at(.178).addScaledVector(v,.006*side),at(.178).addScaledVector(v,.019*side),.034)
  }
  s.rodIds=idsFrom(m,first)
}

function sash(f,s,z) {
  const {m,p,v,u,density,board} = f, a=s.pin.y-f.base, b=a+travel
  const first=m.plan.parts.length
  bar(m,'sash-pin',p(0,a,z-journalZ-.117),p(0,a,z-.097),pin*2,'metal',iron,{},16)
  for(const y of [a,b]) {
    board('sash-rail',-.635,y,.635,y,z,.194,.194,oak)
    for(const dir of sides) {
      if(m.plan.detail!=='low') {
        bar(m,'sash-peg',p(dir*.472,y,z-.11),p(dir*.472,y,z+.113),.044,'wood',wear)
        bar(m,'blade-bolt',p(dir*.067,y,z-.099),p(dir*.067,y,z+.107),.031)
      }
    }
  }
  for(const dir of sides)
    board('sash-stile',dir*rail,a+.097,dir*rail,b-.097,z,.194,.128,heart)
  const low=a+.236, high=b-.236
  for(const [lo,hi] of [[a+.097,low],[high,b-.097]])
    beam(m,'blade-socket','metal',iron,p(0,lo,z),p(0,hi,z),.181,.065,{across:v})
  beam(m,'saw-blade','metal',0x7d7970,p(0,low,z-.022),p(0,high,z-.022),.137,.019,{across:v,bevel:.001})
  const teeth=density(44,30,17), pitch=(high-low)/teeth
  const face=frame(p(0,low,z+.0465),v,up,u.clone().negate())
  for(let i=0;i<teeth;i++) {
    const h=i*pitch+.004
    piece(m,'saw-tooth','metal',0xa6977f,face,[[0,h],[.041,h-.003],[0,h+pitch*.85]],.0095,-.0095)
  }
  s.sashIds=idsFrom(m,first)
}

function guides(f,s,z) {
  const {m,p,board,tie,foot} = f, top = 3.369, bed=1.428
  const beds=[z-.247,z+.759]
  s.guides=[]
  for(const dir of sides) {
    const x=dir*.772
    for(const d of beds) foot(dir*.879,d,.774,.499)
    tie('saw-sole',dir*.879,.091,z-.46,z+.995,.619,.182)
    board('guide-post',x,.182,x,top,z,.251,.206,heart)
    const a=dir*.652
    const lining = board('slide-lining',a,.187,a,top,z,.194,.034,wear)
    s.guides.push({id:lining.id,from:xyz(p(.635*dir,.187,z)),to:xyz(p(.635*dir,top,z))})
    for(const d of sides) {
      const t=z+.117*d
      board('guide-cheek',dir*.611,.187,dir*.611,top,t,.04,.116,plank)
      if (m.full) for (const y of [.36,1.66,3.051])
        bar(m,'guide-peg',p(.649*dir,y,t+.02*d),p(.649*dir,y,t+.031*d),.019,'wood',heart)
    }
    for(const d of beds) board('saw-post',dir*1.028,.182,dir*1.028,bed-.316,d,.147,.147)
    tie('saw-table',dir*.259,bed-.044,z-.354,z+.974,.434,.088,plank)
    tie('saw-runner',dir*.259,bed-.139,z-.354,z+.974,.137,.102,heart)
    tie('feed-fence',dir*.406,bed+.041,z+.163,z+.942,.071,.082,oak)
    if(m.full) for(const d of [.248,.814])
      bar(m,'fence-pin',p(dir*.406,bed+.082,z+d),p(dir*.406,bed+.095,z+d),.027)
    if(m.plan.detail !== 'low') for(const d of sides) {
      const h=top-.232, a=z+d*.132
      beam(m,'lintel-strap','metal',iron,p(x,h,a),p(x,top+.155,a),.077,.013,{across:f.u})
      for(const y of [h+.073,top+.105])
        bar(m,'lintel-bolt',p(x,y,z),p(x,y,a+d*.022),.032)
    }
  }
  for(const d of beds) board('saw-bearer',-1.189,bed-.253,1.189,bed-.253,d,.153,.126)
  board('saw-lintel',-1.014,top+.092,1.014,top+.092,z,.251,.184)
}

export function frameSaw(f, drive, shaft, y, z) {
  const {v,p} = f
  const s = {pivot:xyz(p(0,y,z-journalZ)),axis:xyz(v),radius,rod,pinRadius:pin}
  Object.assign(s,sawPose(s,shaft.angle*rad))
  const face = z - crankZ
  drive.drum('crank-disc',.401,face-.086,face+.086,oak)
  drive.drum('crank-rim',.385,face+.086,face+.114,iron,'metal')
  const n = f.density(24,16,10)
  const cap=drive.disc(pin*Math.cos(Math.PI/n),n).map(([x,y])=>[x+radius,y])
  drive.part('crank-pin','metal',iron,cap,0,face+.114,z-journalZ+.119)
  if (f.m.plan.detail!=='low')
    drive.part('crank-weight','metal',0x5d5148,
      [[-.34,-.13],[-.241,-.242],[-.154,-.146],[-.154,.146],[-.241,.242],[-.34,.13]],0,face+.114,face+.17)
  pitman(f,s)
  sash(f,s,z)
  guides(f,s,z)
  return s
}
