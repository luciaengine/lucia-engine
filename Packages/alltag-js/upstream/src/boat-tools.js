import { Color } from 'three'
import { signs } from './geometry.js'
import { mix, limit, curve } from './skin.js'
import { pole, turned, tone, oak, pine, iron } from './craft.js'

// The pair laid on billets and the sweeps on the bank use the same cuts.
// A mounted sweep also exposes the end and the thin edges of the blade.
export function pairSweep(w,z,mounted=false) {
  const y=.105,c=tone(w,z+6,pine)
  pole(w,'loom.'+z,[-1.80,y,z*.12],[1.10,y-.002,z*.12],[.026,.024],{color:c,bow:.001,key:z+6,n:w.detail(14,10,6)})
  const n=mounted?w.detail(42,22,10):w.detail(14,8,5)
  const stain=new Color(0x665038),ochre=new Color(0x913e24),base=new Color(c)
  const blade=(u,v,f)=>{
    if(mounted&&w.b.near){
      // Narrow transitions at the edges of the painted band.
      const k=Math.round(v*n)
      v=({22:.538,23:.542,26:.63,27:.634})[k]??v
    }
    const x=mix(1.02,1.82,v),h=mix(.024,.078,limit(v*2.4))*(v>.94?1-.25*(v-.94)/.06:1)
    const p=[x,y+f*mix(.024,.007,limit(v*2.4))*(1-(2*u-1)**2*.6),z*.12+(2*u-1)*h,x/.3,u,.98]
    if(mounted){
      // Matching ownership bands above the rubbed and water-darkened tips.
      const wet=limit((v-.67+.041*Math.sin(u*19+z+f))/.26),edge=Math.abs(2*u-1)
      const stripe=v>.54&&v<.632?.89-.64*w.level*edge:0
      p.push(0,base.clone().lerp(stain,wet*(.21+.53*w.level)).lerp(ochre,stripe))
    }
    return p
  }
  for(const f of signs)w.skin('blade.'+z+'.'+f,'wood',c,w.detail(6,4,2),n,(u,v)=>blade(u,v,f),
    {reverse:f<0,wear:.3})
  for(const s of [0,1])w.skin('blade.edge.'+z+'.'+s,'wood',c,1,n,
    (u,v)=>blade(s,v,2*u-1),{reverse:s===1,wear:.56})
  w.skin('blade.tip.'+z,'wood',c,w.detail(6,4,2),1,(u,v)=>blade(u,1,2*v-1),{reverse:true,wear:.65})
  const cuff=[[.0275,-.11],[.031,-.10],[.031,.10],[.0275,.11]]
  if(mounted){cuff.unshift([.022,-.11]);cuff.push([.022,.11])}
  turned(w,'leather.'+z,'cloth',0x5a3a26,cuff,
    {at:[-.62,y,z*.12],axis:'x',n:w.detail(14,10,6)})
}

export function boatHook(w,b,mounted=false) {
  pole(w,'hook.pole',[-1.45,.092,0],[1.45,.092,0],[.017,.015],{color:tone(w,14,oak),bow:.002,key:14})
  const shape=[[1.42,.092,0],[1.56,.092,0],[1.60,.092,.030],[1.57,.092,.055],[1.53,.092,.050]]
  if(mounted) {
    w.sweep('hook','steel',iron,curve(shape,w.detail(32,16,7)),t=>.009-.0064*t**5,
      {n:w.detail(10,6,4),normal:[0,1,0],wear:.34})
    w.sweep('hook.tip','steel',iron,[[1.545,.092,0],[1.584,.092,0],[1.612,.092,0],[1.64,.092,0]],
      t=>.0095-.007*t*t,{wear:.6})
    turned(w,'hook.socket','steel',iron,[[.015,1.33],[.019,1.33],[.019,1.34],[.0175,1.341],
      [.017,1.444],[.0185,1.445],[.0185,1.453],[.009,1.49]],
      {at:[0,.092,0],axis:'x',n:w.detail(14,10,6),wear:.38})
    if(!b.far)w.sweep('hook.pin','steel',0x584c3e,[[1.375,.072,0],[1.375,.112,0]],.004,{n:8,wear:.65})
  } else {
    w.sweep('hook','steel',iron,shape,.007,{n:w.detail(8,6,4)})
    b.rod('hook.tip','steel',[1.54,.092,0],[1.64,.092,0],.006,{color:iron})
  }
}
