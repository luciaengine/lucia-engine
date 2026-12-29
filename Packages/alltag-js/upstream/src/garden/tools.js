import { clamp,sample } from '../math.js'
import { bend, circle, signs, slot, profileGrid, paintOf } from '../geometry.js'

const smooth=(a,b,x)=>{
  const t=clamp((x-a)/(b-a))
  return t*t*(3-2*t)
}

function handle(b,plan) {
  const {shaftRadius:r,socket:y}=plan.measures,h=plan.size[1]
  const top=h-.046
  const handWear=(x,y,z)=>Math.exp(-(((y-(h-.19))/.075)**2))*clamp(1.2-Math.hypot(x,z)/(r*2))
  b.lathe('shaft.ash','wood',[[0,y-.014],[r*.89,y-.014],[r,y+.12],[r*.96,h-.35],
    [r*.99,h-.28],[r*1.035,h-.19],[r*1.02,h-.16],[r,h-.075],[0,h-.075]],{n:b.detail(24,12,8),color:0xc29860,
    wear:(x,y,z)=>clamp(.08+.78*handWear(x,y,z)+.13*smooth(h-.38,h-.28,y)),
    dirt:(x,y)=>clamp(.72*(1-smooth(.09,.35,y))+.1)})
  if (plan.kind==='shovel'||plan.kind==='spade') {
    // The top of the opening is the eye point used by the placement anchor.
    const outer=[[-.054,h-.128],[-.055,h-.101],[-.055,h-.069],[-.052,h-.051],
      [-.044,h-.035],[-.031,h-.024],[-.016,h-.018],[0,h-.016],[.016,h-.018],
      [.031,h-.024],[.044,h-.035],[.052,h-.051],[.055,h-.069],[.055,h-.101],[.054,h-.128]]
    const opening=Array.from({length:24},(_,i)=>{
      const a=i*Math.PI*2/24
      return [.034*Math.cos(a),h-.0795+.0335*Math.sin(a)]
    })
    b.plate('shaft.eye','wood',outer,.034,{holes:[opening],bevel:.002,color:0xb18a52,
      wear:(x,y)=>clamp(.18+.55*smooth(h-.11,h-.04,y)),dirt:(x,y)=>clamp(.28*(1-smooth(h-.15,h-.04,y)))})
  } else {
    const outline=slot(.089,2*r).map(([x,y])=>[y,top+x])
    b.plate('shaft.eye','wood',outline,.026,{holes:[circle(.0078,b.detail(20,12,8),0,top)],bevel:.0013,color:0xb18a52,
      wear:(x,y,z)=>clamp(.24+.46*handWear(x,y,z)),dirt:.08})
  }
  if (!b.far) {
    for (const s of signs) {
      b.ring('shaft.ferrule.'+s,'brass',[0,top,.013*s],.0078,.00165,{axis:[0,0,1],n:16,sides:5})
    }
    if (plan.style.repaired) {
      for (let j=0;j<7;j++) b.ring('shaft.mend.'+j,'cloth',[0,h-.283+j*.0034,0],r,.0019,{n:12,sides:5,color:0x9b8054})
    }
  }
  b.lathe('socket.taper','steel',[[.009,y-.066],[.014,y-.057],[r+.002,y+.029],
    [r+.0031,y+.072],[r+.0029,y+.087],[r-.0005,y+.087],[r-.0005,y+.06]],{color:0x62665e,n:b.detail(24,14,8),dirt:.48})
  b.rod('socket.pin','zinc',[0,y+.045,-r-.005],[0,y+.045,r+.005],.0042,{n:10})
  if (!b.far) {
    b.ring('socket.collar','steel',[0,y+.079,0],r+.0029,.0019,{color:0x98998b,n:18})
    for (const s of signs) b.ball('socket.rivet.'+s,'zinc',[0,y+.045,s*(r+.004)], [.0056,.0056,.0028],{n:10})
  }
}
function blade(b,kind) {
  const shovel=kind==='shovel'
  const n=b.detail(24,14,8),w=shovel?.136:.11,h=shovel?.285:.244
  const toeAt=x=>shovel?.097*(Math.abs(x)/w)**2:.011*(Math.abs(x)/w)**8
  function section(t,d) {
    return Array.from({length:n+1},(_,i)=>{
      const u=i/n*2-1
      const x=u*w*(1-.075*t-.045*(1-t)**4)
      const toe=shovel?.097*u*u:.011*u**8
      const y=toe*(1-t)+h*t
      const z=(shovel?.059:.023)*u*u+.017*(1-t)**2-.0075*t+d
      return [x,y,z]
    })
  }
  const front=[0,.036,.16,.37,.67,.91,1].map(t=>section(t,.0016))
  const back=[0,.036,.16,.37,.67,.91,1].map(t=>section(t,-.0016))
  const options={color:0x656963,
    wear:(x,y,z,ny)=>{
      const edge=1-clamp((y-toeAt(x))/.064)
      return clamp(.12+.78*edge+.08*Math.max(0,ny))
    },
    dirt:(x,y)=>clamp(.58*(1-smooth(.025,.20,y))+.12)}
  b.add('blade.face','steel',profileGrid(front,false,false),options)
  b.add('blade.back','steel',profileGrid(back,true,false),options)
  b.add('blade.edge','zinc',profileGrid([back[0],front[0]],false,false),{color:0xc3b7a0,wear:.96})
  b.add('blade.crown','steel',profileGrid([front.at(-1),back.at(-1)],false,false),{...options,wear:.24,dirt:.08})
  for (const i of [0,n]) {
    b.add('blade.side.'+i,'steel',profileGrid([front.map(r=>r[i]),back.map(r=>r[i])],i===n,false),{...options,wear:.36})
  }
  for (const s of signs) {
    const cap=front.at(-1).slice(s<0?0:n/2+2,s<0?n/2-1:undefined)
    b.tube('blade.tread.'+s,'steel',cap,.0055,{color:0x919084,steps:12,wear:.52})
    b.box('blade.step.'+s,'steel',[s*w*.553,h-.002,-.008],[w*.73,.006,.034],{color:0x6e6e60,
      rot:[0,-s*.2,0],radius:.001,wear:(x,y,z,ny)=>clamp(.12+.48*Math.max(0,ny)),dirt:.11})
  }
  const ridge=Array.from({length:8},(_,i)=>{
    const t=i/7,z=.017*(1-t)**2-.0075*t+.0035
    return [0,h*t,z]
  })
  b.tube('blade.spine','steel',ridge,.0038,{color:0x777867,steps:20,wear:.3})
  if (b.near) for (let j=0;j<2;j++) {
    b.rod('blade.fastener.'+j,'zinc',[0,.148+j*.056,-.014],[0,.148+j*.056,.015],.0042,{wear:.28})
  }
}
function rake(b,paint) {
  b.box('rake.head','paint',[0,.088,0],[.466,.022,.021],{color:paint,radius:.003,
    wear:(x,y,z,ny)=>clamp(.18+.28*Math.max(0,ny)+.16*smooth(.072,.084,y)),
    dirt:(x,y,z)=>clamp(.24*(1-smooth(.075,.091,y)))})
  for (const s of signs) b.rod('rake.brace.'+s,'steel',[s*.143,.095,0],[0,.168,0],.005,
    {color:0x52564b,wear:(x,y)=>clamp(.22+.28*smooth(.09,.16,y)),dirt:.22})
  for (let i=0;i<14;i++) {
    const x=(i-6.5)*.034
    const path=[[x,.093,.003],[x,.073,.021],[x,.034,.05],[x,.005,.075]]
    const tipWear=(px,y,z)=>clamp(1-Math.hypot(y,z-.075)/.042)
    const soil=(px,y,z)=>clamp(.62*(1-smooth(.006,.045,y)))
    if (b.far) b.rod('rake.tooth.'+i,'steel',path[0],[x,.001,.075],.005,
      {end:.003,wear:tipWear,dirt:soil})
    else {
      b.tube('rake.tooth.'+i,'steel',path,.0047,{color:0x585646,dirt:soil,wear:tipWear,
        steps:b.detail(9,5,3),sides:b.detail(8,5,4)})
      b.ball('rake.weld.'+i,'steel',[x,.089,.009],.0046,{color:0x55544b,n:6,dirt:.12})
      b.ball('rake.tip.'+i,'steel',path.at(-1),.0042,{color:0x857663,n:6,wear:.88,dirt:.26})
    }
  }
}
function broom(b,plan) {
  b.box('brush.block','wood',[0,.101,0],[.403,.044,.078],{radius:.009,color:0x986434,
    wear:(x,y,z,ny)=>clamp(.12+.52*(1-smooth(.079,.096,y))+.12*Math.max(0,ny)),
    dirt:(x,y)=>clamp(.48*(1-smooth(.079,.115,y)))})
  b.box('brush.socket.plate','steel',[0,.126,0],[.078,.009,.069],{color:0x706b5b,radius:.003,wear:.35})
  for (const s of signs) for (const z of signs) {
    b.ball('brush.socket.rivet.'+s+'.'+z,'zinc',[s*.025,.132,z*.022],.0042,{n:8,wear:.22})
  }
  b.rod('brush.socket','steel',[0,.116,0],[0,.168,0],.022,{end:.017,color:0x756b56,wear:.32})
  const count=b.detail(24,18,11)
  for (let j=0;j<3;j++) for (let i=0;i<count;i++) {
    const spacing=.381/count
    const x=(i-(count-1)*.5)*spacing,z=(j-1)*.024
    const k=sample(plan.seed,i,j),spread=(sample(i,j,'splay')-.5)*.0035
    const px=x+Math.sign(x||1)*spacing*.075+spread,pz=z+(j-1)*.002
    const r=spacing*.145,tip=r*.68,baseY=.00075
    const yEnd=.083+.006*(k-.5)
    const wear=(x,y,z,ny)=>clamp(1-smooth(.004,.027,y))*.72*clamp(.4+Math.max(0,-ny))
    const dirt=(x,y)=>clamp(.72*(1-smooth(.001,.026,y)))
    b.rod('tuft.'+j+'.'+i,'cloth',[px,baseY,pz],[x,yEnd,z],tip,
      {end:r,n:b.detail(7,5,4),color:k<.34?0x927148:0xa88250,dirt,wear})
    if (b.near) for (let t=0;t<3;t++) {
      const w=(sample(i,j,t)-.5)*spacing*.82
      const sweep=(t-1)*.002
      const bristleR=.00105
      b.rod('bristle.'+j+'.'+i+'.'+t,'cloth',
        [px+w,baseY,pz+sweep],[x+w*.64,.079,z+sweep*.55],bristleR,
        {end:.00055,color:t?0x967144:0xb4925a,n:4,wear,dirt})
    }
  }
}
function hoe(b) {
  b.tube('hoe.neck','steel',bend([[0,.148,0],[0,.071,0],[0,.064,.082]],.025),.011,
    {color:0x57534d,dirt:(x,y)=>clamp(.56*(1-smooth(.035,.11,y))),wear:.24})
  b.plate('hoe.blade','steel',[[-.082,0],[.082,0],[.071,.079],[-.071,.079]],.004,
    {at:[0,.002,.121],rot:[-.73,0,0],color:0x6a6457,
      dirt:(x,y)=>clamp(.55*(1-smooth(.002,.047,y))),
      wear:(x,y,z,ny)=>clamp(.2+.68*(1-smooth(.002,.026,y))+.06*Math.max(0,ny))})
  b.rod('hoe.edge','zinc',[-.083,.002,.121],[.083,.002,.121],.002,
    {color:0xaaa18b,n:8,wear:(x)=>clamp(.62+.25*Math.abs(x)/.083)})
  b.tube('hoe.weld','steel',[[-.061,.055,.071],[-.034,.061,.069],[0,.063,.069],
    [.034,.061,.069],[.061,.055,.071]],.0022,{color:0x56534c,steps:12,wear:.18,dirt:.14})
}
export function tool(b,plan) {
  handle(b,plan)
  if (plan.kind==='rake') rake(b,paintOf(plan))
  else if (plan.kind==='hoe') hoe(b)
  else if (plan.kind==='broom') broom(b,plan)
  else blade(b,plan.kind)
}
