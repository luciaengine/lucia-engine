import { signs } from '../geometry.js'
import { add, sub, mul, unit, cross } from '../math.js'
import { TAU, path, mix, smooth, curve, sheetThickness } from '../skin.js'
import { cord, tone, turned, iron } from '../craft.js'
import { stackTie, trapCentres, fykeRings, throatOf } from './riverside-plans.js'

const {sin,cos,PI}=Math
const withies=[0xae7a45,0x936138,0xba884d,0xc39860,0x986a40]
const bark=[0x69432d,0x895335,0x805133,0xa07041]
const reed=(w,k)=>tone(w,k,withies)
const root=(w,k)=>tone(w,k,bark)
const damp=(x,y,z)=>.16+.63*smooth(.107,.01,y+.012*sin(16*x+24*z))

// A creel is widest below the shoulder. Its flatter back faces the wearer.
// The weave alternates on both sides of the stakes and runs through the lid.
export function creel(w,m) {
  const b=w.b,near=b.near,far=b.far,N=w.detail(40,28,16),courses=w.detail(25,15,7)
  const [rx,rz]=m.rim,[bx,bz]=m.belly,[sx,sz]=m.slot,[,hy,hz]=m.hinge
  const side=(u,t,d=0)=>{
    const a=TAU*u,g=sin(PI*t)**.76,r=mix(m.foot[0],rx,t)+(bx-m.foot[0]-.0045)*g
    const z=mix(m.foot[1],rz,t)+(bz-m.foot[1]-.003)*g
    return [(r+d)*sin(a),mix(.007,m.height,t),(z+d)*cos(a)*(1-m.flat*Math.max(0,-cos(a)))]
  }
  const cover=(u,t,d=0)=>{
    const a=u*TAU
    return [sin(a)*mix(sx,rx,t),.239-.012*t*t+d,cos(a)*mix(sz,rz,t)*(1-m.flat*t*Math.max(0,-cos(a)))]
  }
  const border=(id,at,r,key,normal=[0,1,0])=>{
    const f=u=>at(u)
    w.sweep(id,far?'cloth':'wood',root(w,key),path(N,f),r,{n:w.detail(8,6,4),closed:true,normal,wear:.39,dirt:damp})
    if(near)for(const e of signs)w.sweep(id+'.braid.'+e,'wood',reed(w,key+e),path(N*4,u=>{
      const a=TAU*u,g=a*N/2,k=.87*r*e
      return add(f(u),[sin(a)*cos(g)*k,sin(g)*k,cos(a)*cos(g)*k])
    }),.0019,{n:4,closed:true,dirt:damp})
  }
  function weave(id,at,rows,top=false) {
    // At distance keep the alternating light of the courses in one surface.
    if(far) {
      w.skin(id,'cloth',0x9f754a,N*2,rows*2,(u,t,i,j)=>{
        const ridge=j%2,turn=(i+Math.floor(j/2))%2
        return [...at(u,t,ridge?.003*turn:-.0015),u*2,t,ridge?.76+.41*turn:.4+.13*turn]
      },{seam:true,reverse:top,dirt:damp})
      return
    }
    for(let i=0;i<N;i++) {
      const u=i/N
      w.sweep(id+'.stake.'+i,'wood',root(w,i+8),path(top?4:8,t=>at(u,t)),top?.0021:.0036,
        {n:w.detail(5,4,3),cap:false,dirt:damp})
    }
    for(let j=0;j<rows;j++){
      w.skin(id+'.course.'+j,'cloth',reed(w,j*9+17),N*2,2,(u,v)=>{
        const t=(j+.06+.88*v)/rows,p=cos(TAU*u*N/2)*(j%2?1:-1)
        const d=(top?.0034:.0045)*p+.0011*sin(v*PI)
        return [...at(u,t,d),u*3+j*.31,v*.035,.67+.25*sin(PI*v)+.14*p]
      },{seam:true,reverse:top,dirt:top?.13:damp,wear:top?.34:.17})
    }
  }
  border('base',u=>side(u,0),.007,2)
  border('rim',u=>side(u,1),.006,9)
  weave('willow',side,courses)
  // The cut ends of the stakes turn in under the woven bottom.
  for(const s of far?[1]:signs)w.skin('bottom.'+s,far?'cloth':'wood',reed(w,42),N,w.detail(14,7,2),(u,v,i,j)=>{
    const [x,,z]=side(u,0)
    return [x*v,.009+.0035*s,z*v,x*v/.28,z*v/.28,.59+.15*((i+j)%2)]
  },{seam:true,centre:true,reverse:s>0&&!far,dirt:damp})
  const leather=0x5d3523,edge=0x8c5433
  for(const s of signs){
    const x=s*.08
    w.sweep('pin.'+s,far?'cloth':'steel',iron,[[x-.026,hy,hz],[x+.026,hy,hz]],.004,{n:w.detail(10,6,4)})
    for(const k of signs) {
      const px=x+k*.015,u=.5-Math.asin(px/rx)/TAU,p=side(u,1)
      const path=[[px,.178,p[2]-.015],[px,.207,p[2]-.009],[px,.215,hz],[px,hy,hz-.0065],
        [px,hy+.006,hz],[px,hy,hz+.006],[px,.213,p[2]]]
      w.sweep('hinge.'+s+'.'+k,'cloth',leather,path,[.0065,.0022],{normal:[1,0,0],n:w.detail(8,6,4),wear:.41})
      if(near)b.rod('hinge.peg.'+s+'.'+k,'brass',[px,.186,p[2]-.019],[px,.186,p[2]],.0028,{color:0xb78a48,n:10})
    }
    w.rig='lid'
    const z=cover(.5-Math.asin(x/rx)/TAU,1)[2]
    w.sweep('hinge.tab.'+s,'cloth',edge,[[x,.22,z+.018],[x,.22,z],[x,hy-.006,hz],
      [x,hy,hz-.006],[x,hy+.006,hz],[x,.234,z],[x,.236,z+.025]],[.011,.0024],
      {normal:[1,0,0],n:w.detail(8,6,4),wear:.46})
    w.rig='fixed'
    // Shoulder strap eyes turn back into the side binding.
    const ear=path(w.detail(18,10,6),t=>[s*(.165+.032*sin(PI*t)**.54),.17+.02*sin(PI*t),.033*cos(PI*t)])
    w.sweep('ear.'+s,'cloth',edge,ear,[.008,.0038],{normal:[0,1,0],n:w.detail(8,6,4),wear:.7})
    if(!far)for(const k of signs) {
      const x=s*.184
      w.sweep('ear.foot.'+s+'.'+k,'cloth',leather,[[x,.145,k*.032],[x,.168,k*.032],[x-.011*s,.2,k*.032]],
        [.013,.0035],{normal:[0,0,1],n:6})
      b.ball('ear.stud.'+s+'.'+k,'brass',[x+s*.003,.163,k*.032],[.0025,.004,.004],{n:8,color:0xb78a48})
    }
  }
  w.sweep('tab.keeper','cloth',leather,[[0,.141,.136],[0,.18,.132],[0,.211,.12]],[.018,.004],{normal:[1,0,0],n:8})
  b.rod('stud',far?'cloth':'brass',[0,.18,.126],[0,.18,.148],.004,{n:w.detail(12,8,5),color:0xb99056})
  b.ball('stud.head',far?'cloth':'brass',[0,.18,.148],[.007,.007,.003],{n:w.detail(12,8,5),color:0xc39c56})
  w.rig='lid'
  weave('lid',cover,w.detail(12,7,3),true)
  border('lid.edge',u=>cover(u,1),.006,14)
  border('slot',u=>cover(u,0),.005,11)
  const tongue=[[0,.239,.062],[0,.236,.102],[0,.231,.117],[0,.22,.125]]
  w.sweep('tongue','cloth',edge,tongue,[.019,.0034],{normal:[1,0,0],n:w.detail(10,6,4),wear:.58,cap:false})
  // Open-bottom slot slips up off the brass button when the lid swings.
  const outline=[[-.019,.22],[-.018,.20],[-.017,.18],[-.016,.164],[-.012,.16],[-.008,.16],[-.008,.18],[-.006,.186],[0,.189],
    [.006,.186],[.008,.18],[.008,.16],[.012,.16],[.016,.164],[.017,.18],[.018,.20],[.019,.22]]
  b.plate('tongue.slit','cloth',outline,.006,{rig:'lid',color:edge,wear:.58,bevel:.0003,
    warp:(x,y,z)=>[x,y,z+.125+.023*(1-Math.max(0,(y-.16)/.06)**1.7)]})
  if(near) {
    for(const s of signs)w.sweep('tongue.seam.'+s,'cloth',0xc69e67,[
      ...tongue.map(([,y,z],i)=>[s*.014,y+(i<3?.003:.0005),z+(i<2?0:.0029)]),
      ...path(7,t=>[s*(.014-.003*t),.219-.054*t,.128+.023*(1-((.059-.054*t)/.06)**1.7)])],.00068,{n:4})
    b.rod('tongue.rivet','brass',[0,.227,.072],[0,.244,.072],.0035,{rig:'lid',color:0xb78b4b,n:10})
  }
  w.rig='fixed'
}

// Split willow stakes run the length of the pot. Narrow pairs of weavers
// exchange places at each gap, with the stake between them at the crossing.
function osiers(w,id,count,profile,at,bands,seed) {
  const far=w.lod==='far',n=profile.length-1,delta=TAU/count
  const stake=(i,x)=>delta*(i+.1*sin(6*x+i*2.7)+.33*x)
  for(let i=0;i<count;i++) {
    const c=id.endsWith('funnel')?root(w,seed+7*i):reed(w,seed+7*i)
    const points=profile.map(([x,r])=>at(x,r,stake(i,x)))
    const width=r=>Math.min(w.detail(.0055,.009,.012),r*delta*.395)
    if(far) {
      w.skin(id+'.stake.'+i,'cloth',c,1,n,(u,v,k,j)=>{
        const [x,r]=profile[j],a=stake(i,x)+(2*u-1)*width(r)/r
        return [...at(x,r,a),x/.28,u*.03,.55+.55*u]
      },{dirt:damp})
    } else {
      const a=stake(i,0)
      w.sweep(id+'.stake.'+i,'wood',c,points,(t,j)=>[width(profile[j][1]),.0024],
        {normal:[0,-sin(a),cos(a)],n:4,cap:false,dirt:damp,wear:.08,
          light:(t,u)=>.87+.14*cos(TAU*2*u)+.09*sin(17*t+i)})
    }
  }
  for(const [j,[x,r]] of bands.entries()){
    if(far) {
      // Follow the reduced profile so a band never sinks into the shoulder.
      const k=profile.findIndex(([p])=>p>=x),[x0,r0]=profile[k-1],[x1,r1]=profile[k]
      w.skin(id+'.wale.'+j,'cloth',root(w,j+seed),count,1,(u,v,i)=>{
        const q=x+(2*v-1)*.006,h=mix(r0,r1,(q-x0)/(x1-x0))+.0011
        return [...at(q,h,stake(i%count,q)),u,v*.04,.64+.44*v]
      },{seam:true,dirt:damp})
      continue
    }
    for(const s of signs) {
      const c=root(w,seed+118+j*3+s),width=w.lod==='near'?.0034:.0043
      w.skin(id+'.weaver.'+j+'.'+s,'cloth',c,count,2,(u,v,i)=>{
        const turn=s*(i%2?1:-1),a=stake(i%count,x),h=r+.0037*turn+.0012*turn*sin(v*PI)
        const q=x+width*(2*v-1+s*.96)+.00085*sin(4*TAU*u+j)
        return [...at(q,h,a),u*TAU*r/.28,v*.025,.65+.34*sin(PI*v)+.075*turn]
      },{seam:true,dirt:damp})
    }
  }
}

function pot(w,m,id,[,y,z],seed) {
  const near=w.lod==='near',far=w.lod==='far',R=m.radius,half=m.length/2
  const at=(x,r,a)=>[x,y+r*cos(a),z+r*sin(a)]
  const shape=[[-half+.008,m.mouth],[-.44,.137],[-.335,R-.009],[-.15,R-.009],[.045,R-.009],
    [.16,.137],[.265,.122],[.355,.093],[.426,.061],[.465,.049],[half-.006,.048]]
  const section=x=>{
    const i=shape.findIndex(([p])=>x<=p)
    if(i<=0)return shape[0][1]
    const [a,r]=shape[i-1],[b,s]=shape[i]
    return mix(r,s,(x-a)/(b-a))
  }
  const hoops=[-.471,-.451,-.375,-.297,-.21,-.135,-.061,.012,.09,.169,.241,.305,.363,.411,.453,.48]
  const pick=(a,steps)=>a.filter((_,i)=>steps.includes(i))
  osiers(w,id+'.wall',w.detail(68,40,28),far?pick(shape,[0,2,4,6,8,10]):shape,at,
    (far?pick(hoops,[0,5,9,12,15]):hoops).map(x=>[x,section(x)]),seed)
  // The return cone leaves an open throat, with its narrow ends pointing in.
  const inside=[[-half+.008,m.mouth],[-.45,.103],[-.39,.075],[-.31,.048],[-.23,m.throat]]
  osiers(w,id+'.funnel',w.detail(44,24,16),far?pick(inside,[0,2,4]):inside,at,
    far?[]:inside.slice(1,-1),seed+301)
  const rim=(name,x,r,t,k)=>{
    w.sweep(id+'.'+name,'wood',root(w,k+seed),path(w.detail(40,24,12),u=>at(x,r,TAU*u)),t,
      {closed:true,n:w.detail(6,5,4),normal:[0,1,0],wear:.38,dirt:damp})
  }
  rim('lip',-half+.008,m.mouth,.008,55)
  rim('throat',-.233,m.throat,.0036,32)
  rim('neck',half-.008,.048,.006,19)
  for(const [i,x] of m.bearings.entries())rim('hoop.'+i,x,R-.006,.006,i+73)
  if(near){
    // Inclined stitches hold the wall and funnel together on the lip.
    for(let i=0;i<28;i++) {
      const a=TAU*i/28
      cord(w,id+'.seizing.'+i,path(7,t=>at(-half+.008+.009*cos(t*TAU),m.mouth+.009*sin(t*TAU),a+.038*t)),
        .00165,{n:4,lay:0,cap:false,color:reed(w,i+seed)})
    }
  }
  // A removable wooden bung bears on the collar. The line is stopped under
  // its head and returns round the narrow part of the basket.
  const profile=far?[[0,.46],[.043,.46],[.049,.525],[0,.525]]:
    [[0,.456],[.036,.456],[.044,.495],[.052,.499],[.052,.505],[.035,.505],[.035,.516],[.045,.517],[.042,.525],[0,.525]]
  turned(w,id+'.bung','wood',root(w,seed+103),profile,{axis:'x',at:[0,y,z],n:w.detail(24,16,8),wear:.51,dirt:damp})
  const bind=(name,x,r,t)=>cord(w,id+'.'+name,path(w.detail(32,18,10),u=>at(x,r,u*TAU)),t,
    {closed:true,normal:[1,0,0],n:w.detail(6,5,3),lay:0,color:0x9a8154})
  bind('drawcord',.467,.054,.004)
  if(!far)bind('stop',.511,.038,.0037)
  const pts=[[.467,y+.054,z],[.475,y+.063,z+.004],[.498,y+.063,z+.006],
    [.509,y+.056,z+.003],[.511,y+(far?.05:.038),z]]
  cord(w,id+'.loop',far?pts:curve(pts,13),.0035,{color:0xaa9063,n:w.detail(6,4,3)})
}

// Both diagonals visit the very same knots. On a tube the last diamond
// wraps to the first, on a sheet each strand terminates on a bolt rope.
// Distant gear uses wider two-sided strips and keeps real holes in the mesh.
const twine=[0x675943,0x766047,0x574b36,0x887150,0x645844]
export function netting(w,id,at,cols,rows,wrap=false,thread=.00135,heaped=false) {
  const count=2*rows,r=thread*w.detail(1,1.42,2.4)
  for(const s of signs)for(let k=wrap?0:1-rows;k<cols;k++) {
    const start=wrap?0:Math.max(0,-2*k),end=wrap?count:Math.min(count,2*(cols-k))
    const sample=(j,offset=0)=>{
      const x=(k+j/2)/cols+(offset/cols),u=s>0?x:1-x
      return at(wrap?u-Math.floor(u):u,j/count)
    }
    const name=id+'.'+s+'.'+k,c=tone(w,k*11+267+s,twine)
    const knots=path(end-start,(_,i)=>sample(i+start))
    if(w.lod==='near') {
      w.sweep(name,'cloth',c,knots,t=>r*(.94+.08*cos(6*t+k)),
        {n:4,cap:false,light:(t,u)=>.90+.1*sin(8*t+k),wear:.05,dirt:.24})
    } else {
      // On a folded sheet the warp doubles back. Across each return
      // measure the width perpendicular to the actual run of string.
      // Vary the tilt so the strips remain visible from a low viewpoint.
      const a=k*2.4+s,normal=heaped?[.82*cos(a),1,.82*sin(a)]:null
      const dirs=knots.map((_,j)=>unit(normal?
        cross(normal,sub(knots[Math.min(j+1,end-start)],knots[Math.max(0,j-1)])):
        sub(sample(start+j,.012),sample(start+j,-.012))))
      w.skin(name,'cloth',c,1,end-start,(u,v,i,j)=>{
        return [...add(knots[j],mul(dirs[j],(2*u-1)*r*(heaped?1.52:1.35))),u*.02,v*2,.87]
      },{wear:.06,dirt:.25,reverse:!heaped&&s<0,normalOffset:heaped?0:s*sheetThickness/2})
    }
  }
}

export function fyke(w,m) {
  const rings=fykeRings(m),N=w.detail(36,24,12),rows=w.detail(8,5,3),[end,cy]=m.tie
  const circle=(x,y,r,t)=>[x,y+r*cos(TAU*t),r*sin(TAU*t)]
  const ring=(id,x,y,r,t,color,name='wood')=>w.sweep(id,name,color,path(N,u=>circle(x,y,r,u)),t,
    {closed:true,normal:[0,1,0],n:w.detail(8,5,4),dirt:damp,wear:.24})
  const stations=[...rings,{x:end,y:cy,r:.017}]
  // A little more belly in the top of each slack bay. The bottom seam
  // follows the ground. Gather the last bay into six pleats at the drawcord.
  const body=(u,v)=>{
    const f=v*5,i=Math.min(4,Math.floor(f)),a=stations[i],b=stations[i+1],d=f-i
    const y=mix(a.y,b.y,d),gather=i===4?d:0,belly=.010*sin(d*PI)
    const r=mix(a.r,b.r,d)-belly*.45+.006*gather*sin(6*TAU*u)
    return circle(mix(a.x,b.x,d),y-belly*.6,r,u)
  }
  netting(w,'bag',body,w.detail(28,20,10),rows*5,true)
  rings.forEach(({x,y,r},i)=>{
    ring('hoop.'+i,x,y,r,m.hoop,root(w,17+i))
    if(w.lod==='near')for(let j=0;j<14;j++){
      const a=j/14
      cord(w,'hitch.'+i+'.'+j,path(10,t=>
        circle(x+.0087*sin(t*TAU),y,r+.0087*cos(t*TAU),a+.003*sin(t*TAU))),.0017,
        {color:0xb19a71,n:4,closed:true,lay:0,dirt:damp})
    }
  })
  for(const i of [0,2]) {
    const a=rings[i],b=rings[i+1],[x,y]=throatOf(m,i),radius=m.throat[i/2]
    const f=(u,v)=>circle(mix(a.x,x,v),mix(a.y,y,v),mix(a.r,radius,1-(1-v)**1.37),u)
    netting(w,'funnel.'+i,f,w.detail(22,14,8),rows,true,.0014)
    ring('throat.'+i,x,y,radius,.0038,0x9a7f51,'cloth')
    for(let j=0;j<4;j++) {
      const t=(j+.5)/4
      cord(w,'stay.'+i+'.'+j,[f(t,1),circle(b.x,b.y,b.r,t)],.0024,{n:w.detail(5,4,3),color:0x72583b})
    }
  }
  for(const s of signs){
    const points=rings.map(({x,r,y})=>[x,y,s*(r+m.hoop+.008)])
    const overshoot=(p,d)=>[p[0]+d,p[1],p[2]]
    w.sweep('spreader.'+s,'wood',reed(w,61+s),[overshoot(points[0],-.032),...points,overshoot(points.at(-1),.032)],
      .008,{n:w.detail(9,6,4),wear:.47})
    if(w.lod!=='far')for(const [i,p] of points.entries()){
      // Square lashing behind the hoop, then out over the horizontal spar.
      for(const d of [.010,.015]){
        const turns=[[0,d,-.025],[d,d,-.016],[d,d,0],[d,0,.010],[d,-d,0],[d,-d,-.016],
          [0,-d,-.025],[-d,-d,-.016],[-d,-d,0],[-d,0,.010],[-d,d,0],[-d,d,-.016],[0,d,-.025]]
        cord(w,'lashing.'+s+'.'+i+'.'+d,curve(turns.map(([x,y,z])=>add(p,[x,y,s*z])),w.detail(24,16,12)),
          .0023,{n:5,color:0x96805a,lay:0,closed:true})
      }
    }
  }
  const frill=(u,t)=>{
    const a=TAU*u,g=smooth(.2,.8,t),r=.017+g*(.008+.005*cos(7*a))
    return circle(end-.003+t*(.066+.004*sin(7*a)),cy-.004*t,r,u)
  }
  w.skin('gather','cloth',0x756144,w.detail(42,21,10),w.detail(9,5,3),(u,v)=>
    [...frill(u,v),u,v*.22,.8+.17*cos(7*TAU*u)],{seam:true,dirt:.6})
  w.skin('purse','cloth',0x514330,w.detail(28,14,8),2,(u,v)=>
    [...circle(end+.014*v,cy,.021*v,u),u,v*.06,.48+.4*v],{seam:true,centre:true})
  if(w.lod!=='far')for(let j=0;j<14;j++)
    cord(w,'gather.fold.'+j,path(6,t=>frill(j/14,t)),.0016,{color:tone(w,j,twine),n:4,lay:0})
  cord(w,'closing.cord',path(w.detail(42,26,14),t=>circle(end+.014*t,cy,.021+.005*t,t*2.35)),.004,
    {color:0xc9a166,lay:0,n:w.detail(8,6,4)})
  const tail=[[end+.013,cy-.015,.02],[1.053,.011,.036],[1.12,.004,.052],
    [1.207,.004,.119],[1.18,.004,.135],[1.087,.004,.085],[1.05,.004,.074],[1.024,.004,.097]]
  cord(w,'tail',w.lod==='far'?tail:curve(tail,w.detail(44,23,10)),.004,
    {n:w.detail(7,5,4),color:0xb59662,dirt:damp})
}

export function traps(w,m) {
  if(!m.count)return pot(w,m,'pot',[0,m.radius,0],10)
  const centres=trapCentres(m)
  centres.forEach((c,i)=>pot(w,m,'pot.'+i,c,10+i*128))
  // Tangent stretches and three 120 degree arcs enclose the stack. The
  // lowest point of each binding, rather than a cut-off hoop, bears the load.
  for(const [i,x] of m.bearings.entries()){
    const points=[]
    for(const [j,k] of [1,2,0].entries()){
      const [,y,z]=centres[k]
      points.push(...path(w.detail(18,10,5),t=>{
        const a=PI-(j+t)*TAU/3,r=m.radius+stackTie
        return [x,y+r*cos(a),z+r*sin(a)]
      }))
    }
    points.push(points[0])
    cord(w,'stack.tie.'+i,points,stackTie,{closed:true,lay:0,normal:[1,0,0],n:w.detail(8,6,4),color:0xc2a36e,wear:.36})
    const [,y]=centres[2],h=y+m.radius+stackTie
    if(w.lod!=='far')cord(w,'stack.knot.'+i,path(30,t=>{
      const a=TAU*t*2.5
      return [x+.008*sin(a),h+.008*cos(a),.024*(t-.5)]
    }),.0035,{color:0x836043,n:w.detail(5,4,3),lay:0})
  }
}
