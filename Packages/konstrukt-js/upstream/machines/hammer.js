import { beam, up, xyz } from '../crossings/geometry.js'
import { bar, heart, iron, oak, plank, wear } from '../river/parts.js'
import { box } from '../workshop/mill-parts.js'
import { journal, rad, sides, spindle, vector } from './parts.js'

const offset = 1.383, step = .244, tail = .937, nose = 1.636, drop = .338
const throwR = .49, dog = .052, shoe = .105, seat = .14

// The round dog presses on the rounded heel. Solve the triangle from
// the fulcrum to the centres of the two contacting surfaces.
function lift(t) {
  const x = offset - throwR * Math.cos(t), y = throwR * Math.sin(t) - step
  const d = Math.hypot(x, y), c = (d*d + tail*tail - (dog+shoe)**2) / (2*d*tail)
  return c >= 1 ? 0 : Math.max(0, Math.atan2(y,x) + Math.acos(c))
}
function letGo() {
  let a = .44, b = .89
  for (let i=0; i<48; i++) {
    const d = (b-a)/3
    if (lift(a+d) < lift(b-d)) a += d
    else b -= d
  }
  return (a+b)/2
}
const release = letGo(), high = lift(release)

export function hammerPose(h, turn) {
  const t = ((-turn % Math.PI) + Math.PI) % Math.PI
  // After the crest the helve falls clear of the receding dog, then
  // dwells on the anvil until the opposite dog arrives.
  const a = t <= release ? lift(t) : Math.max(0, high * (1 - ((t-release)/.913)**2))
  const out = up.clone().cross(h.axis)
  const point = (x,y) => xyz(vector(h.pivot).addScaledVector(out,x).addScaledVector(up,y))
  const c = Math.cos(a), s = Math.sin(a)
  return {angle:a/rad,phase:!a?'rest':t<=release?'lifting':'falling', heel:point(-tail*c,-tail*s),
    strike:point(nose*c+drop*s,nose*s-drop*c),
    dogs:sides.map(k=>point(-offset+k*throwR*Math.cos(turn),step+k*throwR*Math.sin(turn)))}
}

export function tripHammer(f, drive, shaft, y, z) {
  const {p,m,v,board,foot,density} = f, level = y-step
  const h = {pivot:xyz(p(offset,level,z)),axis:xyz(v),bearings:[],
    anvil:xyz(p(offset+nose,level-drop,z)),dogRadius:dog,heelRadius:shoe}
  Object.assign(h,hammerPose(h,shaft.angle*rad))
  const moving=spindle(f,h)
  for(const s of sides) {
    const station = z+s*.324
    foot(offset,station,.654,.51)
    board('hammer-sill',offset-.427,.085,offset+.427,.085,station,.273,.17)
    board('hammer-post',offset,.17,offset,level-seat-.16,station,.243,.291,heart)
    const cap = board('hammer-cap',offset-.307,level-seat-.08,offset+.307,level-seat-.08,
      station,.261,.16,plank)
    journal(f,h,offset,level,station,.074,cap,seat,.18)
    const lo = z+s*.14, hi = z+s*.214
    const rocker = [[-.578,-.058],[-.512,-.112],[.512,-.112],[.578,-.058],
      [.578,.059],[.512,.112],[-.512,.112],[-.578,.059]]
    drive.part('cam-cheek','wood',oak,rocker,0,Math.min(lo,hi),Math.max(lo,hi),{grain:drive.turn})
    const d=z+s*.226
    drive.drum('cam-hoop',.188,Math.min(d,hi),Math.max(d,hi),iron,'metal',16)
    moving.drum('helve-pin',.074,Math.min(s*.092,s*.471),Math.max(s*.092,s*.471),iron,'metal',16)
  }
  const n=density(28,16,10)
  const disc=(rotor,r)=>rotor.disc(r*Math.cos(Math.PI/n),n)
  for(const a of [0,Math.PI]) {
    const peg=disc(drive,dog).map(([x,y])=>[x+throwR,y])
    drive.part('trip-dog','metal',iron,peg,a,z-.14,z+.14)
    if(m.plan.detail !== 'low') for(const s of sides) {
      const t=z+s*.214
      drive.part('dog-key','wood',wear,drive.disc(.04,8).map(([x,y])=>[x+throwR,y]),a,
        Math.min(t,t+s*.019),Math.max(t,t+s*.019))
    }
  }
  moving.part('hammer-heel','metal',iron,disc(moving,shoe).map(([x,y])=>[x-tail,y]),0,-.092,.092)
  const front=nose-.197
  moving.part('helve','wood',plank,box(-tail+shoe,front,-.096,.096),0,-.092,.092,{grain:h.angle*rad})
  const cheek = [[-.197,-.138],[-.163,-.215],[.147,-.215],[.191,-.158],
    [.191,.103],[.121,.177],[-.139,.177],[-.197,.124]].map(([x,y])=>[nose+x,y])
  moving.part('hammer-head','metal',0x584e42,cheek,0,-.151,.151)
  moving.part('striker','metal',0x7d6e5e,[[nose-.114,-.312],[nose+.114,-.312],
    [nose+.147,-.215],[nose-.147,-.215]],0,-.127,.127)
  moving.part('hammer-face','metal',0xaaa090,box(nose-.114,nose+.114,-drop,-.312),0,-.127,.127)
  moving.part('head-wedge','wood',heart,box(nose+.191,nose+.237,-.064,.066),0,-.094,.094)
  for(const s of sides) {
    const a=s*.151, b=s*.163, c=s*.182
    moving.part('head-eye','metal',iron,moving.disc(.084,8).map(([x,y])=>[x+nose-.029,y]),
      0,Math.min(a,b),Math.max(a,b))
    moving.part('head-rivet','metal',0x827664,moving.disc(.049,8).map(([x,y])=>[x+nose-.029,y]),
      0,Math.min(b,c),Math.max(b,c))
  }
  for(const s of sides) {
    const a=s*.092, b=s*.108
    for(const [x,X] of [[-tail-.02,-tail+.301],[front-.261,front]])
      moving.part('helve-strap','metal',iron,box(x,X,-.062,.062),0,Math.min(a,b),Math.max(a,b))
    if(m.full) for(const x of [-tail,-tail+.232,front-.202,front-.076]) {
      const c=b+s*.014
      moving.part('helve-key','metal',0x756755,moving.disc(.025,8).map(([u,y])=>[x+u,y]),0,Math.min(b,c),Math.max(b,c))
    }
  }
  const x=offset+nose, top=level-drop
  foot(x,z,.783,.802)
  const stump = top-.307
  for(const [a,b] of [[0,.096],[.153,stump-.147],[stump-.081,stump]])
    bar(m,'anvil-stump',p(x,a,z),p(x,b,z),.617,'wood',heart,{},18)
  for(const [a,b] of [[.096,.153],[stump-.147,stump-.081]])
    bar(m,'anvil-band',p(x,a,z),p(x,b,z),.649,'metal',iron,{},18)
  if (m.full) for(const i of sides) for(const j of sides) {
    const a=x+i*.251, d=z+j*.161
    bar(m,'anvil-bolt',p(a,top-.215,d),p(a,top-.19,d),.044)
  }
  for (const [role,w,d,lo,hi,color] of [['anvil-foot',.642,.502,.307,.215,iron],
    ['anvil-waist',.396,.321,.215,.083,iron],['anvil-table',.541,.421,.083,0,0x746a5d]]) {
    const y = top - (lo+hi)/2
    beam(m,role,'metal',color,p(x-w/2,y,z),p(x+w/2,y,z),d,lo-hi,{across:v})
  }
  return h
}
