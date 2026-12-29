// Bubble-tip anemone. The foot meets the bed. The oral disc and tentacles
// share the same centre and rippled margin at all distances.
export function anemoneShape(b,rng,{vec,direction,across,turn,paint,leaf},variant,compact,macro=false){
  const origin=vec(),phase=rng()*turn
  const green=variant===1
  const root=paint(green?0x183744:0x501530,green?0x214737:0x621531,.095,leaf)
  const throat=paint(green?0x261830:0x532441,0x961738,.18,leaf)
  const disc=paint(green?0x177c78:0xb64c5d,green?0x77873e:0xc35342,.22,leaf)
  const base=paint(green?0x175061:0x79314c,green?0x406347:0x933244,.22,leaf)
  const palettes=[
    [0xf33b6a,0xff6538,0xff9183,0xffb464,0xffe6be],
    [0x219789,0x79a73c,0x6aefd0,0xffc749,0xf5ffd3],
    [0xa34385,0xf03c66,0xfa82af,0xff8167,0xffefb4]
  ]
  const [a,c,d,e,white]=palettes[variant]
  const shaft=paint(a,c,.38,leaf),bulb=paint(d,e,.47,leaf),crown=paint(white,0xffdc98,.48,leaf)
  const wave=a=>Math.sin(3*a+phase)+.52*Math.cos(5*a-phase)
  const margin=a=>1+.079*wave(a)
  const lip=a=>.05+.006*wave(a)
  const emit=level=>(i,j,k)=>b.triangle(i,j,k,level)
  const low=compact?emit(0):b.coarseTriangle

  // The column widens into a fluted disc with a shallow central mouth.
  function body(n,fine,face){
    const bands=fine&&macro?[[.059,-.004,root],[.052,.014,base],[.052,.026,base],
      [.067,.038,disc],[.087,.043,disc],[.092,.052,shaft],[.083,.058,shaft],
      [.056,.055,disc],[.024,.052,disc],[.017,.057,bulb],[.012,.052,throat]]:fine?[[.059,-.004,root],[.052,.019,base],[.082,.041,disc],
      [.091,.055,shaft],[.041,.051,disc],[.016,.057,bulb]]:[[.065,-.004,root],[.088,.055,disc]]
    let last
    for(const [k,[r,y,tint]] of bands.entries()){
      const row=[]
      for(let j=0;j<n;j++){
        const a=phase+turn*j/n
        const out=direction(a)
        const inside=fine&&k>=(macro?7:4)
        const p=out.clone().multiplyScalar(r*margin(a))
        if(fine&&r<.027)p.z*=.53
        p.y=y+(lip(a)-.05)*Math.min(y*20,1)*Math.min(r*16,1)
        if(macro&&fine){
          const fold=Math.cos(19*a+.6*wave(a)+16*r)
          if(inside)p.y+=.0015*fold
          else p.multiplyScalar(1+.024*fold)
        }
        const normal=out.multiplyScalar(inside?-.31:1)
        normal.y=k===bands.length-1||fine&&k===(macro?6:3)?.92:inside?1:k===0?.12:-.33
        row.push(b.point(p,normal.normalize(),tint,k/(bands.length-1),Math.sin(a),.91+.12*Math.cos(19*a+16*r),origin,0,-.2))
      }
      if(last)for(let j=0;j<n;j++){
        const next=(j+1)%n
        face(last[j],row[j],last[next]);face(row[j],row[next],last[next])
      }
      last=row
    }
    const center=b.point(vec(0,.044,0),vec(0,1,0),throat,1,0,.68,origin,0,-.2)
    for(let i=0;i<n;i++)face(last[i],last[(i+1)%n],center)
  }
  body(compact?6:8,false,low)
  if(!compact)body(macro?52:14,true,emit(2))

  // Wide folded silhouettes replace the tubes at a distance. Keeping
  // their original tips, curvature and colour stops avoids a change of hue.
  function blade(start,pivot,end,side,w){
    const pt=(p,u,t,mat)=>b.point(p.clone().addScaledVector(side,u*w),
      vec(0,1,0).addScaledVector(side,u*.68).normalize(),mat,t,u,.98,start,0,-.2)
    const foot=pt(start,0,0,base)
    const a=pt(pivot,-1,.58,shaft),c=pt(pivot,1,.58,shaft)
    const shoulder=pivot.clone().lerp(end,.68)
    const l=pt(shoulder,-.95,.87,bulb),r=pt(shoulder,.95,.87,bulb)
    if(compact){
      low(foot,a,c);low(a,c,l);low(c,r,l)
    }else{
      const spine=pt(pivot.clone().add(vec(0,.012,0)),0,.58,shaft)
      const tip=pt(end,0,1,crown)
      low(foot,a,spine);low(foot,spine,c)
      low(a,spine,l);low(spine,r,l);low(spine,c,r);low(l,r,tip)
    }
  }

  // Keep the centreline and the bulb silhouette in sync. The two coarse
  // triangular rings split into hexagons only where the tips swell.
  const stations=macro?[
    [0,.83,0,base],[.13,.77,.07,base],[.29,.64,.06,shaft],[.45,.54,0,shaft],
    [.54,.57,-.13,shaft],[.64,.72,-.34,shaft],[.71,.91,-.32,bulb],
    [.78,1.04,-.09,bulb],[.84,1.03,.18,bulb],[.9,.86,.46,bulb],
    [.939,.65,.66,bulb],[.963,.45,.95,crown],[.985,.26,1.31,crown]
  ]:[[0,.83,0,base],[.45,.55,-.02,shaft],[.78,1.05,-.2,bulb],[.932,.72,.68,bulb]]

  function tube(start,arc,curl,end,side,r,level,shade){
    const face=emit(level)
    const tangent=t=>end.clone().sub(start).addScaledVector(arc,4-8*t)
      .addScaledVector(curl,4-24*t*(1-t)).normalize()
    let last
    for(const [t,radius,slope,mat] of stations){
      const p=start.clone().lerp(end,t).addScaledVector(arc,4*t*(1-t))
        .addScaledVector(curl,4*t*(1-t)*(1-2*t))
      const axis=tangent(t)
      const v=vec().crossVectors(axis,side).normalize()
      const u=vec().crossVectors(v,axis)
      const row=[],n=macro?11:t<.7?3:6
      for(let k=0;k<n;k++){
        const a=turn*k/n
        const radial=u.clone().multiplyScalar(Math.cos(a)).addScaledVector(v,Math.sin(a))
        const vein=Math.sin(3*a+5*t+shade*40)
        const swell=1+.067*Math.sin(shade*54)*Math.sin(t*3.1)
        const x=p.clone().addScaledVector(radial,r*radius*swell)
        const normal=radial.addScaledVector(axis,slope).normalize()
        const tone=shade*(.77+.23*Math.min(t*1.52,1))*(1+.11*vein+.049*Math.cos(5*a+11*t))
        row.push(b.point(x,normal,mat,t,Math.sin(a),tone,start,0,-.2))
      }
      if(last)for(let k=0;k<last.length;k++){
        const i=k*n/last.length,j=(k+1)%last.length
        face(last[k],row[i],row[(i+1)%n])
        if(last.length<n)face(last[k],row[i+1],row[(i+2)%n])
        face(last[k],row[(i+n/last.length)%n],last[j])
      }
      last=row
    }
    const tip=b.point(end,tangent(1),crown,1,0,shade,start,0,-.2)
    for(let i=0;i<last.length;i++)face(last[i],last[(i+1)%last.length],tip)
  }

  const lean=direction(phase).multiplyScalar(.016)
  for(const [ring,count] of [14,10,6].entries())for(let j=0;j<count;j++){
    const a=phase+turn*(j+.41*ring+.41*(rng()-.5))/count
    const out=direction(a),side=across(out)
    const start=out.clone().multiplyScalar((.077-ring*.024)*margin(a))
    start.y=lip(a)-.006
    const r=(.0119+.0078*rng())*(1-.055*ring)
    const reach=(.075-.025*ring)*(.73+.52*rng())
    const end=start.clone().addScaledVector(out,reach).addScaledVector(side,.026*(rng()-.5)).add(lean)
    end.y+=.042+.025*ring+.042*rng()+.012*Math.sin(2*a+phase)
    const arc=side.clone().multiplyScalar(.033*(rng()-.5)).addScaledVector(out,.027*(rng()-.61))
    arc.y=-.009+.016*rng()
    const curl=out.clone().multiplyScalar(.024*(rng()-.5)).addScaledVector(side,.034*(rng()-.5))
    const shade=.86+.27*rng()
    const show=ring===0&&j%2===0||ring===1&&!compact&&j%2===0||
      ring===2&&(compact?j%2===0:j%3!==0)
    if(show){
      const pivot=start.clone().lerp(end,.61).add(arc)
      blade(start,pivot,end,side,r*(compact?2.36:1.55))
    }
    if(!compact){
      const extra=ring===0&&j%4===1||ring===2&&j%3===0
      tube(start,arc,curl,end,side,r,extra?1:2,shade)
    }
  }
}
