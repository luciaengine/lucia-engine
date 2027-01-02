import { Color } from 'three'
import { signs } from '../geometry.js'
import { TAU, mix, rnd, path, smooth, noise, limit } from '../skin.js'
import { mortiseOf } from './handcraft-plans.js'
import { crafted, outdoor, beam, pole, cord, block, stone, sheet, log, tone, wobble, oak, pine, iron, linen } from '../craft.js'

const {sin,cos}=Math,coal=[0x1f1c1a,0x2b2724,0x171514],rock=[0x8b867a,0x7b7568,0x99917f,0x6f6a60]
// Flat top of a sawn or hewn stump with growth rings and axe marks.
function stump(w,r,h,cuts,flare=0) {
  log(w,'stump',[0,0,0],[0,h,0],r,{key:3,n:w.detail(40,24,16),flare,rings:w.detail(22,6,2)})
  for (let i=0;i<cuts;i++) {
    const a=TAU*rnd(w.seed,50+i),q=r*.6*rnd(w.seed,70+i),x=q*cos(a),z=q*sin(a),t=(rnd(w.seed,90+i)-.5)*1.4,l=.03+.05*rnd(w.seed,30+i)
    w.skin('cut.'+i,'wood',i%3?0x3f2c1d:0xd0ad7c,1,w.detail(4,2,1),(u,v)=>{
      const s=(v-.5)*2,k=(u-.5)*.007*(1-s*s*.96)
      return [x+cos(t)*s*l-sin(t)*k,h+.0006,z+sin(t)*s*l+cos(t)*k,u,v,1]
    })
  }
}
// Field stones laid in broken courses around a rounded rectangle or ring.
function masonry(w,id,outline,length,courses,depth,o={}) {
  let y=0
  courses.forEach((h,j)=>{
    const n=Math.round(length/o.pitch),shift=j%2*.5+.2*rnd(w.seed,j+5)
    for (let i=0;i<n;i++) {
      const k=j*97+i,[x,z,a]=outline((i+shift)/n)
      stone(w,id+'.'+j+'.'+i,[x,y+h*(j?.5:.505),z],[length/n*(.485+.03*rnd(w.seed,k)),h*.51,depth],
        {key:k+2,turn:a,color:tone(w,k,rock),rough:.06,edge:.42,n:w.detail(16,8,8)})
    }
    y+=h
  })
}
const rectangle=(hx,hz)=>t=>{
  const p=(t%1)*4*(hx+hz)
  if (p<2*hx) return [p-hx,hz,0]
  if (p<2*hx+2*hz) return [hx,hz-(p-2*hx),Math.PI/2]
  if (p<4*hx+2*hz) return [hx-(p-2*hx-2*hz),-hz,0]
  return [-hx,-hz+(p-4*hx-2*hz),Math.PI/2]
}
function embers(w,id,rx,rz,y,n) {
  for (let i=0;i<n;i++) {
    const a=i*2.39996,q=Math.sqrt((i+.5)/n),r=.030+.022*rnd(w.seed,200+i)
    stone(w,id+'.'+i,[rx*q*cos(a),y+.05*(1-q*q)+.01*rnd(w.seed,i),rz*q*sin(a)],[r,r*.7,r*.8],
      {name:'earth',key:300+i,turn:a,color:q<.55&&i%3===0?0xc4501c:q>.8?0x8f8880:tone(w,400+i,coal),rough:.2,n:w.detail(7,6,4),dirt:0})
  }
}

const young=[0xc99d66,0xbf915b,0xd0a873],old=[0x857a6b,0x786e61,0x90836f]
/**
 * Hewn beam along X with its underside centre at the given point. Broad axe facets,
 * uneven chamfers, drying checks and ringed end grain; wear greys the surface.
 * mortise is an open slot in the top as [start,end,half width,depth].
 */
function hewn(w,id,[ox,oy,oz],{length:L,height:H,width:D,tenon=0},{key=1,fine=1,mortise=null}={}) {
  const single=id==='beam',age=w.level,x0=-L/2,x1=L/2-tenon,B=x1-x0,c=Math.min(.014,.09*Math.min(H,D)),R=k=>rnd(w.seed,key*53+k)
  const fresh=new Color(young[Math.floor(R(1)*3)]),grey=new Color(old[Math.floor(R(2)*3)]),dark=new Color(0x2a2018),shade=new Color()
  // Section corners anticlockwise seen from +X: the odd edges are chamfers.
  const corner=(k,x)=>{
    const e=c*(single?1.12+.55*wobble(w.seed,key*17+k%8,(x-x0)/B,9):.75+.25*wobble(w.seed,key*31+k%8,(x-x0)/B,3)),h=H/2,d=D/2
    const [y,z]=[[-h+c,d],[h-e,d],[h,d-e],[h,-d+e],[h-e,-d],[-h+c,-d],[-h,-d+c],[-h,d-c]][k%8]
    return [x,h+y,z]
  }
  const normal=[[0,0,1],[0,1,1],[0,1,0],[0,1,-1],[0,0,-1],[0,-1,-1],[0,-1,0],[0,-1,1]]
  const hollow=(k,f,x)=>{
    if ((!single&&w.lod==='far')||k===6) return 0
    let edge=Math.min(1,(x-x0)/.03,(x1-x)/.03)*Math.min(1,f*5,(1-f)*5)
    if (mortise&&k===2) edge*=limit(Math.max(mortise[0]-x,x-mortise[1],Math.abs((.5-f)*(D-2*c))-mortise[2])/.02)
    const lane=Math.floor(f*2.999),t=(x-x0)/.115+R(k*9+lane)*5+f*.8
    return Math.max(0,edge)*(.0004+(single?.0034:.0021)*Math.sin(Math.PI*(t%1))**2)*(.5+R(k*31+lane*7+Math.floor(t)))
  }
  const at=(k,f,x,lift=0)=>{
    const a=corner(k,x),b=corner(k+1,x),d=lift-hollow(k,f,x)
    return a.map((v,i)=>mix(v,b[i],f)+(k%2?0:normal[k][i]*d)+[ox,oy,oz][i])
  }
  const tint=(k,f,x)=>{
    const s=(x-x0)/.28,v=(k*.37+f*.4+R(5))
    const streak=noise(s*.05+R(6),v,9,120),broad=noise(s*.11+R(7),v,7,9)
    // Grain sweeps around the dark heart of occasional branch knots.
    if (single && !(k%2)) {
      const centre=.32+.38*R(263+k),dx=(x-x0-B*centre)/.061,dy=(f-.53)*(k%4?D:H)/.021
      const r=Math.hypot(dx,dy+.25*sin(dx))
      if (r<2.6) {
        const curl=.2*cos(16*r)*limit(2.6-r)
        return shade.copy(fresh).lerp(grey,age).multiplyScalar(.39+.61*limit(r-.4)+curl)
      }
    }
    const weather=limit(age*1.15-.12+.5*streak*age+.35*broad*age+(k===2?.12*age:0))
    shade.copy(fresh).lerp(grey,weather).multiplyScalar(1+.24*streak+.13*broad-(k===6?.12:0))
    if (single) {
      const end=limit(1-Math.min(x-x0,x1-x)/.145)
      shade.multiplyScalar(1-.32*age*end+(k%2?.09:0))
    }
    if (w.lod!=='far') shade.multiplyScalar(1-70*hollow(k,f,x))
    return shade
  }
  const o={wear:.08,dirt:.08},steps=l=>w.detail(Math.max(2,Math.min(150,Math.round(l*38*fine))),Math.max(1,Math.min(40,Math.round(l*8*fine))),single?Math.min(12,Math.ceil(l*5)):1)
  const patch=(name,k,f0,f1,a,b,nu)=>w.skin(name,'wood',0xffffff,nu,steps(b-a),(u,v)=>{
    const f=mix(f0,f1,u),x=mix(a,b,v),p=at(k,f,x)
    return [...p,(x-x0)/.28+R(8),(k*.31+f*(k%4?D:H)/.28)+R(9),1,0,tint(k,f,x)]
  },{reverse:true,...o})
  const lanes=w.detail(fine<1?4:single?12:9,single?5:3,single?2:1)
  for (let k=0;k<8;k++) {
    if (k!==2||!mortise) {patch(id+'.face.'+k,k,0,1,x0,x1,k%2?1:lanes);continue}
    // The top is laid around the slot, whose walls and floor follow below.
    const [a,b,h,depth]=mortise,q=h/(D-2*c),lo=.5-q,hi=.5+q
    patch(id+'.top.start',2,0,1,x0,a,lanes)
    patch(id+'.top.end',2,0,1,b,x1,lanes)
    patch(id+'.top.front',2,0,lo,a,b,Math.max(1,lanes>>1))
    patch(id+'.top.back',2,hi,1,a,b,Math.max(1,lanes>>1))
    const y=oy+H,z=[oz+h,oz-h],wall=(name,p,q,l)=>w.skin(id+'.mortise.'+name,'wood',0xffffff,1,w.detail(4,2,1),(u,v)=>{
      const s=p.map((n,i)=>mix(n,q[i],u))
      return [s[0]+ox,y-v*depth,s[1],s[0]/.28+u*.1,v*depth/.28,1-.55*v,0,shade.copy(fresh).lerp(grey,age*.55).multiplyScalar(l)]
    },{reverse:true,...o})
    wall('front',[b,z[0]],[a,z[0]],.82)
    wall('back',[a,z[1]],[b,z[1]],.94)
    wall('left',[a,z[0]],[a,z[1]],.74)
    wall('right',[b,z[1]],[b,z[0]],.74)
    w.skin(id+'.mortise.floor','wood',0xffffff,1,1,(u,v)=>[mix(a,b,v)+ox,y-depth,mix(z[0],z[1],u),v,u*.2,.42,0,shade.copy(fresh).lerp(grey,age*.55)],{reverse:true,...o})
  }
  // End grain: rings around a pith that rarely sits in the middle.
  const py=H*(.5+.34*(R(11)-.5)),pz=D*.38*(R(12)-.5),pitch=mix(.011,.015,R(13))
  const grain=(name,x,dir,outline,rings)=>{
    const m=outline.length,mid=outline.reduce((s,p)=>[s[0]+p[0]/m,s[1]+p[1]/m],[0,0])
    w.skin(name,'wood',0xffffff,m,rings,(u,v,i)=>{
      const p=outline[i%m],y=mix(mid[0],p[0],v),z=mix(mid[1],p[1],v),r=Math.hypot(y-py,(z-pz)*.93)
      const a=Math.atan2(y-py,z-pz),ring=w.lod==='near'?Math.cos(TAU*(r/pitch+.07*Math.sin(3*a+key)+.03*Math.sin(5*a))):0
      shade.copy(fresh).lerp(grey,age*.8).multiplyScalar((.80+.13*ring+.10*noise(y*3+.5,z*3+.5,40,40))*(1-.22*limit(1-r/.012)))
      return [x+ox,y+oy,z+oz,y/.28,z/.28,1,0,shade]
    },{centre:true,seam:true,reverse:dir<0,...o})
  }
  const section=x=>Array.from({length:8},(_,k)=>path(k%2?1:w.detail(fine<1?8:18,3,1),t=>at(k,t,x).map((v,i)=>v-[ox,oy,oz][i])).slice(0,-1)).flat().map(p=>[p[1],p[2]])
  const rows=w.detail(fine<1?15:36,3,1)
  grain(id+'.end.left',x0,-1,section(x0),rows)
  grain(id+'.end.right',x1,1,section(x1),rows)
  if (tenon) {
    const h=H*.4,d=D/6,q=.003,box=[[-h+q,d],[h-q,d],[h,d-q],[h,-d+q],[h-q,-d],[-h+q,-d],[-h,-d+q],[-h,d-q]].map(([y,z])=>[H/2+y,z])
    const n=w.detail(6,2,1),line=box.flatMap((p,k)=>path(k%2?1:n,t=>[mix(p[0],box[(k+1)%8][0],t),mix(p[1],box[(k+1)%8][1],t)]).slice(0,-1))
    for (let k=0;k<8;k++) w.skin(id+'.tenon.'+k,'wood',0xffffff,1,w.detail(8,3,1),(u,v)=>{
      const p=box[k],r=box[(k+1)%8],x=mix(x1,L/2,v)
      return [x+ox,mix(p[0],r[0],u)+oy,mix(p[1],r[1],u)+oz,x/.28,k*.3+u*.4,.78+.2*limit(v*4),0,shade.copy(fresh).lerp(grey,age*.6).multiplyScalar(1+.2*noise(x*.4+R(14),k*.3+u*.2,9,90))]
    },{reverse:true,...o})
    grain(id+'.tenon.end',L/2,1,line,w.detail(20,3,1))
  }
  if (w.lod==='far') return
  // Drying checks open from the pith. The widest one runs on along a side.
  const open=mix(.0012,.0052,age),count=w.detail(fine<1?4:6,3,0)
  for (const [e,x,dir] of [[0,x0,-1],...(tenon?[]:[[1,x1,1]])]) for (let i=0;i<count;i++) {
    const a=(i+.55*R(20+e*9+i))*TAU/count,C=cos(a),S=sin(a)
    const far=Math.min(((S>0?H-.004:.004)-py)/(S||1e-9),((C>0?D/2-.004:-D/2+.004)-pz)/(C||1e-9)),l=far*(i?.45+.4*R(40+e*9+i):1),t=open*(i?.35+.4*R(60+e*9+i):1)
    w.skin(id+'.check.'+e+'.'+i,'wood',0xffffff,1,w.detail(7,3,1),(u,v)=>{
      const q=l*(.06+.94*v),k=(u-.5)*t*(i?4*v*(1-v)+.05:.25+.75*v),j=.0025*sin(v*9+i)*v*(1-v)*4
      return [x+dir*.0005+ox,py+S*q+C*(k+j)+oy,pz+C*q-S*(k+j)+oz,u*.02,v,1,0,dark]
    },{reverse:dir<0,wear:0,dirt:0})
  }
  for (let i=0;i<w.detail(fine<1?3:7,2,0);i++) {
    const k=[0,4,2][i%3],f=.25+.5*R(80+i),l=B*(i<2?.22+.2*R(90+i):.06+.12*R(90+i)),a=i<2?x0+.004:x0+(B-l)*R(100+i),t=open*(i<2?.8:.5)/(k%4?D:H)
    if (mortise&&k===2&&a<mortise[1]+.02&&a+l>mortise[0]-.02) continue
    w.skin(id+'.split.'+i,'wood',0xffffff,1,w.detail(Math.max(4,Math.round(l*44)),4,1),(u,v)=>{
      const x=a+l*v,g=f+.018*sin(v*7+i)+(u-.5)*t*2*(i<2?1-v:4*v*(1-v))
      return [...at(k,g,x,.0007),v,u*.02,1,0,dark]
    },{reverse:true,wear:0,dirt:0})
  }
}

const emitters={
  anvilBlock(w,b,m) {
    const [r,h]=m.block,H=m.face
    stump(w,r,h,0)
    for (const y of [.09,.43]) b.lathe('band.'+y,'steel',[[r*1.03,y],[r*1.085,y],[r*1.085,y+.035],[r*1.03,y+.035]],{color:iron,wear:.3,n:b.detail(48,28,18)})
    const o={cut:.006,wear:.35,dirt:.12},c=0x55534e
    block(w,'foot','steel',c,[[h,.155,.115],[h+.03,.155,.115],[h+.055,.12,.085]],o)
    block(w,'waist','steel',c,[[h+.05,.105,.07],[h+.09,.078,.048],[h+.125,.082,.047],[h+.16,.125,.050,-.01]],o)
    block(w,'body','steel',c,[[h+.155,.13,.049,-.015],[h+.185,.185,.0515,-.025],[H-.018,.190,.0525,-.03]],o)
    block(w,'face','steel',0x9a968c,[[H-.018,.190,.0525,-.03],[H,.1895,.052,-.03]],{cut:.002,wear:.6})
    // The horn swells from the table and rises to a blunt tip.
    w.sweep('horn','steel',0x6d6a63,path(w.detail(16,10,6),t=>[mix(.13,m.horn,t),H-.062+.036*t*t,0]),
      t=>[.046*(1-t**2.2)+.006,.048*(1-t**2)+.006],{n:w.detail(22,14,9),wear:.5,dirt:.05})
    b.box('hardy','steel',[m.hardy[0],H+.0002,0],[.024,.0012,.024],{color:0x15120f,radius:0})
    b.rod('pritchel','steel',[m.hardy[0]+.045,H-.001,.02],[m.hardy[0]+.045,H+.0008,.02],.0065,{color:0x15120f})
    for (const x of signs) for (const z of signs) {
      w.sweep('spike.'+x+'.'+z,'steel',iron,[[x*.172,h-.004,z*.07],[x*.172,h+.045,z*.07],[x*.160,h+.052,z*.07],[x*.135,h+.044,z*.07]],.006,{n:w.detail(7,5,4)})
    }
  },
  forgeHearth(w,b,m) {
    block(w,'core','clay',0x5c564c,[[0,.50,.32],[m.top,.50,.32]],{cut:.02})
    masonry(w,'wall',rectangle(.49,.31),3.2,[.17,.15,.16,.14,.12],.095,{pitch:.235})
    block(w,'bed','earth',0x2c2622,[[m.top-.02,.50,.32],[m.top+.012,.49,.31]],{cut:.03})
    const cap=rectangle(.475,.297)
    const n=w.detail(15,15,15)
    for (let i=0;i<n;i++) {
      const [x,z,a]=cap(i/n+.01)
      stone(w,'rim.'+i,[x,m.rim-.065,z],[.108,.063,.10],{key:600+i,turn:a,color:tone(w,650+i,rock),rough:.05,edge:.42,n:w.detail(16,8,8)})
    }
    embers(w,'coal',m.pit[0],m.pit[1],m.top+.035,w.detail(64,38,20))
    w.sweep('tuyere','steel',iron,[[m.tuyere[0]-.01,.80,0],[-.40,.80,0],[-.28,.785,0]],t=>mix(.034,.026,t),{n:w.detail(16,10,7)})
  },
  handBellows(w,b,m) {
    const [L,W]=m.board,[hx,hy]=m.hinge
    const outline=n=>path(n,t=>{                       // pear shape, narrow at the nozzle
      const a=t*TAU,x=-L*(.5-.5*cos(a)),q=(-x)/L
      return [x,W*Math.sin(a)**1*(.55+.62*q*(1-.35*q))/.92]
    })
    const board=(id,y,dir,rig)=>{
      const pts=outline(b.detail(40,24,14)).slice(0,-1).map(([x,z])=>[x*1.32+.02,-z])
      b.plate(id,'wood',pts,m.thick,{rig,rot:[-Math.PI/2,0,0],at:[rig==='fixed'?hx:0,y,0],color:tone(w,dir,oak),bevel:.003,wear:.35})
      const o=rig==='fixed'?hx:0
      w.rig=rig
      w.sweep(id+'.handle','wood',tone(w,dir,oak),[[o-.37,y,0],[o-.42,y,0],[o-.47,y,0]],t=>[.009,.022+.004*sin(t*TAU)],{n:w.detail(12,8,6),normal:[0,1,0]})
      w.rig='fixed'
    }
    board('lower',m.thick/2,1,'fixed')
    board('upper',m.thick/2,2,'top')
    b.ring('valve','brass',[-.20,m.thick,0],.026,.004,{rig:'top',color:0xa8854a})
    b.rod('valve.leather','rubber',[-.20,m.thick-.002,0],[-.20,m.thick+.0015,0],.024,{rig:'top',color:0x3a2418})
    block(w,'cheek','wood',tone(w,4,oak),[[0,.052,.045,hx+.035],[.052,.052,.045,hx+.035]],{cut:.008})
    w.sweep('nozzle','brass',0x9b7a42,[[hx+.08,.026,0],[hx+.10,.026,0],[hx+.12,.026,0],[m.nozzle,.026,0]],t=>t<.3?.022:mix(.019,.009,t),{n:w.detail(16,10,7),wear:.4})
    // Leather pleats are the same grid in every pose, only their fold changes.
    const n=w.detail(48,32,18),rows=w.detail(12,8,6),line=outline(n)
    const fold=open=>{
      const angle=m.closed+open*m.travel,c=cos(angle),s=sin(angle)
      return (i,j)=>{
        const [x,z]=line[i],v=j/rows,X=x*1.29,lo=[hx+X,m.thick-.003],hi=[hx+X*c,hy-X*s]
        const pleat=(1-Math.abs(((v*3)%1)*2-1))*(.030-.012*open)*Math.min(1,-x*9),k=1+(pleat/Math.max(.05,Math.hypot(x+L/2,z)))
        return [hx-L*.62+(mix(lo[0],hi[0],v)-hx+L*.62)*k,mix(lo[1],hi[1],v),z*k*.97]
      }
    }
    const rest=fold(w.plan.state.open)
    w.rig='leather'
    w.skin('pleats','rubber',0x6b4027,n,rows,(u,v,i,j)=>[...rest(i,j),u*4,v,.75+.4*(1-Math.abs(((v*3)%1)*2-1))],{seam:true,reverse:true,wear:.4})
    w.rig='fixed'
    b.bindings.set('leather',mesh=>{
      let last=w.plan.state.open
      const g=mesh.geometry,p=g.attributes.position
      return ({state})=>{
        if (state.open===last) return
        last=state.open
        const f=fold(last)
        for (let j=0;j<=rows;j++) for (let i=0;i<=n;i++) p.setXYZ(j*(n+1)+i,...f(i,j))
        p.needsUpdate=true
        g.computeVertexNormals();g.computeBoundingBox();g.computeBoundingSphere()
      }
    })
  },
  weightedLoom(w,b,m) {
    const X=m.width/2+.06,at=y=>mix(.24,0,y/1.9)
    for (const s of signs) {
      const c=tone(w,s+3,oak)
      beam(w,'post.'+s,[s*X,.004,at(0)],[s*X,1.9,at(1.9)],[.075,.06],{side:[1,0,0],color:c,key:s+4,cut:.008})
      pole(w,'prop.'+s,[s*X,.022,-.26],[s*X,1.55,at(1.55)-.03],.022,{color:tone(w,s+8,pine),key:s+9})
      pole(w,'crotch.'+s,[s*X,1.84,at(1.84)+.02],[s*X,1.90,at(1.9)+.085],[.02,.014],{color:c,key:s+20,steps:2})
      pole(w,'peg.'+s,[s*X,m.rodY-.03,at(m.rodY)+.02],[s*X,m.rodY-.005,at(m.rodY)+.17],[.016,.012],{color:c,key:s+30,steps:2})
    }
    pole(w,'beam',[-.76,m.beamY,.045],[.76,m.beamY,.045],.036,{color:tone(w,1,oak),key:40,bow:.001,n:w.detail(14,9,6)})
    pole(w,'shed',[-X,m.shedY,at(m.shedY)+.02],[X,m.shedY,at(m.shedY)+.02],.02,{color:tone(w,2,pine),key:41,bow:.002})
    pole(w,'heddle',[-X-.05,m.rodY+.02,at(m.rodY)+.115],[X+.05,m.rodY+.02,at(m.rodY)+.115],.014,{color:tone(w,6,pine),key:42,bow:.002})
    const half=m.width/2-.06,front=y=>at(y)+.085-.045*smooth(1.2,1.86,y),low=1.86-m.cloth
    sheet(w,'cloth',linen,w.detail(24,14,6),w.detail(12,8,3),(u,v)=>{
      const y=mix(1.87,low,v)
      return [mix(-half,half,u)*(1-.02*sin(v*Math.PI)),y,front(y)+.004*sin(u*17+v*5)]
    },{size:[1.1,m.cloth],light:(u,v)=>.9+.09*(Math.floor(v*11)%4===0?-3:1)*.5})
    // Two layers of warp part at the shed rod and end in clay rings.
    const count=w.detail(56,34,20),weights=14
    for (let i=0;i<count;i++) {
      const x=mix(-half,half,(i+.5)/count),back=i%2,end=.30+.02*rnd(w.seed,60+i)
      const z=back?at(m.shedY)-.02:at(m.shedY)+.05,p=[[x,low+.01,front(low)],[x,m.shedY,z],[x,end,back?.12:.24]]
      w.sweep('warp.'+i,'cloth',i%5?0xd9cfb4:0xb9ab88,p,w.detail(.0016,.0021,.003),{n:w.detail(4,3,3),cap:false})
    }
    for (let i=0;i<weights;i++) {
      const x=mix(-half,half,(i+.5)/weights),z=i%2?.12:.24,y=.255+.014*rnd(w.seed,80+i)
      b.ring('weight.'+i,'clay',[x,y,z],.034,.019,{axis:[1,.2*(rnd(w.seed,i)-.5),.25],color:tone(w,100+i,[0x9b6a4a,0x85583e,0xa97b58]),n:b.detail(20,12,8),sides:b.detail(10,7,5),dirt:.3})
      cord(w,'knot.'+i,[[x,y+.033,z],[x,.34,z]],.004,{n:w.detail(6,4,3)})
    }
  },
  hideFrame(w,b,m) {
    const q=m.width/2-.03,at=y=>mix(.30,-.04,y/m.height),P=(x,y,z=0)=>[x,y,at(y)+z]
    for (const s of signs) {
      pole(w,'side.'+s,P(s*q,.004),P(s*q,m.height),[.028,.022],{color:tone(w,s+2,oak),key:s+3,bow:.004})
      pole(w,'prop.'+s,[s*q,.006,-.34],[s*q,1.42,at(1.42)-.04],[.022,.018],{color:tone(w,s+5,pine),key:s+7,bow:.004})
      const y=s>0?1.46:.24
      pole(w,'rail.'+s,P(-.67,y,.045),P(.67,y,.045),.023,{color:tone(w,s+11,oak),key:s+13,bow:.003})
      for (const x of signs) cord(w,'lash.'+s+'.'+x,path(w.detail(60,36,18),t=>{
        const a=t*TAU*4,k=a%(2*TAU)<TAU?1:-1
        return P(x*q+.038*cos(a),y+.038*k*cos(a)+.012*(t-.5),.022+.052*sin(a))
      }),.004,{n:w.detail(6,4,3)})
    }
    // The skin keeps four stretched legs and a scalloped edge between lacings.
    const [hx,hy]=m.hide,mid=.85,edge=a=>{
      const leg=Math.max(0,Math.abs(sin(2*a)))**6
      return .80+.27*leg+.022*cos(20*a)
    }
    const n=w.detail(80,40,24),shape=(a,k)=>[hx*edge(a)*cos(a)*k*1.15,mid+hy*edge(a)*sin(a)*k]
    w.skin('hide','cloth',0xc9ab82,n,w.detail(10,6,3),(u,v)=>{
      const a=TAU*u,[x,y]=shape(a,v)
      return [...P(x,y,.03+.012*sin(7*x+3*y)*v*(1-v)*4),x/.28,y/.28,.94-.25*Math.max(0,v-.8)*5*.6+.09*sin(5*a+v*6)*v]
    },{seam:true,centre:true,wear:.1,dirt:.05})
    for (let i=0;i<20;i++) {
      const a=TAU*i/20,[x,y]=shape(a,.98),far=Math.abs(cos(a))*1.1>Math.abs(sin(a))
      const end=far?P(Math.sign(cos(a))*q,y+.05*sin(a)):P(x*1.12,sin(a)>0?1.46:.24,.045)
      cord(w,'lace.'+i,[P(x,y,.03),end],.0032,{n:w.detail(5,4,3)})
    }
  },
  choppingBlock(w,b,m) {
    stump(w,m.radius,m.top,w.detail(22,12,6),.2)
  },
  hewnBeam(w,b,m) {
    hewn(w,'beam',[0,0,0],m,{key:3,mortise:m.mortise?mortiseOf(m):null})
  },
  beamStack(w,b,m) {
    const [h,d]=m.section,z=(m.across-1)/2*m.pitch
    for (const x of [-1,0,1]) beam(w,'bearer.'+x,[x*.85,m.bearer/2,-.40],[x*.85,m.bearer/2,.40],[.12,m.bearer],{side:[1,0,0],color:tone(w,x+3,[0x6f5a43,0x7a664d]),key:x+4,cut:.008})
    for (let j=0;j<m.layers;j++) {
      const y=m.bearer+j*(h+m.batten)
      for (let i=0;i<m.across;i++) {
        const k=j*m.across+i,a=rnd(w.seed,k+40)-.5
        hewn(w,'beam.'+k,[a*.06,y,i*m.pitch-z],{length:m.length-.03*rnd(w.seed,k+60),height:h,width:d,tenon:0},{key:k*7+9,fine:.42})
      }
      if (j<m.layers-1) for (const x of [-1,0,1]) beam(w,'batten.'+j+'.'+x,[x*.85+.02*(rnd(w.seed,j*3+x+90)-.5),y+h+m.batten/2,-.385],[x*.85,y+h+m.batten/2,.385],[.045,m.batten],{side:[1,0,0],color:tone(w,j*3+x+20,pine),key:j*3+x+30,cut:.002})
    }
  },
  clayOven(w,b,m) {
    const R=m.radius,H=m.height,[mw,mh]=m.mouth
    b.rod('fill','clay',[0,.002,0],[0,m.base-.02,0],.50,{color:0x6b6254,n:b.detail(28,18,12)})
    masonry(w,'base',t=>[.505*cos(t*TAU),.505*sin(t*TAU),-t*TAU+Math.PI/2],TAU*.505,[.16,.15],.09,{pitch:.24})
    const y0=m.base-.005,n=w.detail(56,32,20),rows=w.detail(20,12,8)
    w.skin('dome','clay',0xa9835c,n,rows,(u,v)=>{
      const a=u*TAU,e=v*Math.PI/2,r=R*Math.max(0,cos(e))**.82*(1+.014*sin(3*a+1)+.010*sin(7*a+5*v))
      const soot=smooth(.55,1,sin(a))*smooth(.2,.55,v)*smooth(1,.7,v)
      return [r*cos(a),y0+H*sin(e)*(1+.008*sin(5*a)),r*sin(a),u*7,v*3,(.92+.10*sin(9*a+13*v)*sin(5*v+a))*(1-.62*soot)]
    },{seam:true,poles:true,reverse:true,dirt:.2})
    // Arched mouth: a thick lip around a dark throat.
    const arch=(k,n)=>path(n,t=>{const a=Math.PI*t;return [(mw/2+k)*cos(a),m.sole+(mh-mw/2)+(mw/2+k)*sin(a)]})
    const steps=w.detail(20,12,8),line=[[mw/2+.035,m.sole-.005],...arch(.035,steps),[-mw/2-.035,m.sole-.005]]
    w.sweep('lip','clay',0x9b7450,line.map(([x,y])=>[x,y,m.mouthZ-.075]),[.045,.105],{n:w.detail(14,9,6),normal:[1,0,0]})
    b.plate('throat','clay',[[mw/2+.02,m.sole-.005],...arch(.02,steps),[-mw/2-.02,m.sole-.005]],.02,{at:[0,0,m.mouthZ-.10],color:0x1d1613,bevel:0})
    block(w,'sill','clay',tone(w,9,rock),[[m.base-.07,.24,.12,0,.535],[m.sole,.235,.115,0,.535]],{cut:.015})
    b.ring('vent','clay',[0,m.base+H-.012,0],.045,.018,{color:0x8d6a4a,n:b.detail(24,14,10)})
    b.rod('vent.throat','clay',[0,m.base+H-.03,0],[0,m.base+H-.008,0],.036,{color:0x1d1613})
  },
}
export function emit(b,plan) {
  emitters[plan.kind]((plan.kind==='choppingBlock'?outdoor:crafted)(b),b,plan.measures)
}
