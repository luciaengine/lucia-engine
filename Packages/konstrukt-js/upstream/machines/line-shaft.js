import { random, tau, up, xyz } from '../crossings/geometry.js'
import { bar, gauge, heart, iron, knee, measure, oak, plank, wear } from '../river/parts.js'
import { box, floats, frame } from '../workshop/mill-parts.js'
import { brake, finishMachine, journal, level, samples, sides, spindle, survey } from './parts.js'
import { tripHammer } from './hammer.js'
import { frameSaw } from './frame-saw.js'

export const lineLimits = [8.2,11.8]
const teeth = 40, pins = 10, ratio = teeth / pins, pitch = .86, small = pitch / ratio
const distance = pitch + small, pinRadius = .026, height = 1.673
const radius = 2.281, dip = .324

// Trace a lantern stave in the turning cog's frame and offset its
// epicycloid along the normal. Leave one millimetre for running clearance.
function tooth(f) {
  const count = f.density(9,5,3), a = Math.PI/teeth, r = pinRadius+.001
  const side = samples(count,i=>{
    const t = .042 + .18*i/(count-1), q=(1+ratio)*t, k=(1+ratio/2)*t
    const x = distance*Math.cos(t) - small*Math.cos(q) - r*Math.sin(k)
    const y = -distance*Math.sin(t) + small*Math.sin(q) - r*Math.cos(k)
    return [x*Math.cos(a)-y*Math.sin(a), x*Math.sin(a)+y*Math.cos(a)]
  })
  side.unshift([.816,.039])
  return [...side.map(([x,y])=>[x,-y]),...side.reverse()]
}

function mesh(f, wheel, line, z) {
  const shape=tooth(f), inner=.617, w=Math.PI/teeth
  const c=r=>r*Math.tan(w)
  const rim=[[inner,-c(inner)],[.816,-c(.816)],[.816,c(.816)],[inner,c(inner)]]
  wheel.drum('gear-hub',.207,z-.128,z+.128,heart,'wood',8,true)
  for(let i=0;i<8;i++) {
    const a=i*tau/8
    wheel.part('gear-arm','wood',oak,box(.207,inner,-.046,.046),a,z-.068,z+.068,{grain:a+wheel.turn})
  }
  for(let i=0;i<teeth;i++) {
    const a=i*tau/teeth
    wheel.part('gear-felloe','wood',heart,rim,a,z-.084,z+.084,{grain:a+wheel.turn+Math.PI/2})
    wheel.part('drive-cog','wood',wear,shape,a,z-.072,z+.072,{grain:a+wheel.turn})
    if(f.m.full && i%5===0) for(const s of sides) {
      const t=z+s*.084
      wheel.part('felloe-key','wood',plank,wheel.disc(.023,6).map(([x,y])=>[x+.682,y]),
        a,Math.min(t,t+s*.017),Math.max(t,t+s*.017))
    }
  }
  line.drum('lantern-spindle',.087,z-.106,z+.106,iron,'metal',16)
  for(const s of sides) line.drum('lantern-head',.279,Math.min(z+s*.106,z+s*.17),Math.max(z+s*.106,z+s*.17))
  const n=f.density(18,12,8), stave=line.disc(pinRadius*Math.cos(Math.PI/n),n).map(([x,y])=>[x+small,y])
  for(let i=0;i<pins;i++) line.part('lantern-pin','wood',wear,stave,tau*(i+.5)/pins,z-.106,z+.106,{grain:'n'})
  return {teeth,pins,ratio,pitchRadius:pitch,pinionRadius:small,pinRadius,
    center:xyz(f.p(-distance,height,z)),pinion:xyz(f.p(0,height,z))}
}

function stand(f, z, xs) {
  const {m,p,foot,board} = f, top=height-.36
  const a=xs[0], b=xs.at(-1), plane=f.plane(z)
  board('shaft-sill',a-.608,.093,b+.608,.093,z,.302,.186,heart)
  const cap=board('shaft-cap',a-.694,top+.09,b+.531,top+.09,z,.292,.18)
  for(const x of xs) {
    foot(x,z,.984,.534)
    board('shaft-post',x,.186,x,top,z,.234,.231)
    for (const s of sides) {
      const end=x+s*.1155
      knee(m,'shaft-knee',plane,[x+s*.431,.186],[end,top-.247],.103,.137,
        [s<0?x-.52:end,s<0?end:x+.52,.186,top],plank)
    }
    if (m.full) bar(m,'shaft-key',p(x,top+.083,z-.158),p(x,top+.083,z+.161),.038,'wood',wear)
  }
  return cap
}

function installation(site,o,water,end,width,surveyed) {
  // Cross section x follows the flow. The horizontal line shaft follows
  // the survey. A host may supply the water and bed separately.
  const at=(x,z,y)=>site.at(z,-x,y)
  const f={...site,at,u:site.v.clone().negate(),v:site.u}
  const gaugePoint=at(-distance, -end+1.566, 0)
  const ground=(x,z)=>{
    const p=at(x,z,0)
    return site.ground(p.x,p.z)
  }
  const bank=Math.max(ground(-distance,-end+.545),ground(3,0),ground(-1,end-.4),ground(1,end-.4))
  let bed=-Infinity
  for (let i=-16;i<=16;i++) for(const z of [-width/2,0,width/2]) {
    const x=radius*i/16, arc=radius-Math.sqrt(radius*radius-x*x)
    bed=Math.max(bed,ground(-distance+x,-end+1.566+z)-arc)
  }
  const rise=radius-height-dip
  const waterY=gauge(o,water,gaugePoint,Math.max(bed+dip+.125,bank+.321-rise))
  if (surveyed && bed > waterY-dip-.025) throw new RangeError('The wheel needs clearance above the bed.')
  const base=waterY+rise
  return {...level(f,[],0,base),waterY}
}

export function buildLineShaft(kind, points, o, heightAt, site) {
  const layout=survey(kind,points,o,heightAt,lineLimits,42), end=layout.length/2
  const width=1.19+.106*random(layout.seed+83)
  const f=installation(layout,o,site,end,width,!!heightAt)
  const {m,p,v} = f, a=-end+.545, b=-end+2.475, station=-end+1.566, gear=-end+2.951
  const saw=end-1.024, crank=saw-.813, hammer=(gear+crank)/2-.23
  const angle=measure(o.wheelAngle,'wheelAngle',0,360,0)
  const wheel={pivot:xyz(p(-distance,height,station)),axis:xyz(v),angle,bearings:[],radius,width,dip,paddles:12}
  const shaft={pivot:xyz(p(0,height,gear)),axis:xyz(v),angle:-angle*ratio,bearings:[]}
  const input=spindle(f,wheel,station), line=spindle(f,shaft,gear)
  const first=stand(f,a,[-distance]), common=stand(f,b,[-distance,0])
  for(const [z,cap] of [[a,first],[b,common]]) journal(f,wheel,-distance,height,z,.105,cap)
  const edge=a-.377
  const lock=brake(f,input,-distance,height,edge,o.brake)
  input.drum('mill-gudgeon',.105,edge+.119,a+.183,iron,'metal')
  input.drum('wheel-shaft',.204,a+.183,b-.203,oak,'wood',12,true)
  input.drum('mill-gudgeon',.105,b-.203,gear-.128,iron,'metal')
  input.drum('axle-cap',.13,gear+.128,gear+.179,iron,'metal')
  const board=(role,mat,tint,outline,turn,d,D,info)=>
    input.part(role,mat,tint,outline,turn,station+d,station+D,info)
  floats(board,{wheelRadius:radius,wheelWidth:width,paddles:wheel.paddles,seed:m.plan.seed,
    detail:m.plan.detail},.204,input.turn)
  if(m.full) for(let j=0;j<wheel.paddles;j++) for(const s of sides) {
    const z=station+s*(width/2-.14), angle=j*tau/wheel.paddles
    for(const r of [radius-.35,radius-.143])
      input.part('float-peg','wood',wear,box(r-.022,r+.022,.07,.084),angle,z-.018,z+.018)
  }
  const gears=mesh(f,input,line,gear)
  const bearings=[b,hammer-.784,hammer+.871,crank-.407]
  for(const z of bearings) {
    journal(f,shaft,0,height,z,.083,z===b?common:stand(f,z,[0]))
    line.drum('shaft-journal',.083,z-.176,z+.176,iron,'metal',f.density(28,16,10))
  }
  // Longitudinal sleepers take the thrust between bearing stools.
  // Stop each brace below the orbit of the dogs.
  const brace = frame(p(0,0,0),v,up,f.u.clone().negate())
  for(let i=1;i<bearings.length;i++) {
    const z=bearings[i-1], Z=bearings[i]
    f.tie('shaft-sleeper',0,.093,z+.151,Z-.151,.208,.186,heart)
    const w=Math.min((Z-z-.312)*.38,.496)
    if(w<.234)continue
    for(const dir of sides) {
      const start=dir===1 ? z+.117 : Z-.117
      knee(m,'sleeper-knee',brace,[start,.864],[start+dir*w,.186],.096,.154,
        [z+.117,Z-.117,.186,1.049],oak)
    }
  }
  const portions = [[b+.176,gear-.17],[gear+.17,bearings[1]-.176],
    [bearings[1]+.176,hammer-.226],[hammer+.226,bearings[2]-.176],
    [bearings[2]+.176,bearings[3]-.176],[bearings[3]+.176,crank-.086]]
  for (const [j,[lo,hi]] of portions.entries()) {
    const w=Math.min((hi-lo)*.2,.051)
    line.drum('shaft-ferrule',.143,lo,lo+w,iron,'metal',12)
    line.drum('line-shaft',.13,lo+w,hi-w,j%2?plank:oak,'wood',12,true)
    line.drum('shaft-ferrule',.143,hi-w,hi,iron,'metal',12)
  }
  line.drum('cam-axle',.098,hammer-.14,hammer+.14,iron,'metal')
  const trip=tripHammer(f,line,shaft,height,hammer), sash=frameSaw(f,line,shaft,height,saw)
  m.plan.lineShaft={wheel,shaft,gear:gears,hammer:trip,saw:sash,brake:lock,waterY:f.waterY}
  return finishMachine(f)
}
