import { bend, profileGrid } from '../geometry.js'
import { sample } from '../math.js'

const tau=Math.PI*2
const tintHex=(hex,factor)=>(((Math.min(255,Math.round(((hex>>16)&255)*factor))<<16)|
  (Math.min(255,Math.round(((hex>>8)&255)*factor))<<8)|
  Math.min(255,Math.round((hex&255)*factor)))>>>0)

export function sack(b,plan) {
  const m=plan.measures,seed=plan.seed,rows=[],around=b.detail(40,24,12),steps=b.detail(24,16,9)
  const foldPhase=sample(seed,'cloth-fold')*tau
  const radiusAt=t=>{
    if (t<.08) return .052+.092*(t/.08)
    if (t<.48) return .144+.052*Math.sin((t-.08)/.4*Math.PI*.82)
    if (t<.72) return .196-.031*((t-.48)/.24)
    if (t<.84) return .165-.031*((t-.72)/.12)
    if (t<.95) return .134-.086*((t-.84)/.11)
    return .048-.026*((t-.95)/.05)
  }
  for (let j=0;j<=steps;j++) {
    const t=j/steps,y=.012+t*(m.tieY-.012),radius=radiusAt(t),row=[]
    for (let i=0;i<around;i++) {
      const a=tau*i/around,phase=foldPhase
      const grain=Math.sin(6*a+7*t+phase)+.35*Math.sin(11*a-4*t+phase*1.7)
      const slack=Math.sin(tau*4*t+1.4*Math.sin(a*3+phase))*.011*Math.exp(-Math.pow((t-.76)/.29,2))
      const pucker=Math.cos(7*a+phase*.18)*.014*Math.exp(-Math.pow((t-.9)/.075,2))
      const seam=Math.exp(-Math.pow((Math.sin(6*a+2.7*t)-.1)*10,2))
      const fold=Math.sin(13*a-5*t+phase)*.004+grain*.004+slack+pucker-seam*.008*Math.sin(Math.PI*t)
      const cx=.012*Math.sin(t*4.8)+.005*Math.sin(t*11)
      const yy=y+.003*Math.sin(6*a+3*t)*Math.max(0,(t-.68)/.32)
      const r=radius+fold
      row.push([cx+r*Math.cos(a)*1.025,yy,r*Math.sin(a)*.89])
    }
    rows.push(row)
  }
  const shell=profileGrid(rows,true,true)
  const {position,uv}=shell.attributes
  for (let i=0;i<position.count;i++) {
    const x=position.getX(i),z=position.getZ(i)
    uv.setXY(i,uv.getX(i)*.78,uv.getY(i)*.7)
    if (!Number.isFinite(x+z)) throw new Error('Invalid sack vertex')
  }
  b.rig='sack'
  b.add('sack.shell','cloth',shell,{color:0x947d5b,wear:.47,dirt:(x,y)=>.13+.34*Math.max(0,1-y/.24),
    shade:(x,y,z)=>.88+.085*Math.sin(y*11+z*7)+.035*Math.cos(x*19-z*6),offset:false})
  // A sewn base patch, a vertical closing seam, and gathers at the tied mouth.
  b.plate('sack.base','cloth',Array.from({length:36},(_,i)=>[
    .071*Math.cos(tau*i/36),.063*Math.sin(tau*i/36)]),.009,
    {at:[0,.016,0],rot:[Math.PI/2,0,0],color:0xa38a65,bevel:0,wear:.32})
  const seam=[]
  for (let j=0;j<=14;j++) {
    const t=j/14,y=.025+t*(m.tieY-.04),r=radiusAt(t)*.98
    seam.push([.009*Math.sin(t*5.4)+r*.99,y,-.002])
  }
  b.tube('sack.seam','cloth',seam,.0016,{color:0x60472f,steps:b.detail(36,20,10),sides:5,wear:.64})
  const neckR=radiusAt(1)*.86
  for (let i=0;i<8;i++) {
    const a=tau*i/8
    const shoulderR=radiusAt(.91)
    const x=shoulderR*Math.cos(a),z=shoulderR*.89*Math.sin(a)
    b.rod('sack.gather.'+i,'cloth',[x,.477,z],[neckR*Math.cos(a),m.tieY-.002,neckR*.89*Math.sin(a)],.0023,
      {color:0x826b4f,end:.0014,n:6,wear:.48})
  }
  const tie=[]
  for (let i=0;i<48;i++) {
    const a=tau*i/48,r=neckR*.67*(1+.07*Math.sin(a*7))
    tie.push([r*Math.cos(a),m.tieY,r*.89*Math.sin(a)])
  }
  b.tube('sack.twine','wood',tie,.003,{closed:true,color:0x665238,steps:48,sides:6,wear:.55})
  b.ball('sack.knot','wood',[.006,m.tieY+.007,0],[.016,.011,.014],{color:0x735b3d,n:12,wear:.55})
  b.tube('sack.twine.tail','wood',[[.012,m.tieY+.006,0],[.028,m.tieY-.008,.005],
    [.04,m.tieY-.04,.009],[.047,m.tieY-.063,.011]],.0026,{color:0x665238,steps:16,sides:6,wear:.6})
  for (let i=0;i<6;i++) {
    const a=tau*i/6+.2
    const path=[]
    for (let j=0;j<=6;j++) {
      const t=.39+j*.073,rr=radiusAt(t)+.003
      path.push([.012*Math.sin(t*4.8)+rr*Math.cos(a+.055*Math.sin(t*9)),
        .012+t*(m.tieY-.012),rr*.89*Math.sin(a+.055*Math.sin(t*9))])
    }
    b.tube('sack.fold.'+i,'cloth',path,.0026,
      {color:0x957b59,steps:18,sides:5,wear:.4})
  }
}

function rotateY([x,y,z],angle) {
  const c=Math.cos(angle),s=Math.sin(angle)
  return [x*c+z*s,y,-x*s+z*c]
}

function makeGlove(b,plan,id,center,angle,thumbSide,leather) {
  const p=local=>{
    const [x,y,z]=rotateY(local,angle)
    return [center[0]+x,center[1]+y,center[2]+z]
  }
  const at=(name,local,r,opts={})=>b.ball(id+'.'+name,'cloth',p(local),r,
    {color:leather,n:b.detail(20,14,9),wear:.72,dirt:.3,rot:[0,angle,0],...opts})
  at('palm',[0,.027,-.027],[.047,.022,.064],{n:b.detail(24,16,10),shade:()=>.86+sample(plan.seed,id,'palm')*.12})
  // Flared canvas gauntlet with an open, bound mouth.
  const loop=(a,b)=>Array.from({length:24},(_,j)=>[a*Math.cos(tau*j/24),b*Math.sin(tau*j/24)])
  b.plate(id+'.cuff','cloth',loop(.051,.021),.067,{
    holes:[loop(.043,.014).reverse()],at:p([0,.027,-.104]),rot:[0,angle,0],
    color:0x896f4d,wear:.45,warp:(x,y,z)=>[x*(1-z*4),y,z]})
  b.tube(id+'.binding','cloth',loop(.057,.019).map(([x,y])=>p([x,y+.027,-.137])),.0027,
    {closed:true,steps:24,sides:6,color:0x503824})
  const fingerX=[-.029,-.01,.011,.031],fingerLength=[.112,.139,.129,.098],fingerWidth=[.013,.014,.013,.011]
  for (let i=0;i<4;i++) {
    const x=-thumbSide*fingerX[i],length=fingerLength[i],width=fingerWidth[i],splay=x*.44
    // Flattened leather fourchettes narrow at the sewn end. A shallow fold
    // crosses each finger where the empty glove has collapsed on the table.
    const n=b.detail(16,10,8),steps=b.detail(18,12,8),rows=[]
    for (let j=0;j<=steps;j++) {
      // Cluster sections at the rounded tip even on the coarsest mesh.
      const t=1-(1-j/steps)**1.55,z=-.009+(length+.036)*t
      const taper=j===steps?0:Math.sqrt(1-Math.max(0,(t-.89)/.11)**2)
      const crease=Math.exp(-(((t-.51-.028*i)/.052)**2))
      const row=[]
      for(let k=0;k<n;k++){
        const a=tau*k/n,h=Math.sin(a),w=Math.cos(a)
        row.push(p([x+splay*t*t+width*(1-.18*t)*w*taper*Math.min(1,t*12),
          .022+.002*Math.cos(6*t)+(.014-.003*crease)*h*taper*Math.min(1,t*12),z]))
      }
      rows.push(row)
    }
    const skin=profileGrid(rows)
    b.add(id+'.finger.'+i,'cloth',skin,{color:tintHex(leather,.86+i*.045),wear:(x,y,z)=>z>.09?.85:.44})
    if (!b.far) b.tube(id+'.gusset.'+i,'cloth',rows.map(r=>r[0]),.0011,
      {steps,sides:4,color:0x503824,wear:.58})
  }
  at('reinforcement',[0,.023,.009],[.046,.017,.024],{color:tintHex(leather,.89)})
  const thumb=bend([ [thumbSide*.035,.027,-.015],[thumbSide*.055,.024,.002],
    [thumbSide*.077,.022,.035],[thumbSide*.075,.021,.057] ].map(p),.012,4)
  b.tube(id+'.thumb','cloth',thumb,.0115,{color:leather,n:b.detail(36,20,10),steps:b.detail(28,18,10),wear:.73,dirt:.28})
  at('thumb.tip',[thumbSide*.074,.024,.054],[.011,.014,.017],{color:tintHex(leather,.96)})
  // The saddle seam follows the crown of the leather.
  const outline=[]
  for (let i=0;i<28;i++) {
    const a=tau*i/28,x=.044*Math.cos(a),z=-.027+.059*Math.sin(a)
    const q=Math.max(.08,1-(x/.047)**2-((z+.027)/.064)**2)
    outline.push(p([x,.027+.022*Math.sqrt(q)+.0007,z]))
  }
  b.tube(id+'.palm.stitch','cloth',outline,.00125,{closed:true,color:0x503824,steps:28,sides:5,wear:.8})
  // Three raised welts follow the rounded back.
  for (const i of [-1,0,1]) {
    const line=Array.from({length:10},(_,j)=>{
      const x=i*(.012+j*.0009),z=-.067+j*.009
      return p([x,.027+.022*Math.sqrt(1-(x/.047)**2-((z+.027)/.064)**2),z])
    })
    b.tube(id+'.welt.'+i,'cloth',line,.0019,{steps:10,sides:5,color:0x513420,wear:.6})
  }
}

export function gloves(b,plan) {
  b.rig='fixed'
  const leather=0x785030
  // Both gloves lie dorsal-side up with their thumbs turned away from the pair.
  makeGlove(b,plan,'glove.left',[-.111,-.005,-.004],-.095,-1,leather)
  makeGlove(b,plan,'glove.right',[.111,-.005,-.018],.075,1,0x89603b)
}
