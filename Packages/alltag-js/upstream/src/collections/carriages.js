import { signs } from '../geometry.js'
import { TAU, mix, path, curve } from '../skin.js'
import { crafted, block, turned, tone, oak, iron } from '../craft.js'
import { beam, coachBody, underCarriage, coachWheel, carriageLamp, hide, brassTone, tan } from './carriages-parts.js'

const {sin,PI}=Math
const gold=0xc79b4c,claret=0x3e1218,bottle=0x2d4335,ochre=0x86622f,green=0x16281f,yellow=0xc8901c,red=0x6f1a14,drab=0xa8987a

/** Strapped leather case, long side along X. */
function trunk(w,b,id,[x,y,z],[hx,h,hz],color=hide,e=.004) {
  block(w,id,'cloth',color,[[y,hx,hz,x,z],[y+h*.8,hx,hz,x,z],[y+h,hx-.02,hz-.02,x,z]],{cut:.02,wear:.25,dirt:.12})
  for (const s of signs) {
    const X=x+s*hx*.55
    w.sweep(id+'.strap.'+s,'cloth',tan,[[X,y+.004,z+hz+e],[X,y+h*.8,z+hz+e],[X,y+h+e,z+hz-.02],[X,y+h+e,z-hz+.02],[X,y+h*.8,z-hz-e],[X,y+.004,z-hz-e]],[.018,.003],{normal:[1,0,0],n:w.detail(8,6,4)})
    b.box(id+'.buckle.'+s,'brass',[X,y+h*.55,z+hz+.008],[.046,.036,.008],{color:brassTone,radius:.002})
  }
}
/** Folding iron step below a door. */
function steps(w,b,m) {
  for (const s of signs) {
    const x=s*(m.width-.10)
    for (const q of signs) w.sweep('step.arm.'+s+'.'+q,'steel',iron,[[x-s*.04,m.floor,q*.10],[x+s*.02,m.floor-.12,q*.10],[x+s*.07,m.floor-.20,q*.10]],[.012,.005],{normal:[0,0,1],n:w.detail(8,6,4)})
    beam(w,'step.'+s,[x+s*.10,m.floor-.20,-.14],[x+s*.10,m.floor-.20,.14],[.13,.016],{side:[1,0,0],color:hide,name:'rubber',rough:0})
  }
}
/** Padded bench with a curved back, seen from both sides. */
function bench(w,b,id,[x,y,z],hw,d,back,color=hide) {
  block(w,id+'.board','lacquer',hide,[[y-.10,hw-.02,d*.92,x,z],[y-.07,hw,d,x,z]],{cut:.01})
  block(w,id+'.pad','cloth',color,[[y-.07,hw-.01,d-.01,x,z],[y-.05,hw,d,x,z],[y-.02,hw,d,x,z],[y,hw-.03,d-.03,x,z]],{cut:.03,wear:.2})
  const n=w.detail(24,12,6)
  for (const [k,o] of [['front',0],['rear',.035]]) w.skin(id+'.back.'+k,k==='rear'?'lacquer':'cloth',k==='rear'?hide:color,n,w.detail(4,2,1),(u,v)=>{
    const a=mix(-1,1,u),q=Math.abs(a)**3
    return [x+a*(hw+o*.5)*(1+.03*v),y-.07+v*back*(1-.38*q),z-d-.04*v-o+.42*d*2*q*(1-.2*v),a*hw/.28,v*back/.28,1]
  },{reverse:k==='rear',wear:.12})
  w.sweep(id+'.rail','lacquer',hide,path(n,t=>{const a=mix(-1,1,t),q=Math.abs(a)**3;return [x+a*(hw+.010)*1.03,y-.07+back*(1-.38*q),z-d-.057+.42*d*2*q*.8]}),.020,{n:w.detail(9,6,4)})
}

const emitters={
  travellingCoach(w,b,m) {
    const [R]=m.radii,[za,zb]=m.axles
    underCarriage(w,b,m,{paint:red,line:gold,rim:red})
    coachBody(w,b,m,{paint:claret,line:gold,lining:drab,seats:[[-.60,1],[.60,-1]],roofRise:.038})
    // The front bed turns about the kingpin under the fixed upper beam.
    b.rod('kingpin','steel',[0,.60,zb],[0,R+.14,zb],.031,{color:iron})
    b.rod('pole.pin','steel',[-.043,.945,m.pole-.035],[.043,.945,m.pole-.035],.007,{rig:'steer',color:iron})
    for (const s of signs) for (const y of [m.belt+.02,m.roof-.16]) {
      const x=s*(m.width+.004)
      b.rod('door.hinge.'+s+'.'+y,'brass',[x,y-.051,m.door],[x,y+.051,m.door],.013,{color:brassTone})
    }
    b.rod('door.rose','brass',[-.011,m.belt-m.floor-.125,-2*m.door+.055],[.003,m.belt-m.floor-.125,-2*m.door+.055],.022,{rig:'door',color:brassTone})
    steps(w,b,m)
    // Driver's box over the fore-carriage: boot, irons, footboard, seat.
    block(w,'boot.front','lacquer',claret,[[.99,.33,.20,0,1.36],[1.03,.35,.23,0,1.36],[1.44,.36,.25,0,1.36],[1.46,.34,.23,0,1.36]],{cut:.03,wear:.08})
    for (const s of signs) {
      w.sweep('box.iron.'+s,'steel',iron,curve([[s*.41,R+.14,zb],[s*.42,1.10,1.44],[s*.42,1.45,1.48],[s*.42,1.70,1.42]],w.detail(14,7,4)),.015,{n:w.detail(9,6,4)})
      w.sweep('box.stay.'+s,'steel',iron,curve([[s*.32,.98,1.46],[s*.40,1.08,1.74],[s*.40,1.30,1.98]],w.detail(12,6,3)),.014,{n:w.detail(9,6,4)})
      beam(w,'box.bearer.'+s,[s*.30,.93,zb-.05],[s*.30,.98,1.60],[.05,.07],{name:'lacquer',color:red,rough:0})
    }
    beam(w,'footboard',[0,1.08,1.66],[0,1.36,2.06],[.86,.026],{side:[1,0,0],name:'lacquer',color:hide,rough:0,cut:.006})
    beam(w,'toeboard',[-.43,1.385,2.07],[.43,1.385,2.07],[.05,.03],{name:'lacquer',color:hide,rough:0})
    block(w,'box.riser','lacquer',claret,[[1.45,.30,.18,0,1.40],[1.70,.40,.20,0,1.46]],{cut:.03})
    bench(w,b,'box.seat',[0,1.80,1.50],.46,.21,.20)
    // Rear boot with a servants' seat.
    block(w,'boot.rear','lacquer',claret,[[.96,.33,.21,0,-1.40],[1.00,.35,.24,0,-1.40],[1.42,.36,.25,0,-1.40],[1.44,.34,.23,0,-1.40]],{cut:.03,wear:.08})
    for (const s of signs) {
      w.sweep('rumble.iron.'+s,'steel',iron,curve([[s*.38,R+.14,za],[s*.39,1.05,-1.50],[s*.39,1.526,-1.46]],w.detail(12,6,3)),.014,{n:w.detail(9,6,4)})
      beam(w,'boot.bearer.'+s,[s*.30,.935,za+.05],[s*.30,.935,-1.62],[.05,.07],{name:'lacquer',color:red,rough:0})
      beam(w,'boot.block.'+s,[s*.30,R+.12,za],[s*.30,.914,za],[.056,.06],{name:'lacquer',color:red,rough:0})
    }
    bench(w,b,'rumble.seat',[0,1.62,-1.38],.44,.20,.34)
    // Load the cases on a level rack above the cambered leather roof.
    const H=m.roof,deck=H+.080
    for (const s of signs) {
      b.box('rack.runner.'+s,'steel',[s*.44,H+.049,0],[.032,.022,1.56],{color:iron})
      for (const z of [-.61,0,.61])
        b.box('rack.foot.'+s+'.'+z,'steel',[s*.44,H+.030,z],[.045,.021,.05],{color:iron})
    }
    for (let i=-5;i<=5;i++)
      b.box('rack.slat.'+i,'wood',[0,deck-.01,.144*i],[1.046,.020,.128],{color:0x502e20})
    trunk(w,b,'imperial.rear',[0,deck,-.36],[.47,.202,.33],hide,.0028)
    trunk(w,b,'imperial.front',[0,deck,.36],[.47,.162,.31],0x2b1d15,.0028)
    const rail=t=>{const a=t*TAU,q=v=>Math.sign(v)*Math.abs(v)**.20;return [.516*q(Math.cos(a)),H+.15,.77*q(sin(a))]}
    w.sweep('roof.rail','steel',iron,path(w.detail(64,32,16),rail),.009,{n:w.detail(10,6,4),closed:true})
    for (let i=0;i<8;i++) {
      const [x,y,z]=rail(i/8)
      b.rod('rack.post.'+i,'steel',[x,deck,z],[x,y,z],.009,{color:iron})
      if (!b.far) b.rod('rack.socket.'+i,'brass',[x,deck,z],[x,deck+.022,z],.014,{color:brassTone})
    }
    for (const s of signs) carriageLamp(w,b,'lamp.'+s,[s*.715,1.62,.86],s,s*.59)
  },
  berlinCoach(w,b,m) {
    const [R]=m.radii,[za,zb]=m.axles,o={name:'lacquer',color:ochre,rough:0,wear:.14,dirt:.3}
    underCarriage(w,b,m,{paint:ochre,line:claret,rim:ochre})
    coachBody(w,b,m,{paint:bottle,upper:bottle,top:hide,line:gold,lining:drab,seats:[[-.56,1],[.56,-1]]})
    // Turned knobs on the corners of the leather roof.
    for (const x of signs) for (const z of signs) turned(w,'knob.'+x+'.'+z,'brass',brassTone,[[.026,0],[.030,.008],[.012,.022],[.012,.034],[.030,.056],[.034,.078],[.022,.100],[.008,.112],[0,.128]],{at:[x*(m.width-.07),m.roof+.025,z*(m.half-.07)],n:w.detail(18,11,6)})
    // The driver sits on a board between four posts over the fore-carriage.
    const [,seat,zs]=m.box
    for (const s of signs) {
      w.sweep('box.post.'+s,'lacquer',ochre,curve([[s*.40,R+.12,zb+.02],[s*.41,1.06,zb+.10],[s*.42,1.30,zb+.02],[s*.42,seat-.10,zs-.10]],w.detail(16,8,4)),t=>[mix(.030,.022,t),mix(.040,.028,t)],{n:w.detail(10,7,4),normal:[1,0,0],wear:.12})
      w.sweep('box.front.'+s,'lacquer',ochre,curve([[s*.40,R+.12,zb+.04],[s*.41,1.02,zb+.30],[s*.42,1.28,zs+.22],[s*.42,seat-.10,zs+.14]],w.detail(16,8,4)),t=>[mix(.028,.020,t),mix(.036,.026,t)],{n:w.detail(10,7,4),normal:[1,0,0],wear:.12})
      w.sweep('foot.iron.'+s,'steel',iron,curve([[s*.40,1.00,zb+.27],[s*.40,1.02,1.80],[s*.40,1.16,2.02]],w.detail(12,6,3)),.014,{n:w.detail(9,6,4)})
    }
    beam(w,'box.bar',[-.42,1.02,zb+.29],[.42,1.02,zb+.29],[.045,.050],o)
    beam(w,'footboard',[0,1.03,1.68],[0,1.23,2.06],[.84,.028],{side:[1,0,0],color:tone(w,5,oak),rough:0,cut:.006})
    beam(w,'seat.board',[-.46,seat-.095,zs],[.46,seat-.095,zs],[.040,.40],{...o,side:[0,1,0]})
    block(w,'seat.cushion','cloth',claret,[[seat-.075,.43,.18,0,zs],[seat-.05,.45,.20,0,zs],[seat-.015,.45,.20,0,zs],[seat,.42,.17,0,zs]],{cut:.03,wear:.2})
    // A platform for footmen behind, with two loops to hold on to.
    for (const s of signs) {
      beam(w,'platform.bearer.'+s,[s*.30,.915,za+.05],[s*.30,.915,-1.62],[.05,.06],o)
      w.sweep('hold.'+s,'cloth',tan,curve([[s*.30,1.66,-m.half-.012],[s*.29,1.46,-m.half-.05],[s*.24,1.42,-m.half-.055],[s*.19,1.46,-m.half-.05],[s*.18,1.66,-m.half-.012]],w.detail(16,9,5)),[.004,.016],{n:w.detail(7,5,4),normal:[0,0,1]})
    }
    for (let j=0;j<3;j++) beam(w,'platform.'+j,[-.42,.965,-1.60+j*.125],[.42,.965,-1.60+j*.125],[.030,.115],{side:[0,1,0],color:tone(w,j+8,oak),key:j+8,rough:0})
  },
  postChaise(w,b,m) {
    const [R]=m.radii,[za,zb]=m.axles
    underCarriage(w,b,m,{paint:hide,line:0x20160e,rim:yellow})
    coachBody(w,b,m,{paint:yellow,line:0x8f6a2a,lining:0x5f6f86,seats:[[-.36,1]]})
    steps(w,b,m)
    // Luggage platforms before and behind the body.
    for (const [i,[z,d]] of [[zb+.13,.20],[za-.14,.22]].entries()) {
      for (const s of signs) beam(w,'platform.bearer.'+i+'.'+s,[s*.30,R+.185,z-d],[s*.30,R+.185,z+d],[.05,.05],{name:'lacquer',color:hide,rough:0})
      for (let j=0;j<4;j++) beam(w,'platform.slat.'+i+'.'+j,[-.37,R+.222,z-d+.05+j*(2*d-.1)/3],[.37,R+.222,z-d+.05+j*(2*d-.1)/3],[.085,.022],{color:tone(w,i*4+j,oak),key:i*4+j,rough:0})
    }
    trunk(w,b,'trunk.rear',[0,R+.234,za-.14],[.34,.32,.21]);trunk(w,b,'trunk.front',[0,R+.234,zb+.13],[.32,.24,.18],0x4a2f1c)
    for (const s of signs) carriageLamp(w,b,'lamp.'+s,[s*.675,1.56,.57],s,s*.55)
  },
  travellingGig(w,b,m) {
    const R=m.radius,T=m.track,[sx,sy]=m.shaft,o={name:'lacquer',color:green,rough:0,wear:.12,dirt:.3},n=w.detail(10,7,4)
    w.rig='wheels'
    for (const s of signs) coachWheel(w,'wheel.'+s,[s*T,0,0],R,s,{spokes:12,paint:0x8c2a1c,line:gold,width:.036})
    w.rig='fixed'
    beam(w,'axle',[-T+.05,R,0],[T-.05,R,0],[.045,.05],{...o,cut:.01})
    // Bent shafts run from the rear cross bar to the tips.
    for (const s of signs) {
      w.sweep('shaft.'+s,'lacquer',green,curve([[s*.36,.90,-.72],[s*.37,.90,0],[s*.37,.88,.55],[s*.34,.93,1.10],[s*sx,.99,1.75],[s*sx*.98,sy,m.tip]],w.detail(30,16,8)),t=>mix(.026,.015,t),{n,wear:.12})
      turned(w,'shaft.tip.'+s,'brass',brassTone,[[.017,m.tip-.045],[.018,m.tip-.01],[0,m.tip]],{at:[s*sx*.98,sy,0],axis:'z',n:w.detail(14,8,5)})
      // Elliptic side springs between axle and shaft.
      for (let j=0;j<w.detail(3,2,1);j++) w.sweep('spring.'+s+'.'+j,'steel',0x34332f,curve([[s*.45,.86-j*.010,-.50+j*.13],[s*.45,R+.055-j*.010,-.12],[s*.45,R+.045-j*.010,0],[s*.45,R+.055-j*.010,.12],[s*.45,.86-j*.010,.50-j*.13]],w.detail(18,10,6)),[.005,.022],{n:w.detail(8,6,4),normal:[0,1,0]})
      for (const z of signs) w.sweep('shackle.'+s+'.'+z,'steel',iron,[[s*.45,.86,z*.50],[s*.42,.885,z*.50],[s*.375,.89,z*.50]],.010,{n:w.detail(8,6,4)})
      b.box('clip.'+s,'steel',[s*.45,R+.018,0],[.055,.085,.075],{color:iron,radius:.004})
    }
    for (const [i,z] of [-.70,-.36,.60,.98].entries()) beam(w,'bar.'+i,[-.365,.895+(i===3?.005:0),z],[.365,.895+(i===3?.005:0),z],[.042,.045],{...o,key:i})
    // Boot, floor, dash and seat.
    block(w,'boot','lacquer',green,[[.92,.35,.25,0,-.20],[.95,.36,.27,0,-.20],[1.04,.44,.27,0,-.18]],{cut:.02})
    beam(w,'floor',[0,.925,.06],[0,.925,.62],[.74,.022],{side:[1,0,0],color:tone(w,3,oak),rough:0})
    w.skin('dash','rubber',hide,w.detail(12,6,2),w.detail(8,4,2),(u,v)=>[mix(-.37,.37,u)*(1+.06*v),.93+.40*v-.03*(2*u-1)**4*v,.62+.10*v+.12*v*v,u*2,v,1],{reverse:true})
    w.skin('dash.rear','rubber',hide,w.detail(12,6,2),w.detail(8,4,2),(u,v)=>[mix(-.37,.37,u)*(1+.06*v),.93+.40*v-.03*(2*u-1)**4*v,.628+.10*v+.12*v*v,u*2,v,1])
    w.sweep('dash.rail','steel',iron,[[-.37,.93,.624],[-.385,1.12,.70],[-.392,1.30,.835],[0,1.332,.846],[.392,1.30,.835],[.385,1.12,.70],[.37,.93,.624]],.009,{n:w.detail(8,6,4)})
    bench(w,b,'seat',[0,m.seat,-.12],.46,.23,.50,0x5a4a34)
    // Wings keep the wheels off coats. The whip socket sits by the dash.
    for (const s of signs) {
      w.sweep('wing.'+s,'rubber',hide,curve([[s*.60,1.17,-.62],[s*.60,1.37,-.32],[s*.60,1.42,0],[s*.60,1.36,.34],[s*.60,1.18,.60]],w.detail(18,9,5)),[.005,.115],{n:w.detail(10,6,4),normal:[0,1,0]})
      for (const z of [-.28,.28]) w.sweep('wing.stay.'+s+'.'+z,'steel',iron,[[s*.42,1.03,z*.7],[s*.52,1.20,z*.9],[s*.56,1.365,z]],.007,{n:w.detail(7,5,4)})
      w.sweep('tread.arm.'+s,'steel',iron,[[s*.37,.88,.44],[s*.40,.70,.46],[s*.43,.52,.48]],.010,{n:w.detail(8,6,4)})
      beam(w,'tread.'+s,[s*.36,.515,.48],[s*.52,.515,.48],[.11,.014],{name:'steel',color:iron,rough:0})
    }
    turned(w,'socket','rubber',hide,[[.014,.98],[.018,.99],[.022,1.22],[.026,1.23],[.018,1.232]],{at:[.41,0,.60],n:w.detail(14,8,5)})
    w.sweep('whip','wood',0x4b3320,[[.41,1.0,.60],[.42,1.40,.63],[.44,1.90,.72]],t=>mix(.009,.004,t),{n:w.detail(8,6,4)})
    w.rig='prop'
    beam(w,'prop',[0,.89,.98],[0,0,.98],[.036,.036],{name:'lacquer',color:green,rough:0,taper:.8})
  },
}
export function emit(b,plan) {
  emitters[plan.kind](crafted(b),b,plan.measures)
}
