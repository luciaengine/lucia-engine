import { signs } from '../geometry.js'
import { mix, path, limit } from '../skin.js'
import { crafted, beam, pole, turned, cord, tone, oak, pine, iron } from '../craft.js'

const {abs,sin,PI}=Math,tar=[0x4d3b2c,0x57432f,0x443527]
/** Half width and height of floor and gunwale at s from -1 (stern) to 1 (bow). */
export const lines=(s,m)=>{
  const q=abs(s),fine=s>0?1.9:2.5,full=(1-q**fine)
  return {floor:m.beam*.36*(s>0?full**.8:mix(.42,1,full**.6)),rail:m.beam*.5*(s>0?.035+.965*full**.85:mix(.62,1,full**.6)),
    low:.30*limit((q-.45)/.55)**2,high:m.side+(s>0?.36:.20)*limit((q-.25)/.75)**2}
}
const emitters={
  riverBoat(w,b,m) {
    const L=m.length/2,n=w.detail(44,24,12),S=path(n,t=>mix(-1,1,t)),at=(s,z,k)=>{const l=lines(s,m);return [s*L*(1-.055*(1-k)*limit((abs(s)-.8)/.2)),mix(l.low,l.high,k),z*mix(l.floor,l.rail,k**.8)]}
    const strakes=3,dirt=(x,y)=>.15+.55*limit((.30-y)/.12)
    // Clinker strakes overlap downwards; both faces are drawn.
    for (const z of signs) for (let j=0;j<strakes;j++) {
      const c=tone(w,j*2+z+4,tar),a=j/strakes,e=(j+1)/strakes+.02
      w.skin('strake.'+z+'.'+j,'wood',c,n,2,(u,v,i)=>{const p=at(S[i],z,mix(a,min1(e),v));return [p[0],p[1],p[2]+z*.014*(1-v),p[0]/.5,p[1]/.28+j*.4,.92+.08*sin(i*.7+j)]},{reverse:z<0,dirt})
    }
    // One closed lining, so no light shows between the strakes.
    for (const z of signs) w.skin('lining.'+z,'wood',tone(w,12+z,oak),n,strakes*2,(u,v,i)=>{const p=at(S[i],z,v);return [p[0],p[1]+.01*(1-v),p[2]-z*.022,p[0]/.5,p[1]/.28,.72+.2*v]},{reverse:z>0})
    w.skin('bottom','wood',tar[0],w.detail(8,4,2),n,(u,v,i,j)=>{const l=lines(S[j],m);return [at(S[j],0,0)[0],l.low,mix(-1,1,u)*(l.floor+.012),u*3,v*9,.8]},{reverse:true,dirt:.4})
    w.skin('floor','wood',tone(w,9,oak),w.detail(12,6,2),n,(u,v,i,j)=>{const l=lines(S[j],m);return [at(S[j],0,0)[0]*.995,l.low+.030,mix(-1,1,u)*(l.floor+.006),v*13,u*4,.66+.10*(i%2)]},{})
    for (const z of signs) w.sweep('gunwale.'+z,'wood',tone(w,z+20,oak),S.map(s=>{const p=at(s,z,1);return [p[0],p[1],p[2]-z*.006]}),[.026,.034],{n:w.detail(8,6,4),normal:[0,1,0],wear:.4})
    // Ribs, thwarts on risers, stems, foredeck and rowing pins.
    const ribs=w.detail(13,9,5),side=w.detail([.06,.14,.25,.4,.58,.78,1],[.06,.2,.4,.7,1],[.06,.33,.66,1])
    for (let i=0;i<ribs;i++) { const s=mix(-.80,.78,i/(ribs-1)),pts=[...side.toReversed().map(k=>{const p=at(s,-1,k);return [p[0],p[1]+.05*(1-k),p[2]+(.050+.03*(1-k))]}),...side.map(k=>{const p=at(s,1,k);return [p[0],p[1]+.05*(1-k),p[2]-(.050+.03*(1-k))]})];w.sweep('rib.'+i,'wood',tone(w,i+30,oak),pts,[.022,.018],{n:w.detail(6,5,4),normal:[1,0,0]}) }
    for (const [i,x] of [-1.9,.2,1.8].entries()) { const l=lines(x/L,m),h=mix(l.floor,l.rail,((m.thwart-l.low)/(l.high-l.low))**.8)-.075;beam(w,'thwart.'+i,[x,m.thwart-.020,-h],[x,m.thwart-.020,h],[.26,.038],{side:[1,0,0],color:tone(w,i+50,oak),key:i+50,wear:.4}) }
    for (const e of signs) { const p=lines(e*.97,m);w.sweep(e>0?'stem':'sternpost','wood',tone(w,e+60,tar),e>0?path(w.detail(6,4,2),k=>{const g=lines(1,m);return [L*(1-.055*(1-k))+.012,mix(g.low-.05,g.high+.075,k),0]}):[[e*L*.905,p.low-.045,0],[e*L*.965,mix(p.low,p.high,.45),0],[e*(L-.045),p.high+.025,0]],e>0?[.045,.050]:[.040,.048],{n:w.detail(8,6,4),normal:[0,0,1]}) }
    const transom=lines(-1,m);w.skin('transom','wood',tone(w,64,tar),2,6,(u,v)=>{const q=mix(transom.floor,transom.rail,v**.8)+.012;return [-L*mix(.945,1,v)-.004,mix(transom.low-.006,transom.high,v),mix(-q,q,u),u*3,v*2,.95]},{});w.skin('transom.in','wood',tone(w,65,oak),2,6,(u,v)=>{const q=mix(transom.floor,transom.rail,v**.8);return [-L*mix(.945,1,v)+.03,mix(transom.low,transom.high,v),mix(q,-q,u),u*3,v*2,.75]},{})
    w.skin('foredeck','wood',tone(w,66,oak),4,w.detail(10,6,4),(u,v)=>{const s=mix(.70,.97,v),l=lines(s,m);return [s*L,l.high-.03,mix(-1,1,u)*(l.rail-.02),v*4,u*3,.9]},{})
    for (const z of signs) for (const x of [-.23,-.13]) { const l=lines(x/L,m);b.rod('thole.'+z+'.'+x,'wood',[x,l.high-.05,z*(l.rail-.01)],[x,l.high+.13,z*(l.rail-.01)],.012,{color:oak[1]}) }
    turned(w,'ring','steel',iron,[[.030,-.005],[.040,-.005],[.040,.005],[.030,.005],[.030,-.005]],{at:[3.42,.86,.0],axis:'z',n:w.detail(20,12,8)})
    cord(w,'painter',path(w.detail(60,30,12),t=>{const a=t*PI*2*3.2,r=.20-.12*t;return [2.35+r*Math.cos(a),.115+.006*t,.05+r*.9*sin(a)]}),.011)
  },
  sweepOar(w,b,m) {
    const y=m.pivot,c=tone(w,7,pine),end=2.61,start=end-m.blade[0],n=w.detail(14,8,5)
    pole(w,'loom',[-m.inboard+.13,y,0],[start+.08,y,0],[.027,.021],{color:c,bow:.001,key:7,n:w.detail(14,10,6)})
    pole(w,'grip',[-m.inboard,y,0],[-m.inboard+.14,y,0],[.019,.019],{color:tone(w,9,pine),bow:0,key:9,n:w.detail(12,8,6)})
    for (const f of signs) w.skin('blade.'+f,'wood',c,w.detail(6,4,2),n,(u,v)=>{
      const x=mix(start,end,v),h=mix(.022,m.blade[1]/2,limit(v*2.4))*(v>.94?1-.25*(v-.94)/.06:1),q=2*u-1
      return [x,y+h*q,f*mix(.022,.005,limit(v*2))*Math.sqrt(Math.max(0,1-.98*q*q)),x/.5,u*.5,.95]
    },{reverse:f<0})
    turned(w,'leather','cloth',0x5a3a26,[[.0275,-.12],[.032,-.11],[.032,.11],[.0275,.12]],{at:[0,y,0],axis:'x',n:w.detail(14,10,6)})
  },
  oarPair(w,b,m) {
    for (const x of signs) beam(w,'billet.'+x,[x*.95,.035,-.26],[x*.95,.035,.26],[.07,.07],{side:[1,0,0],color:tone(w,x+3,oak),key:x+3})
    for (const z of signs) {
      const y=.105,c=tone(w,z+6,pine)
      pole(w,'loom.'+z,[-1.80,y,z*.12],[1.10,y-.002,z*.12],[.026,.024],{color:c,bow:.001,key:z+6,n:w.detail(14,10,6)})
      const n=w.detail(14,8,5)
      for (const f of signs) w.skin('blade.'+z+'.'+f,'wood',c,w.detail(6,4,2),n,(u,v)=>{const x=mix(1.02,1.82,v),h=mix(.024,.078,limit(v*2.4))*(v>.94?1-.25*(v-.94)/.06:1);return [x,y+f*mix(.024,.007,limit(v*2.4))*(1-(2*u-1)**2*.6),z*.12+(2*u-1)*h,x/.3,u,.98]},{reverse:f>0,wear:.3})
      turned(w,'leather.'+z,'cloth',0x5a3a26,[[.0275,-.11],[.031,-.10],[.031,.10],[.0275,.11]],{at:[-.62,y,z*.12],axis:'x',n:w.detail(14,10,6)})
    }
    pole(w,'hook.pole',[-1.45,.092,0],[1.45,.092,0],[.017,.015],{color:tone(w,14,oak),bow:.002,key:14})
    w.sweep('hook','steel',iron,[[1.42,.092,0],[1.56,.092,0],[1.60,.092,.030],[1.57,.092,.055],[1.53,.092,.050]],.007,{n:w.detail(8,6,4)})
    b.rod('hook.tip','steel',[1.54,.092,0],[1.64,.092,0],.006,{color:iron})
  },
}
const min1=v=>Math.min(1,v)
export function emit(b,plan) {
  emitters[plan.kind](crafted(b),b,plan.measures)
}
