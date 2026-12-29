import { Color } from 'three'
import { signs, paintOf } from '../geometry.js'
import { add, sub, mul } from '../math.js'
import { TAU, mix, limit, smooth, rnd, path } from '../skin.js'
import { crafted, turned, tone, oak, pine, iron, cask, sack, cargo } from '../craft.js'
import { tabernacle } from './watercraft-plans.js'
import { hullOf, dull, crowd, planking, coat, shell, bar, stick, chest, strake, backbone, decking, spar, line, flake, furl,
  tarred, standing, tanned } from './watercraft-parts.js'

const {sin,cos,abs,max,min,PI}=Math
const stations=(w,near,mid,far)=>path(w.detail(near,mid,far),t=>t)
const old=[0x7c674b,0x6f5b42,0x887253]

/** Rounded lines: full amidships, finer towards the ends and below the water. */
function rounded({half,heel,keel,rail,fore,aft,bow,stern,transom=()=>heel,full=2.6}) {
  const beam=(t,v)=>{
    if (t>bow.from) {
      const q=(t-bow.from)/(1-bow.from)
      return heel+(half-heel)*max(0,1-q**mix(...bow.fine,v))**bow.blunt
    }
    if (t<stern.from) {
      const q=1-t/stern.from,e=transom(v)
      return e+(half-e)*max(0,1-q**mix(...stern.fine,v))**stern.blunt
    }
    return half
  }
  return hullOf((u,v)=>{
    const t=crowd(u),ends=smooth(.68,1,t)+smooth(.32,0,t),a=v*PI/2
    // Sections run from a rounded box amidships to a V at the posts.
    const z=mix(sin(a)**(2/full),1-(1-v)**1.7,ends),y=mix(1-cos(a)**(2/full),v,ends)
    return [mix(aft(v),fore(v),t),mix(keel,rail(t),y),heel+(beam(t,v)-heel)*z]
  })
}
/** Flat floor with straight or flared sides between a chine and a rail line. */
const flat=({ends,chine,rail,bottom,top})=>hullOf((u,v)=>{
  const t=crowd(u),x=mix(ends[0],ends[1],t)
  return [x*(1+.012*v),mix(bottom(x),top(x),v),mix(chine(x),rail(x),v)]
})
/** Cross-planked flat bottom. */
function floors(w,h,us) {
  shell(w,'bottom','wood',us.length,2,(i,j)=>{
    const p=h.at(us[i],0)
    return {p:[p[0],p[1],(j*2-1)*p[2]],n:[0,-1,0],uv:[j*3,p[0]],light:.8+.3*rnd(w.seed,i+60),color:new Color(tarred)}
  },{})
}
/** Ceiling boards of a hold. They lie level and rise with the bottom at the ends. */
function ceiling(w,h,us,count,floor,T,color) {
  const y=u=>max(floor,h.at(u,0)[1]+T+.03)
  decking(w,'floor',us,count,u=>max(.02,h.off(u,min(.95,h.level(u,y(u))),-T)[2]+.012),(u,z)=>[h.at(u,.1)[0],y(u),z],{color})
}
const near=w=>w.lod==='near'

const emitters={
  rowingBoat(w,b,m) {
    const h=rounded({half:.77,heel:.022,keel:.055,full:2.25,
      rail:t=>.565+.36*limit((t-.42)/.58)**2+.15*limit((.42-t)/.42)**2,
      fore:v=>1.72+.72*(1-(1-v)**2.6),aft:v=>-2.30-.16*v,
      bow:{from:.44,fine:[1.25,2.05],blunt:.95},stern:{from:.5,fine:[1.5,2.3],blunt:1},transom:v=>.05+.47*smooth(0,.75,v)})
    const us=stations(w,28,14,8),color=coat(w,{line:m.draught,side:0x7b5f3f,band:paintOf(w.plan),from:.86}),T=.016
    planking(w,'plank',h,{us,strakes:7,coarse:[7,4],split:.86,thick:T,lap:.014,color,inner:0x8a6d49})
    // Keel, stem and sternpost.
    backbone(w,'keel',[[-2.33,.055],[-1,.055],[.6,.055],[1.74,.055]],.024,.0275,.0275)
    backbone(w,'stem',[[1.4,.05],...path(w.detail(10,6,4),v=>h.at(1,v).slice(0,2)),[2.47,1.0]],.027,.045,.02,{color:0x6a5136})
    backbone(w,'post',[[-2.47,.74],[-2.31,.03]],.024,.04,.035,{color:0x6a5136})
    // Transom board closed by its own thickness.
    const edge=path(w.detail(10,6,4),v=>h.at(0,v))
    for (const [id,x,n] of [['aft',0,-1],['fore',.03,1]]) shell(w,'transom.'+id,'wood',2,edge.length,(i,j)=>{
      const [px,y,z]=edge[j]
      return {p:[px+x,y,(i*2-1)*(z+.017)],n:[n,0,0],uv:[y,z*i],color:n<0?color([0,y,z],y/.72,3):new Color(0x8a6d49)}
    },{})
    bar(w,'transom.cap',signs.map(s=>[[-2.445,.722,s*.535],[.028,0,0],[0,.014,0]]),{color:0x6a5136})
    strake(w,'gunwale',h,us,1,[.052,.030],{level:true,shift:-.006,lift:.006,color:0x6a5136,wear:.35})
    if (w.lod!=='far') {
      // Steamed ribs follow the strakes across the keel.
      for (const [i,x] of [-1.95,-1.55,-1.12,-.68,-.24,.2,.64,1.06,1.46].entries()) {
        const half=path(w.detail(7,4,2),t=>t*.97).slice(1).map(v=>{const u=h.station(x,v),n=h.normal(u,v);return [h.off(u,v,-T-.004),mul(n,.009)]})
        const run=[...half.slice().reverse().map(([[x,y,z],[a,b,c]])=>[[x,y,-z],[.013,0,0],[a,b,-c]]),...half.map(([p,n])=>[p,[.013,0,0],n])]
        bar(w,'rib.'+i,run,{color:tone(w,i+5,oak),ends:false})
      }
    }
    // Bottom boards close the boat above the waterline.
    const run=path(w.detail(14,8,5),t=>t)
    decking(w,'footing',run,9,u=>h.off(u,h.level(u,m.floor),-T)[2]+.012,(u,z)=>[h.at(u,h.level(u,m.floor))[0],m.floor,z],{color:0xa58a62,gap:.008})
    m.seats.forEach((x,i)=>{
      const z=min(...signs.map(s=>h.off(...h.find(x+s*.11,m.seat-.03),-T)[2]))+.004
      stick(w,'thwart.'+i,[x,m.seat-.015,-z],[x,m.seat-.015,z],[.11,0,0],[0,.015,0],{color:tone(w,i+30,pine),wear:.45})
      if (near(w)) for (const s of signs) stick(w,'knee.'+i+'.'+s,[x,m.seat+.0,s*(z-.02)],[x,m.seat+.15,s*(z+.012)],[.014,0,0],[0,0,.018],{color:0x6a5136})
    })
    {
      // Stern sheets and the breast hook at the bow.
      const u=h.station(2.18,1),[x,y,z]=h.at(u,1)
      bar(w,'breasthook',[[[x-.02,y-.012,0],[0,0,z-.01],[0,.016,0]],[[2.42,y+.03,0],[0,0,.03],[0,.016,0]]],{color:0x6a5136})
    }
    for (const s of signs) {
      // The rower on the middle thwart looks aft, so the pins stand aft of it.
      const [u,v]=[h.station(m.seats[1]-.36,1),1],[x,y,z]=h.at(u,v)
      if (w.lod!=='far') {
        stick(w,'rowlock.pad.'+s,[x-.15,y+.034,s*(z-.01)],[x+.15,y+.034,s*(z-.01)],[0,0,.024],[0,.013,0],{color:0x6a5136})
        for (const q of signs) b.rod('thole.'+s+'.'+q,'wood',[x+q*.055,y+.02,s*(z-.01)],[x+q*.055,y+.15,s*(z-.01)],.011,{color:oak[0],n:w.detail(8,5,4)})
      }
      // Oars rest on the thwarts with their blades forward.
      const at=(x,k)=>[x,m.seat+.028+k,s*(.24-.03*(x+1.8)/3.4)],Y=m.seat+.028
      spar(w,'oar.'+s,at(-1.86,0),at(1.05,.004),[.019,.025,.020],{color:0xa98a5c,n:w.detail(8,6,4),steps:w.detail(4,2,1)})
      bar(w,'oar.blade.'+s,[[at(1.0,.004),[0,0,.02],[0,.012,0]],[at(1.25,.004),[0,0,.055],[0,.009,0]],[at(1.66,.004),[0,0,.066],[0,.005,0]]],{color:0xa98a5c})
      if (near(w)) turned(w,'oar.leather.'+s,'cloth',0x5a3b26,[[.026,-.12],[.029,-.12],[.029,.12],[.026,.12]],{at:[-1.0,Y,at(-1,0)[2]],axis:'x',n:8})
    }
    if (w.lod!=='far') {
      w.sweep('ring','steel',iron,path(w.detail(12,8,6),t=>[2.33+.035*sin(TAU*t),.78+.035*cos(TAU*t),.005]),.006,{n:w.detail(6,4,3),closed:true})
      flake(w,'painter',[m.seats[2],m.seat,0],.10,.011,3)
    }
  },

  cargoPunt(w,b,m) {
    const bottom=x=>.40*smooth(2.75,4.9,abs(x))*1.55,top=x=>.86+.10*(x/4.5)**2
    const h=flat({ends:[-4.5,4.5],bottom:x=>min(bottom(x),.62),top,chine:x=>1.0-.16*abs(x/4.5)**3,rail:x=>1.15-.16*abs(x/4.5)**3})
    const us=stations(w,24,14,8),color=coat(w,{line:m.light+.12,side:0x6b573d}),T=.045
    planking(w,'side',h,{us,strakes:4,coarse:[3,1],thick:T,color,inner:0x77634a})
    floors(w,h,us)
    const edge=v=>u=>h.off(u,v,-T)[2]+.01
    ceiling(w,h,us,9,m.floor,T,0x7d6a50)
    strake(w,'rail',h,us,1,[.13,.055],{level:true,shift:-.03,lift:.02,color:0x75614a,wear:.4})
    strake(w,'rub',h,us,.66,[.05,.09],{shift:.018,color:0x4a3b2b})
    for (const s of signs) {
      const id=s>0?'bow':'stern',u=s>0?1:0,q=[0,1].map(v=>h.at(u,v)),X=q[1][0]
      // Swim head: a stout board across the raised end.
      bar(w,'head.'+id,q.map(([x,y,z],i)=>[[x-s*.03,y+(i?.045:-.03),0],[0,0,z+.012],[.05,0,0]]),{color:0x5b4834})
      // Small end decks on a cross beam.
      const inner=path(w.detail(6,3,2),t=>h.station(s*mix(3.52,4.44,t),1))
      decking(w,'deck.'+id,s>0?inner:inner.reverse(),7,edge(.93),(u,z)=>{const p=h.at(u,1);return [p[0],p[1]-.045,z]},{color:0x86745a})
      const z=h.at(h.station(s*3.5,.9),.9)[2]-T
      stick(w,'beam.'+id,[s*3.5,.815,-z],[s*3.5,.815,z],[.05,0,0],[0,.075,0],{color:0x5f4c37})
      for (const k of signs) {
        if (k<0) chest(w,'post.'+id,[s*3.92-.055,s*3.92+.055],[.78,1.17],[-.505,-.395],{color:0x5b4834,wear:.5})
        if (near(w)) stick(w,'strap.'+id+'.'+k,[X+s*.022,q[0][1]+.02,k*.55],[X+s*.022,q[1][1]+.03,k*.55],[0,0,.03],[.005,0,0],{name:'steel',color:iron})
      }
      if (w.lod!=='far') w.sweep('cross.'+id,'wood',0x5b4834,[[s*3.92,1.07,-.60],[s*3.92,1.07,-.30]],.022,{n:w.detail(8,5,4)})
    }
    if (w.lod!=='far') for (const [i,x] of [-3,-2.25,-1.5,-.75,0,.75,1.5,2.25,3].entries()) for (const s of signs) {
      const at=v=>{const p=h.off(h.station(x,v),v,-T-.03);return [p[0],p[1],s*p[2]]}
      stick(w,'frame.'+i+'.'+s,at(.13),at(.97),[.04,0,0],[0,0,.032],{color:tone(w,i+7,old)})
    }
    // Punting pole with an iron fork, laid on the starboard rail.
    const y=.964,z=1.13
    spar(w,'pole',[-2.7,y,z],[2.55,y,z],[.023,.026,.021],{color:0xa2865a,n:w.detail(8,6,4)})
    turned(w,'pole.shoe','steel',iron,[[.021,2.5],[.027,2.52],[.027,2.68],[.012,2.82],[0,2.83]],{at:[0,y,z],axis:'x',n:w.detail(8,6,4)})
    if (near(w)) {
      flake(w,'rope',[4.02,.90,.32],.20,.014,3)
      b.rod('bailer','wood',[-3.75,.88,.3],[-3.75,1.08,.3],.10,{color:oak[1],n:12,end:.115})
    }
    // Billets lie across the boat in two stacks of four rows.
    const R=.082,rows=4,per=17
    cargo(w,b,path(rows*2-1,(_,i)=>()=>{
      const row=i>>1,s=i%2?1:-1,Y=m.floor+.004+R+row*R*1.98,count=per-row%2
      if (w.lod==='far') {chest(w,'billets.'+i,[s*1.53-1.4,s*1.53+1.4],[Y-R,Y+R],[-.86,.86],{color:0x8f7250});return}
      for (let k=0;k<count;k++) {
        const x=s*1.53+(k-(count-1)/2)*R*2.03,key=i*20+k,r=R*(.90+.10*rnd(w.seed,key)),n=w.detail(7,4,4),j=.05*(rnd(w.seed,key+500)-.5),a0=rnd(w.seed,key+900)
        const color=tone(w,key,[0x64513c,0x75604a,0x57483a]),at=(u,z,q)=>[x+r*q*cos((u+a0)*TAU),max(m.floor+.002,Y+r*q*sin((u+a0)*TAU)),z*.85+j]
        w.skin('billet.'+key,'wood',color,n,1,(u,v)=>[...at(u,1-2*v,1),v*6,u*2,.75+.35*rnd(w.seed,key+(u*n|0))],{seam:true,reverse:true,dirt:0})
        for (const e of signs) w.skin('billet.'+key+'.cut.'+e,'wood',0xb08e62,n,1,(u,v)=>[...at(u,e,v),v*cos(u*TAU)*.3,v*sin(u*TAU)*.3,.82+.2*v],{centre:true,seam:true,reverse:e>0,dirt:0,wear:0})
      }
    }))
  },

  riverBarge(w,b,m) {
    const E=9.1,q=x=>max(0,(abs(x)-4.6)/(E-4.6)),sheer=x=>1.30+.55*q(x)**2.1,rise=x=>.98*max(0,(abs(x)-5.6)/(E-5.6))**2
    const h=flat({ends:[-E,E],bottom:rise,top:sheer,chine:x=>.2+1.2*(1-q(x)**2.1),rail:x=>.26+1.38*(1-q(x)**2.4)})
    const us=stations(w,36,18,10),color=coat(w,{line:m.light+.24,side:0x5d4a35,band:paintOf(w.plan),from:.80}),T=.05
    planking(w,'side',h,{us,strakes:5,coarse:[5,2],split:.80,thick:T,color,inner:0x6f5b43})
    floors(w,h,us)
    const width=(x,v)=>h.off(h.station(x,v),v,-T)[2],edge=v=>u=>max(.02,h.off(u,v,-T)[2]+.012)
    ceiling(w,h,us,11,m.floor,T,0x76634a)
    strake(w,'rail',h,us,1,[.17,.06],{level:true,shift:-.03,lift:.022,color:0x7a654a,wear:.4})
    if (w.lod!=='far') strake(w,'wale',h,us,.78,[.055,.11],{shift:.02,color:0x3b2f24})
    // Both ends close on a stout post. A skeg carries the rudder below the raised stern.
    for (const s of signs) {
      const p=[0,.5,1].map(v=>h.at(s>0?1:0,v)),id=s>0?'bow':'stern'
      bar(w,'head.'+id,p.map((c,i)=>[[c[0]+s*.02,c[1]+(i-1)*.03,0],[0,0,c[2]+.012],[.06,0,0]]),{color:0x4b3c2c})
    }
    stick(w,'post.bow',[9.02,1.2,0],[9.10,2.20,0],[.09,0,0],[0,0,.08],{color:0x4b3c2c,wear:.4})
    const under=x=>[x,rise(x)+.02]
    slab(w,'skeg',[[-6.2,.03],[-9.16,.03],[-9.24,.98],under(-9),under(-8.4),under(-7.7),under(-7)],.05,tarred)
    // Barn-door rudder with its tiller over the stern deck.
    slab(w,'rudder',[[-9.27,.10],[-10.05,.16],[-10.10,.62],[-9.72,1.22],[-9.60,2.06],[-9.33,2.06],[-9.27,1.2]],.04,0x46372a)
    bar(w,'tiller',[[[-9.62,1.98,0],[0,0,.045],[0,.05,0]],[[-8.9,2.03,0],[0,0,.038],[0,.04,0]],[[-7.68,2.06,0],[0,0,.024],[0,.024,0]]],{color:0x7d6446,wear:.5})
    if (w.lod!=='far') for (const y of [.32,.95]) stick(w,'pintle.'+y,[-9.12,y,0],[-9.8,y+.02,0],[0,0,.056],[0,.025,0],{name:'steel',color:iron})
    // End decks and the bitts on them.
    for (const [id,x0,x1,n] of [['bow',6.55,8.96,8],['stern',-8.96,-6.72,8]]) {
      const run=path(w.detail(8,4,2),t=>h.station(mix(x0,x1,t),.9)),y=x=>sheer(x)-.12
      decking(w,'deck.'+id,run,n,edge(.9),(u,z)=>{const x=h.at(u,.9)[0];return [x,y(x),z]},{color:0x86745a})
      const X=id==='bow'?x0:x1,k=id==='bow'?1:-1
      // Plank bulkhead below the edge of the deck.
      bar(w,'bulkhead.'+id,[.12,.89].map(v=>[[X+k*.03,h.at(h.station(X,v),v)[1],0],[0,0,width(X,v)+(w.lod==='far'?-.07:.01)],[.03,0,0]]),{color:0x66533c})
    }
    chest(w,'bitt.bow',[7.42,7.58],[1.3,1.86],[-.08,.08],{color:0x54432f,wear:.5})
    chest(w,'bitt.stern',[-7.82,-7.68],[1.3,1.86],[-.62,-.48],{color:0x54432f,wear:.5})
    if (w.lod!=='far') {
      w.sweep('bitt.pin','wood',0x54432f,[[7.5,1.73,-.24],[7.5,1.73,.24]],.03,{n:w.detail(8,5,4)})
      ;[-4.2,-3.4,-2.5,-1.6,-.7,.2,1.1,2,2.9,3.7,5.2,6.0].forEach((x,i)=>{
        for (const s of signs) {
          const at=v=>{const p=h.off(h.station(x,v),v,-T-.035);return [p[0],p[1],s*p[2]]}
          stick(w,'frame.'+i+'.'+s,at(.13),at(.97),[.05,0,0],[0,0,.037],{color:tone(w,i+7,old)})
        }
      })
      flake(w,'rope',[8.0,sheer(8)-.12,.0],.17,.018,3)
    }
    shelter(w)
    // Mast beam and the two cheeks of the step.
    const [xm,ym]=tabernacle.at
    const zb=width(xm-.24,.93)+.06
    stick(w,'mast.beam',[xm-.24,ym-.20,-zb],[xm-.24,ym-.20,zb],[.10,0,0],[0,.065,0],{color:0x5a4732})
    for (const s of signs) {
      chest(w,'cheek.'+s,[xm-.13,xm+.13],[m.floor,ym+.18],[s*.13+s*.0,s*.21],{color:0x5a4732})
      stick(w,'chain.'+s,[xm,1.02,s*1.665],[xm,ym+.02,s*1.61],[.022,0,0],[0,0,.016],{name:'steel',color:iron})
    }
    b.rod('step.bolt','steel',[xm,ym,-.24],[xm,ym,.24],.028,{color:iron,n:w.detail(10,6,4)})
    w.rig='mast'
    const L=tabernacle.hounds
    spar(w,'mast',[0,-.92,0],[0,L+.62,0],[.115,.11,.06],{color:0x94754a})
    turned(w,'truck','wood',0x94754a,[[.05,L+.6],[.075,L+.62],[.075,L+.66],[0,L+.68]],{n:w.detail(12,8,4)})
    turned(w,'hounds','steel',iron,[[.070,L-.03],[.088,L-.03],[.088,L+.04],[.066,L+.04]],{n:w.detail(12,8,4)})
    furl(w,'sail',[-.02,.55,.215],[-.0,6.9,.17],.15,{color:tanned,ties:8})
    spar(w,'sprit',[-.02,.35,-.16],[.0,7.5,-.13],[.04,.05,.03],{color:0xa2865a,n:w.detail(8,6,4),steps:w.detail(4,2,1)})
    if (w.lod!=='far') for (const [i,y] of [.75,3.2,6.6].entries()) w.sweep('parrel.'+i,'cloth',standing,path(10,t=>[.15*cos(t*TAU),y+.02*sin(t*TAU*2),.01+.24*sin(t*TAU)]),.014,{n:w.detail(4,3,3),closed:true})
    for (const s of signs) line(w,'shroud.'+s,[0,L,s*.06],[0,.03,s*1.61],w.detail(.016,.016,.02))
    w.rig='stay'
    w.sweep('forestay','cloth',standing,[[0,0,0],[0,1,0]],w.detail(.017,.017,.02),{n:w.detail(6,4,3),cap:false,grain:.035,wear:0,dirt:0})
    w.rig='fixed'
    b.bindings.set('stay',mesh=>({stay})=>{
      // Column Y of the rig matrix carries the length.
      for (const k of [4,5,6]) mesh.matrix.elements[k]*=stay
    })
    // Casks aft of the mast, sacks before it and beside it.
    const R=.29,F=m.floor+.004,row=(i,x,y,zs)=>()=>{
      if (w.lod==='far') cask(w,'cask.'+i,[x,y,0],R,2*max(...zs)+.86)
      else zs.forEach((z,k)=>cask(w,'cask.'+i+'.'+k,[x+.02*(rnd(w.seed,i*3+k)-.5),y,z],R,.85,{tone:tone(w,i*3+k,oak)}))
    }
    const bags=(i,x,y,z0,count)=>()=>{
      if (w.lod==='far') return chest(w,'sack.'+i,[x-.33,x+.33],[y-.14,y+.13],[-z0-.22,z0+.22],{name:'cloth',color:0xb8a67e})
      for (let k=0;k<count;k++) sack(w,'sack.'+i+'.'+k,[x+.05*(rnd(w.seed,i*7+k)-.5),y,mix(-z0,z0,k/(count-1))],[.35,.145,.25],i*7+k)
    }
    const low=path(6,(_,i)=>row(i,-3.98+i*.605,F+R,[-.89,0,.89]))
    const high=path(5,(_,i)=>row(i+10,-3.68+i*.605,F+R+.515,[-.92,.92]))
    cargo(w,b,[...low.slice(1,5),low[0],low[5],bags(20,.42,F+.14,1.0,5),bags(21,1.17,F+.14,1.0,5),bags(22,1.92,F+.14,1.0,5),bags(23,2.67,F+.14,1.0,5),
      bags(24,5.35,F+.14,.85,4),bags(25,6.05,F+.14,.7,4),low[6],...high,bags(26,.80,F+.41,.95,5),bags(27,1.55,F+.41,.95,5),bags(28,2.30,F+.41,.95,5),
      bags(29,1.18,F+.68,.9,5),bags(30,5.7,F+.41,.72,4)])
  },

  towBarge(w,b,m) {
    // Open clinker hull without a cabin: raised ends, cross beams, a towing mast and a steering sweep.
    const E=7.5,q=x=>max(0,(abs(x)-3)/(E-3)),sheer=x=>1.02+(x>0?1.0:.85)*q(x)**2.2,rise=x=>1.02*max(0,(abs(x)-4)/(E-4))**1.9
    const h=flat({ends:[-E,E],bottom:rise,top:sheer,chine:x=>.16+1.02*(1-q(x)**2.2),rail:x=>.24+1.24*(1-q(x)**2.6)})
    const us=stations(w,34,18,10),color=coat(w,{line:m.light+.30,side:0x6d563b}),T=.034
    planking(w,'side',h,{us,strakes:6,coarse:[6,2],split:1,thick:T,lap:.022,color,inner:0x77634a})
    floors(w,h,us)
    const width=(x,v)=>h.off(h.station(x,v),v,-T)[2],edge=v=>u=>max(.02,h.off(u,v,-T)[2]+.012)
    ceiling(w,h,us,10,m.floor,T,0x7d6a50)
    strake(w,'rail',h,us,1,[.11,.055],{level:true,shift:-.02,lift:.022,color:0x75614a,wear:.4})
    if (w.lod!=='far') strake(w,'rub',h,us,.74,[.045,.09],{shift:.03,color:0x4a3b2b})
    for (const s of signs) {
      const id=s>0?'bow':'stern',p=[0,.5,1].map(v=>h.at(s>0?1:0,v)),x0=s>0?5.5:5.0
      bar(w,'head.'+id,p.map((c,i)=>[[c[0]+s*.02,c[1]+(i-1)*.03,0],[0,0,c[2]+.03],[.055,0,0]]),{color:0x5b4834})
      stick(w,'post.'+id,[s*(E-.02),p[1][1],0],[s*(E+.05),p[2][1]+.28,0],[.07,0,0],[0,0,.07],{color:0x4b3c2c,wear:.4})
      const run=path(w.detail(7,4,2),t=>h.station(s*mix(x0,E-.12,t),.9)),y=x=>sheer(x)-.13
      decking(w,'deck.'+id,s>0?run:run.reverse(),7,edge(.9),(u,z)=>{const x=h.at(u,.9)[0];return [x,y(x),z]},{color:0x86745a})
      stick(w,'beam.'+id,[s*(x0-.02),y(x0)-.09,-width(s*x0,.86)],[s*(x0-.02),y(x0)-.09,width(s*x0,.86)],[.06,0,0],[0,.08,0],{color:0x5f4c37})
      if (w.lod!=='far') for (const k of signs) chest(w,'bitt.'+id+'.'+k,[s*(x0+.62)-.055,s*(x0+.62)+.055],[y(x0+.62)-.05,y(x0+.62)+.36],[k*.5-.055,k*.5+.055],{color:0x54432f,wear:.5})
    }
    // Beams across the hold sit on the rail and tie the sides together.
    for (const [i,x] of [-2.9,m.mast[0]-.17].entries()) stick(w,'cross.'+i,[x,sheer(x)+.03,-width(x,1)-.10],[x,sheer(x)+.03,width(x,1)+.10],[.075,0,0],[0,.06,0],{color:tone(w,i+3,old),wear:.4})
    if (w.lod!=='far') for (const [i,x] of [-4.3,-3.5,-2.7,-1.9,-1.1,-.3,.5,1.3,2.1,2.9,3.7,4.5].entries()) for (const s of signs) {
      const at=v=>{const p=h.off(h.station(x,v),v,-T-.03);return [p[0],p[1],s*p[2]]}
      stick(w,'frame.'+i+'.'+s,at(.13),at(.96),[.045,0,0],[0,0,.034],{color:tone(w,i+7,old)})
    }
    // The tow rope leaves the masthead high above the bank. Two shrouds and a forestay hold the mast.
    const [xm,H]=m.mast,X=E-.02
    spar(w,'mast',[xm,m.floor-.02,0],[xm,H,0],[.10,.095,.055],{color:0x94754a})
    turned(w,'tow.collar','steel',iron,[[.062,H-.42],[.080,H-.42],[.080,H-.36],[.060,H-.36]],{at:[xm,0,0],n:w.detail(12,8,4)})
    turned(w,'truck','wood',0x94754a,[[.05,H-.02],[.072,H],[.072,H+.05],[0,H+.07]],{at:[xm,0,0],n:w.detail(12,8,4)})
    for (const s of signs) line(w,'shroud.'+s,[xm,H-.40,s*.05],[xm-1.1,sheer(xm-1.1)+.03,s*(width(xm-1.1,1)+.01)],w.detail(.014,.014,.018))
    line(w,'forestay',[xm+.04,H-.40,0],[X,sheer(E)+.20,0],w.detail(.014,.014,.018))
    // Steering sweep on the sternpost, blade in the wake.
    const grip=[-5.35,2.55,0],blade=[-10.6,.34,0],dir=mul(sub(blade,grip),1/Math.hypot(blade[0]-grip[0],blade[1]-grip[1])),along=(t,o=0)=>add(add(grip,mul(dir,t)),[dir[1]*o,-dir[0]*o,0]),L=Math.hypot(blade[0]-grip[0],blade[1]-grip[1])
    spar(w,'sweep',grip,along(L-1.3),[.028,.058,.045],{color:0xa2865a})
    slab(w,'sweep.blade',[along(L-1.75,.045),along(L-1.2,.17),along(L-.02,.19),along(L,-.19),along(L-1.2,-.17),along(L-1.75,-.045)].map(p=>[p[0],p[1]]),.022,0x8d7048)
    const cross=(-E-.03-grip[0])/dir[0],lash=along(cross)
    if (near(w)) for (const k of [-.05,0,.05]) w.sweep('lashing.'+k,'cloth',standing,path(12,t=>add(lash,[k+.02*cos(t*TAU),-.03+.115*sin(t*TAU),.095*cos(t*TAU)])),.014,{n:4,closed:true})
    if (near(w)) flake(w,'rope',[6.35,sheer(6.35)-.12,0],.17,.018,3)
    // Casks lie aft of the mast, sacks before it.
    const R=.29,F=m.floor+.004,row=(i,x,y,zs)=>()=>{
      if (w.lod==='far') cask(w,'cask.'+i,[x,y,0],R,2*max(...zs)+.86)
      else zs.forEach((z,k)=>cask(w,'cask.'+i+'.'+k,[x+.02*(rnd(w.seed,i*3+k)-.5),y,z],R,.80,{tone:tone(w,i*3+k,oak)}))
    }
    const bags=(i,x,y,z0,count)=>()=>{
      if (w.lod==='far') return chest(w,'sack.'+i,[x-.33,x+.33],[y-.14,y+.13],[-z0-.2,z0+.2],{name:'cloth',color:0xb8a67e})
      for (let k=0;k<count;k++) sack(w,'sack.'+i+'.'+k,[x+.05*(rnd(w.seed,i*7+k)-.5),y,mix(-z0,z0,k/(count-1))],[.35,.145,.23],i*7+k)
    }
    cargo(w,b,[...path(6,(_,i)=>row(i,-3.55+i*.605,F+R,[-.42,.42])),bags(20,1.65,F+.14,.72,4),bags(21,2.40,F+.14,.72,4),bags(22,3.15,F+.14,.68,4),
      ...path(5,(_,i)=>row(i+10,-3.25+i*.605,F+R+.515,[-.42,.42])),bags(23,3.85,F+.14,.5,3),bags(24,2.02,F+.41,.66,4),bags(25,2.77,F+.41,.62,4)])
  },

  coastalSailer(w,b,m) {
    const rail=t=>3.55+1.02*limit((t-.45)/.55)**2+.95*limit((.45-t)/.45)**2.2,D=.74
    const h=rounded({half:2.66,heel:.12,keel:.26,rail,full:3,
      fore:v=>8.5+2.05*(1-(1-v)**2.2),aft:v=>-9.95-.62*v,
      bow:{from:.60,fine:[1.35,2.9],blunt:.62},stern:{from:.42,fine:[1.12,2.7],blunt:.72}})
    const us=stations(w,40,20,10),paint=paintOf(w.plan),T=.08
    // The deck follows the sheer with a little camber.
    const deckY=(u,z=0)=>rail(crowd(u))-D+.09*(1-(z/2.6)**2),low=u=>h.level(u,deckY(u,2.6)-.03),wale=.845
    const color=coat(w,{line:m.draught,side:0x4b3a29,band:paint,from:wale+.012})
    planking(w,'plank',h,{us,strakes:15,coarse:[9,5],split:wale+.012,thick:T,color,inner:0x8b7a5d,from:low})
    const edge=u=>max(.01,h.off(u,low(u),-T)[2]+.03)
    decking(w,'deck',us,20,edge,(u,z)=>[h.off(u,low(u),-T)[0],deckY(u,z),z],{color:0x9b8a6b})
    strake(w,'cap',h,us,1,[.24,.07],{level:true,shift:-.05,lift:.03,color:0x7a6243,wear:.35})
    if (w.lod!=='far') strake(w,'wale',h,us,wale,[.07,.17],{shift:.025,color:0x2f261e})
    if (near(w)) strake(w,'wale.low',h,us,wale-.09,[.06,.14],{shift:.02,color:0x2f261e})
    // Backbone and rudder.
    backbone(w,'keel',[[-10.02,.26],[-5,.26],[2,.26],[8.55,.26]],.13,.13,.13)
    backbone(w,'stem',[[7.9,.24],...path(w.detail(12,7,4),v=>h.at(1,v).slice(0,2)),[10.62,4.98]],.136,.17,.10,{color:0x3a2e23})
    backbone(w,'sternpost',[[-10.62,4.42],[-10.36,3.0],[-10.1,1.5],[-9.95,.14]],.12,.13,.08,{color:0x3a2e23})
    slab(w,'rudder',[[-10.17,.16],[-11.05,.20],[-11.12,1.0],[-11.02,2.3],[-11.0,3.2],[-11.06,4.78],[-10.80,4.80],[-10.72,4.2],[-10.44,2.6],[-10.28,1.3]],.075,0x3a2e23)
    bar(w,'tiller',[[[-11.1,4.70,0],[0,0,.065],[0,.07,0]],[[-10.2,4.70,0],[0,0,.055],[0,.06,0]],[[-8.4,4.62,0],[0,0,.03],[0,.032,0]]],{color:0x7d6446,wear:.5})
    if (w.lod!=='far') for (const [i,[x,y]] of [[-10.05,.7],[-10.28,2.0],[-10.55,3.5]].entries()) stick(w,'pintle.'+i,[x+.12,y,0],[x-.62,y+.03,0],[0,0,.135],[0,.035,0],{name:'steel',color:iron})
    deckhouse(w,b,h,deckY,T)
    rigging(w,b,m,h,deckY)
  },
}

/** Flat plate cut to an outline in the X/Y plane, with its own edge faces. */
function slab(w,id,outline,half,color) {
  w.b.plate(id,'wood',outline.map(p=>p.slice()),2*half,{color,bevel:.004,wear:.12,dirt:.1})
}

// Low living shelter at the stern of the barge.
function shelter(w) {
  const [x0,x1]=[-6.68,-4.5],W=1.14,eave=2.02,top=2.36,foot=.48
  const arch=t=>{const a=2*t-1;return [top-(top-eave)*abs(a)**2.1,a*(W+.09)]}
  const wall=[0x6a563d,0x7a654a,0x5e4c37]
  for (const s of signs) {
    const n=w.detail(9,3,1)
    for (let i=0;i<n;i++) stick(w,'cabin.side.'+s+'.'+i,[mix(x0,x1,(i+.5)/n),foot,s*W],[mix(x0,x1,(i+.5)/n),eave+.02,s*W],[(x1-x0)/n/2-(n>1?.005:0),0,0],[0,0,.025+.004*(i%2)],{color:tone(w,i+s+60,wall)})
    // Gable boards follow the arch of the roof.
    const X=s>0?x1:x0,k=w.detail(10,5,4)
    for (const face of signs) shell(w,'cabin.gable.'+s+'.'+face,'wood',k*2,2,(i,j)=>{
      const c=i>>1,t=(c+(i&1))/k,a=2*t-1,z=a*W
      return {p:[X+s*face*.022,j?top-.02-(top-eave)*abs(a)**2.1:foot,z],n:[s*face,0,0],uv:[j*1.7,z],light:.82+.3*rnd(w.seed,c+s*9+70),color:tinted(wall[1])}
    },{})
  }
  const n=w.detail(14,8,4)
  for (const [id,lift,side] of [['under',0,-1],['cover',.045,1]]) shell(w,'cabin.roof.'+id,'wood',n+1,2,(i,j)=>{
    const [y,z]=arch(i/n),a=2*i/n-1,d=Math.hypot(1,.6*a)
    return {p:[j?x1+.13:x0-.13,y+lift,z],n:[0,side/d,side*.6*a/d],uv:[j*2.4,z],color:tinted(side>0?0x3a332b:0x5d4c38),light:.9+.2*rnd(w.seed,i+80)}
  },{})
  for (const s of signs) {
    const X=s>0?x1+.13:x0-.13
    bar(w,'cabin.barge.'+s,path(n,t=>{const [y,z]=arch(t);return [[X,y+.02,z],[.018,0,0],[0,.045,0]]}),{color:0x54432f})
    const [y]=arch(1)
    if (w.lod!=='far') stick(w,'cabin.eave.'+s,[x0-.13,y+.02,s*(W+.09)],[x1+.13,y+.02,s*(W+.09)],[0,0,.018],[0,.045,0],{color:0x54432f})
  }
  // Door towards the hold, one shutter on each side and a stove pipe.
  chest(w,'cabin.door',[x1+.018,x1+.05],[.52,1.97],[-.75,-.13],{color:0x43352a})
  if (w.lod!=='far') for (const s of signs) chest(w,'cabin.shutter.'+s,[-5.85,-5.35],[1.50,1.86],[s*(W+.02),s*(W+.052)].sort((a,b)=>a-b),{name:'paint',color:dull(paintOf(w.plan))})
  turned(w,'cabin.pipe','steel',0x37342f,[[.06,2.2],[.06,2.80],[.11,2.80],[.11,2.83],[0,2.88]],{at:[-6.2,0,.55],n:w.detail(12,8,4)})
}
const tinted=hex=>new Color(hex)

function deckhouse(w,b,h,deckY,T) {
  const at=(x,z=0)=>deckY(h.station(x,.9),z),far=w.lod==='far'
  // Main hatch under battened canvas, fore hatch and the cabin trunk.
  for (const [id,x0,x1,z,up] of far?[['main',-2.9,1.0,1.15,.36]]:[['main',-2.9,1.0,1.15,.36],['fore',4.7,5.7,.55,.34]]) {
    const y=at((x0+x1)/2)-.12
    for (const s of signs) {
      stick(w,'hatch.'+id+'.side.'+s,[x0,y+up/2,s*z],[x1,y+up/2,s*z],[0,0,.05],[0,up/2+.06,0],{color:0x6b553b})
      stick(w,'hatch.'+id+'.end.'+s,[s>0?x1:x0,y+up/2,-z],[s>0?x1:x0,y+up/2,z],[.05,0,0],[0,up/2+.055,0],{color:0x6b553b})
    }
    const n=w.detail(10,5,2),k=w.detail(12,5,2)
    w.skin('hatch.'+id+'.cover','cloth',0x5d5a4c,k,n,(u,v)=>{
      const X=mix(x0-.03,x1+.03,u),q=2*v-1
      return [X,y+up+.075+.07*(1-q*q)-.012*(near(w)?abs(sin(u*PI*4)):0),-q*(z+.03),X/.28,q*z/.28,.9+.12*sin(u*21+q*4)]
    },{reverse:false,wear:.05,dirt:.1})
    if (!far) for (const s of signs) stick(w,'hatch.'+id+'.batten.'+s,[x0+.05,y+up-.02,s*(z+.063)],[x1-.05,y+up-.02,s*(z+.063)],[0,0,.014],[0,.035,0],{color:0x8b7350})
  }
  const y=at(-4.4)-.12,H=.98
  chest(w,'cabin',[-5.35,-3.55],[y,y+H],[-.95,.95],{color:0x7b6343})
  chest(w,'cabin.top',[-5.43,-3.47],[y+H,y+H+.06],[-1.03,1.03],{color:0x5d4a34})
  if (!far) {
    chest(w,'cabin.slide',[-4.25,-3.50],[y+H+.06,y+H+.12],[-.35,.35],{color:0x6b553b})
    chest(w,'cabin.door',[-3.56,-3.52],[y+.12,y+H-.02],[-.32,.32],{color:0x43352a})
    for (const s of signs) for (const x of [-4.95,-4.3]) chest(w,'cabin.light.'+s+'.'+x,[x-.16,x+.16],[y+.5,y+.76],[s*.94,s*.965].sort((a,b)=>a-b),{name:'glass',color:0x2a3133})
  }
  // Windlass between two bitts, with the bowsprit heel ahead of it.
  const Y=at(6.75)-.08
  if (!far) for (const s of signs) chest(w,'windlass.bitt.'+s,[6.62,6.88],[Y,Y+1.0],[s*.92,s*1.08].sort((a,b)=>a-b),{color:0x5a4732})
  turned(w,'windlass','wood',0x86693f,far?[[0,-1.42],[.17,-1.42],[.17,1.42],[0,1.42]]:[[0,-1.42],[.11,-1.42],[.14,-1.1],[.19,-.9],[.21,0],[.19,.9],[.14,1.1],[.11,1.42],[0,1.42]],{at:[6.75,Y+.62,0],axis:'z',n:w.detail(8,8,4)})
  if (!far) {
    turned(w,'pump','wood',0x6b553b,[[.09,0],[.09,.75],[.115,.76],[.115,.84],[0,.84]],{at:[1.75,at(1.75)-.03,-.75],n:w.detail(12,8,4)})
    line(w,'pump.brake',[1.75,at(1.75)+.85,-.75],[1.15,at(1.75)+1.0,-.75],.022,{color:0x86693f,name:'wood'})
    cask(w,'water.cask',[-3.2,at(-3.2,1.6)+.29,1.62],.27,.8,{axis:'x'})
    for (const [i,[x,z,r]] of [[3.6,1.35,.26],[7.7,.75,.30],[-7.2,-1.1,.24]].entries()) flake(w,'coil.'+i,[x,at(x,z)+.0,z],r,.024,3)
    // Bulwark stanchions stand on the deck edge.
    const run=w.detail(17,9,0)
    for (let i=0;i<=run;i++) for (const s of signs) {
      const u=mix(.12,.90,i/run),v=h.level(u,deckY(u,2.6)),p=h.off(u,v,-T-.05),t=h.off(u,.985,-T-.05)
      stick(w,'stanchion.'+s+'.'+i,[p[0],p[1]-.02,s*p[2]],[t[0],t[1],s*t[2]],[.055,0,0],[0,0,.05],{color:0x86745a,ends:false})
    }
  }
  // Catheads with an anchor on each bow.
  for (const s of signs) {
    const u=h.station(8.35,1),p=h.at(u,1),Yc=p[1]+.13
    stick(w,'cathead.'+s,[p[0]-.55,Yc-.05,s*(p[2]-.75)],[p[0]+.28,Yc+.08,s*(p[2]+.42)],[.06,0,-s*.05],[0,.075,0],{color:0x4b3c2c})
    if (far) continue
    const v=.74,q=h.off(u,v,.22),top=[p[0]+.24,Yc-.12,s*(p[2]+.36)],foot=[q[0]-.35,q[1]-.55,s*(h.off(h.station(q[0]-.35,.55),h.level(h.station(q[0]-.35,.55),q[1]-.55),.12)[2])]
    b.rod('anchor.shank.'+s,'steel',top,foot,.045,{color:0x2e2c29,n:w.detail(8,5,4)})
    w.sweep('anchor.arms.'+s,'steel',0x2e2c29,path(w.detail(8,4,2),t=>{const a=2*t-1;return [foot[0]+a*.62,foot[1]+.34*a*a,foot[2]+s*.02]}),t=>.02+.045*(1-abs(2*t-1)),{n:w.detail(6,4,4)})
    stick(w,'anchor.stock.'+s,[top[0]-.6,top[1]-.12,top[2]+s*.02],[top[0]+.6,top[1]-.12,top[2]+s*.02],[0,.055,0],[0,0,.055],{color:0x4b3c2c})
  }
}

function rigging(w,b,m,h,deckY) {
  const [xm,xz]=m.masts,far=w.lod==='far',close=near(w)
  const foot=x=>deckY(h.station(x,.9))-.1
  const Hm=12.9,Hz=10.4,yellow=0xa4824f
  spar(w,'mast.main',[xm,foot(xm),0],[xm,13.9,0],[.21,.20,.13],{color:yellow})
  spar(w,'topmast',[xm+.23,12.6,0],[xm+.23,19.9,0],[.105,.10,.05],{color:yellow,n:w.detail(10,8,4)})
  spar(w,'mast.mizzen',[xz,foot(xz),0],[xz,12.6,0],[.16,.15,.065],{color:yellow})
  for (const [id,x,y,r] of [['main',xm+.23,19.9,.05],['mizzen',xz,12.6,.065]]) turned(w,'truck.'+id,'wood',yellow,[[r,y-.01],[r+.04,y],[r+.04,y+.05],[0,y+.08]],{at:[x,0,0],n:w.detail(12,8,4)})
  if (!far) {
    for (const y of [12.75,13.65]) chest(w,'cap.'+y,[xm-.24,xm+.38],[y,y+.09],[-.22,.22],{color:0x4b3c2c})
    for (const [id,x,r] of [['main',xm,.21],['mizzen',xz,.16]]) turned(w,'coat.'+id,'cloth',0x4e493d,[[r+.10,0],[r+.09,.05],[r+.005,.22]],{at:[x,foot(x)+.1,0],n:w.detail(12,8,4)})
  }
  // Bowsprit and jib boom.
  const S=[7.35,4.05,0],T=[15.25,6.42,0],along=t=>add(S,mul(sub(T,S),t))
  spar(w,'bowsprit',S,T,[.17,.16,.055],{color:yellow})
  furl(w,'jib',add(along(.47),[0,.24,0]),add(along(.86),[0,.19,0]),.15,{ties:5})
  // Lowered gaff, furled sail and boom of each mast.
  for (const [id,x,boom,gaff,r] of [['main',xm,[[-.22,4.72],[-7.65,5.10]],[[-.2,5.42],[-5.6,6.02]],.29],['mizzen',xz,[[-.17,5.02],[-5.75,5.46]],[[-.16,5.60],[-4.1,6.10]],.22]]) {
    const at=([dx,y],z=0)=>[x+dx,y,z],[a,c]=boom,[g,e]=gaff
    spar(w,id+'.boom',at(a),at(c),[r*.40,r*.46,r*.30],{color:yellow})
    spar(w,id+'.gaff',at(g),at(e),[r*.34,r*.36,r*.22],{color:yellow,n:w.detail(10,8,4)})
    const k=(p,q,t)=>[mix(p[0],q[0],t),mix(p[1],q[1],t)],s0=k(a,c,.03),s1=k(a,c,e[0]/c[0])
    furl(w,id+'.sail',at([s0[0],mix(s0[1],g[1],.52)]),at([s1[0],mix(s1[1],e[1],.45)]),r*1.15,{squash:1.12,ties:id==='main'?9:7})
    const head=id==='main'?Hm:Hz
    // Topping lift, throat and peak halyards.
    line(w,id+'.lift',[x-.05,head,0],at([c[0]+.12,c[1]]),.014)
    line(w,id+'.throat',[x-.16,head-.2,0],at([g[0]-.05,g[1]]),.016)
    if (!far) {
      const peak=[mix(g[0],e[0],.62),mix(g[1],e[1],.62)+.05]
      line(w,id+'.peak',[x-.10,head+.55,0],at(peak),.014)
      line(w,id+'.peak.2',[x-.10,head+.35,0],at([mix(g[0],e[0],.95),e[1]]),.014)
      for (const [i,p] of [at([g[0]-.05,g[1]+.18]),[x-.17,head-.3,0],at([peak[0]+.05,peak[1]+.12])].entries()) b.ball(id+'.block.'+i,'wood',p,[.06,.10,.045],{color:0x4b3c2c,n:w.detail(8,5,4)})
      const y=foot(x+c[0]+.4)
      const hook=id==='main'?[x-6.6,y+.15,0]:[-9.75,4.62,0]
      for (const s of signs) line(w,id+'.sheet.'+s,at([id==='main'?-6.7:-4.0,mix(a[1],c[1],id==='main'?.87:.7)-.08],s*.05),add(hook,[0,0,s*.12]),.014,{color:0x8d7650})
    }
  }
  // Stays from the masts to the stem and the bowsprit.
  line(w,'forestay',[xm+.1,Hm,0],[10.62,4.95,0],.024)
  line(w,'jibstay',[xm+.15,13.6,0],along(.86),.018)
  line(w,'topstay',[xm+.27,19.3,0],along(.985),.014)
  line(w,'spring',[xz+.08,Hz+.6,0],[xm-.18,Hm+.3,0],.015)
  if (!far) {
    line(w,'bobstay',along(.80),[10.05,2.35,0],.022,{color:0x2c2a27})
    for (const s of signs) {
      const u=h.station(9.3,.88),p=h.at(u,.88)
      line(w,'bowsprit.guy.'+s,along(.78),[p[0],p[1],s*p[2]],.015)
      line(w,'backstay.'+s,[xm+.2,19.2,0],railAt(h,-1.9,s,.03),.013)
    }
  }
  // Shrouds spread to chain plates outside the rail and carry the ratlines.
  for (const [id,x,head,count,spread] of [['main',xm,Hm,4,.62],['mizzen',xz,Hz,3,.55]]) for (const s of signs) {
    const n=far?2:count,base=i=>railAt(h,x+.12-(far?i*(count-1):i)*spread,s,.10),top=[x-.03,head,s*.10]
    const low=path(n-1,(_,i)=>base(i)),raise=.95,up=(p,y)=>{const t=(y-p[1])/(top[1]-p[1]);return add(p,mul(sub(top,p),t))}
    low.forEach((p,i)=>{
      line(w,id+'.shroud.'+s+'.'+i,far?p:up(p,p[1]+raise),top,w.detail(.017,.017,.022))
      if (far) return
      for (const [j,d] of close?[[0,.12],[1,raise]]:[[1,raise]]) {
        const q=up(p,p[1]+d)
        b.rod(id+'.deadeye.'+s+'.'+i+'.'+j,'wood',add(q,[0,0,-.045]),add(q,[0,0,.045]),.085,{color:0x3a2e23,n:w.detail(10,6,4)})
      }
      for (const j of w.detail([-1,0,1],[0],[])) line(w,id+'.lanyard.'+s+'.'+i+'.'+j,add(up(p,p[1]+.14),[j*.045,0,0]),add(up(p,p[1]+raise-.02),[j*.045,0,0]),.010)
      // Chain plate down to the wale.
      const e=railAt(h,p[0],s,.06,.865)
      stick(w,id+'.plate.'+s+'.'+i,[p[0],p[1]+.10,p[2]],e,[.03,0,0],[0,0,.012],{name:'steel',color:iron})
    })
    const y0=low[0][1]+raise+.35,rungs=w.detail(Math.floor((head-1.6-y0)/.42),6,0)
    for (let i=0;i<rungs;i++) {
      const y=y0+i*(head-1.6-y0)/rungs
      line(w,id+'.ratline.'+s+'.'+i,up(low[0],y),up(low.at(-1),y),.009,{n:3})
    }
    if (close) stick(w,id+'.sheer.'+s,up(low[0],low[0][1]+raise+.16),up(low.at(-1),low.at(-1)[1]+raise+.16),[0,0,.022],[0,.022,0],{color:0x5a4732})
  }
}
/** Point outside the hull at a height v, d metres clear of the planks. */
function railAt(h,x,s,d,v=1) {
  const p=h.off(h.station(x,v),v,d)
  return [p[0],p[1],s*p[2]]
}
export function emit(b,plan) {
  emitters[plan.kind](crafted(b),b,plan.measures)
}
