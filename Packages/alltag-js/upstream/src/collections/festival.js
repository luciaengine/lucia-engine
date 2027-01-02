import { signs } from '../geometry.js'
import { X, Y, Z, add, sub, mul, unit, cross } from '../math.js'
import { TAU, path, mix } from '../skin.js'
import { crafted, pole, beam, turned, wheel, cord, tone, oak, pine, iron } from '../craft.js'
import { clothPoint, hem } from './festival-plans.js'
import { poleLantern, paperLantern, lanternString, standard, suspension, festoon, rosette, leaf, red, gold, blue, ivory } from './festival-parts.js'
import { treeTub } from '../cooperage.js'

const {sin,cos,abs,PI}=Math

// Keep the coordinates of the cut fabric. A change of wind only rewrites
// the moving batch, including the normals and bounds used by the renderer.
function clothBinding(m,cut) {
  return ({geometry:g})=>{
    const p=g.attributes.position,q=[]
    let last
    return ({state:{wind}})=>{
      if(wind===last)return
      last=wind
      for(let j=0;j<cut.length;j+=3){
        clothPoint(m,cut[j],cut[j+1],cut[j+2],wind,q)
        p.setXYZ(j/3,q[0],q[1],q[2])
      }
      p.needsUpdate=true
      g.computeVertexNormals()
      g.computeBoundingSphere()
      g.computeBoundingBox()
    }
  }
}

function flags(w,m) {
  const cut=[],wind=w.plan.state.wind
  const patch=(id,i,color,nu,nv,coords,options={})=>{
    w.rig='cloth'
    w.skin(id,'cloth',color,nu,nv,(a,b,k,j)=>{
      const [u,v]=coords(a,b,k,j)
      cut.push(i,u,v)
      return [...clothPoint(m,i,u,v,wind),m.width*u/.28,m.length*v/.28,.98+.032*sin(60*u-6*v)]
    },{wear:.07,dirt:.036,reverse:true,...options})
    w.rig='fixed'
  }
  if(m.count)pennants(w,m,patch)
  else banner(w,m,patch)
  w.b.bindings.set('cloth',clothBinding(m,Float64Array.from(cut)))
}

function pennants(w,m,patch) {
  suspension(w,m)
  const dyes=[red,gold,blue,ivory,red,blue,gold,red,ivory,blue,gold,red,blue]
  for(let i=0;i<m.count;i++){
    const c=dyes[i],id='pennant.'+i,alt=c===ivory||c===gold?red:ivory
    // A folded top sleeve follows the slope on both sides of the load.
    w.sweep(id+'.sleeve','cloth',alt,path(w.detail(12,6,2),t=>clothPoint(m,i,t,0,0)),
      .0098,{n:w.detail(9,6,4),dirt:.11,wear:.24})
    const sew=(key,color,start,end,rows)=>patch(id+key,i,color,w.detail(14,8,4),rows,(u,v)=>[u,mix(start,end,v)])
    if(w.b.far)sew('',c,0,1,3)
    else {
      sew('.head',c,0,.135,w.detail(3,2,1))
      sew('.band',alt,.135,.18,1)
      sew('.tail',c,.18,1,w.detail(13,7,3))
    }
  }
}

function banner(w,m,patch) {
  const h=m.height,z=m.hoist[2],b=w.b
  standard(w,'staff',0,h,m.staff)
  beam(w,'bracket',[0,h,m.staff+.04],[0,h,z+.002],[.078,.076],{side:X,name:'wood',color:iron})
  w.sweep('yard','wood',0x805034,[[-.633,h,z],[.633,h,z]],.024,{normal:Y,n:b.detail(20,12,8)})
  const finial=[[.019,-.05],[.033,-.047],[.032,-.032],[.019,-.029],[.038,-.014],[.037,.013],[.016,.031],[0,.045]]
  for(const s of signs)turned(w,'knop.'+s,b.far?'wood':'brass',gold,s>0?finial:finial.map(([r,d])=>[r,-d]).reverse(),
    {axis:'x',at:[s*.635,h,z],n:b.detail(20,12,6),wear:.39})
  for(let i=0;i<6;i++) {
    const x=(i-2.5)*.188
    // Six short webbing loops go over the yard and return to the seam.
    w.skin('tab.'+i,'cloth',red,2,w.detail(20,12,8),(u,v)=>{
      const a=TAU*(v-.5)
      const y=v<.25?mix(-.09,0,4*v):v>.75?mix(0,-.09,4*v-3):.024*cos(a)
      const d=v<.25?-.026*4*v:v>.75?.026*4*(1-v):.026*sin(a)
      return [x+.066*(u-.5),h+y,z+d,.22*u,.81*v,.88+.12*sin(PI*u)]
    },{reverse:true,wear:.13})
  }
  // Square insert, pieced in rings. There is only one skin through the
  // coloured seams, including where the eight pointed star meets the field.
  const n=w.detail(40,20,8),rows=w.detail(18,9,4),a=.11,j=.18,k=.60
  const middle=(t,v)=>[mix(a,1-a,t),v]
  const strip=(id,color,lo,hi,ny)=>patch(id,0,color,n,ny,(u,v)=>middle(u,mix(lo,hi,v)))
  strip('header',red,0,.033,2)
  strip('piping',gold,.033,.049,1)
  strip('upper',blue,.049,j,rows)
  const rings=[
    [0,.084,red,3],[.084,.109,gold,2],[.109,.158,ivory,3],
    [.158,-1,gold,7],[-1,.342,red,8],[.342,.358,ivory,1],[.358,.372,gold,1],[.372,1,blue,8]
  ]
  rings.forEach(([inner,outer,dye,sub],i)=>{
    patch('star.'+i,0,dye,n*4,Math.max(1,Math.ceil(sub*n/40)),(u,v)=>{
      const s=u===1?0:u*4,l=s%1*2-1
      const [x,y]=s<1?[l,-1]:s<2?[1,l]:s<3?[-l,1]:[-1,-l]
      const r=Math.hypot(x,y),q=abs(l)
      const radius=k=>k===1?.4095:k===-1?(.319-.278*Math.min(q,1-q))/r:k/r
      const d=mix(radius(inner),radius(outer),v)
      return [.5+x*d/m.width,.39+y*d/m.length]
    },{reverse:false,centre:!inner,seam:true})
  })
  const lower=(id,lo,hi,dye,ny)=>patch(id,0,dye,n,ny,(u,v)=>{
    const x=mix(a,1-a,u)
    return [x,mix(lo?hem(x)-lo:k,hem(x)-hi,v)]
  })
  lower('lower',0,.052,blue,rows*2)
  lower('braid',.052,.037,ivory,1)
  lower('hem',.037,0,red,2)
  for(const s of signs){
    const border=[[0,.019,gold],[.019,.063,red],[.063,.075,ivory],[.075,.11,blue]]
    for(const [i,[start,end,dye]] of border.entries()){
      const y=[0,.033,.049,j,k]
      const bands=[2,1,rows,n,rows*2,1,2],height=bands.reduce((a,b)=>a+b)
      patch('edge.'+s+'.'+i,0,dye,w.detail(3,2,1),height,(u,v,c,r)=>{
        const x=s>0?1-mix(start,end,u):mix(start,end,u),V=hem(x)
        const levels=[...y,V-.052,V-.037,V]
        let q=0
        while(r>bands[q])r-=bands[q++]
        return [x,mix(levels[q],levels[q+1],r/bands[q])]
      },{reverse:s<0})
    }
  }
}

// Carriage and wheels. Journals and linchpins stay with their axle.
function runningGear(w,m) {
  const b=w.b,[rear,front]=m.axles
  for(const [name,z,r,rig] of [['rear',rear,m.rear,'fixed'],['front',front,m.front,'steer']]){
    const driven=name==='front',x=m.track-.122
    w.rig=rig
    beam(w,name+'.axle',[-x,r,z],[x,r,z],[.13,.12],{color:tone(w,17,oak),cut:.009,key:18})
    for(const s of signs){
      const id=name+'.'+s,at=[m.track*s,r,z]
      const profile=b.far?[[.034,-.15],[.034,.154],[0,.154]]:
        [[.035,-.15],[.035,-.124],[.048,-.124],[.048,-.119],[.031,-.119],[.031,.15],[.028,.154],[0,.154]]
      turned(w,id+'.journal','steel',iron,s>0?profile:profile.map(([q,t])=>[q,-t]).reverse(),
        {at,axis:'x',wear:.56,n:w.detail(16,10,6)})
      const pin=(m.track+.135)*s
      pole(w,id+'.pin',[pin,r-.052,z+.004],[pin,r+.051,z-.004],.0075,
        {name:'steel',color:iron,bow:0,steps:1,n:w.detail(9,6,4)})
      w.rig=id
      wheel(w,id,[0,0,0],r,{width:m.tyre,hub:.116,spokes:driven?10:12,key:r*100+s,color:0x874329,plain:b.far})
      w.rig=rig
    }
    const cross=(id,y,h,width,depth,c)=>beam(w,name+id,[-width,y,z],[width,y,z],[depth,h],
      {color:c,cut:.007,rough:.0006})
    if(driven) {
      cross('.table',.513,.108,.381,.168,0x775434)
      turned(w,'race','steel',iron,[[.13,.564],[.214,.564],[.215,.575],[.214,.577],[.213,.586],[.13,.586],[.13,.564]],
        {at:[0,0,z],n:b.detail(36,20,10),dirt:.48,wear:.61})
      w.rig='fixed'
      turned(w,'kingpin','steel',iron,[[0,.315],[.031,.315],[.033,.339],[.018,.34],[.018,.696]],
        {at:[0,0,z],n:b.detail(12,8,6)})
      cross('.bolster',.651,.132,.423,.204,tone(w,12,oak))
    } else cross('.bolster',.638,.158,.45,.184,tone(w,13,oak))
  }
  beam(w,'perch',[0,.655,rear+.087],[0,.655,front-.098],[.097,.098],{side:X,key:33})
  for(const s of signs){
    const x=s*.336
    beam(w,'sill.'+s,[x,.781,-1.487],[x,.781,1.487],[.104,.13],{side:X,key:21+s,color:0x784c2d})
    for(const [i,z] of [-1.41,rear,0,front,1.41].entries()){
      if(s>0)beam(w,'bearer.'+i,[-.518,.866,z],[.518,.866,z],[.111,.044],{key:i,color:tone(w,i,oak)})
      if(!b.far&&abs(z)===front) {
        beam(w,'strap.'+s+'.'+i,[x+s*.053,.71,z],[x+s*.053,.846,z],[.062,.005],
          {name:'steel',color:iron,cut:.001,rough:0})
        pole(w,'stud.'+s+'.'+i,[x+s*.05,.796,z],[x+s*.063,.796,z],.011,
          {name:'steel',color:iron,bow:0,steps:1})
      }
    }
  }
  const planks=b.far?1:6,pitch=m.bed[0]/planks
  for(let i=0;i<planks;i++) {
    const x=(i-(planks-1)*.5)*pitch
    beam(w,'board.'+i,[x,m.floor-.02,-1.5],[x,m.floor-.02,1.5],[pitch-.002,.04],
      {side:X,color:tone(w,12+i,pine),key:22+i,rough:.0006,wear:.54,dirt:.23})
    if(b.near)for(const z of [-1.41,0,1.41])pole(w,'nail.'+i+'.'+z,
      [x,m.floor-.007,z],[x,m.floor+.001,z],.006,{name:'steel',color:iron,bow:0,steps:1,n:7})
  }
}

function drawbar(w,m) {
  const b=w.b,[,y,z]=m.pin,L=m.bar
  const metal={name:'steel',color:iron,bow:0,rough:0,cut:.003}
  w.rig='steer'
  for(const s of signs) {
    // The clevis is open beneath the floor. The tongue turns about
    // the transverse pin between two iron cheeks.
    beam(w,'hound.'+s,[.324*s,m.front,m.axles[1]+.053],[.103*s,y,z-.067],[.083,.084],
      {side:Y,key:s+8,color:0x835b37,cut:.007})
    beam(w,'cheek.'+s,[.112*s,y-.005,z-.095],[.073*s,y,z+.016],[.094,.033],{side:Y,...metal})
    turned(w,'boss.'+s,'steel',iron,[[.048,-.016],[.048,.016],[.017,.016],[.017,-.016],[.048,-.016]],
      {at:[s*.074,y,z],axis:'x',n:b.detail(18,10,6)})
  }
  turned(w,'draw.pin','steel',iron,b.far?[[0,-.106],[.024,-.106],[.024,.106],[0,.106]]:[[0,-.106],[.029,-.106],[.029,-.09],[.017,-.09],
    [.017,.09],[.029,.09],[.029,.106],[0,.106]],{at:m.pin,axis:'x',n:b.detail(18,12,8)})
  w.rig='bar'
  turned(w,'draw.eye','steel',iron,[[.017,-.057],[.051,-.057],[.051,.057],[.017,.057],[.017,-.057]],
    {axis:'x',n:b.detail(20,12,8),wear:.38})
  beam(w,'draw.socket',[0,0,.033],[0,0,.16],[.09,.088],{...metal,side:X})
  beam(w,'tongue',[0,0,.152],[0,0,L-.025],[.084,.08],
    {side:X,cut:.011,key:14,taper:.74,wear:(x,y,z)=>.18+.32*z/L,color:0x9e7341})
  beam(w,'draw.collar',[0,0,L-.155],[0,0,L-.02],[.068,.068],{side:X,...metal})
  const r=m.shoe
  turned(w,'shoe','steel',iron,[[.024,-.045],[r,-.045],[r,.045],[.024,.045],[.024,-.045]],
    {at:[0,0,L],axis:'x',n:b.detail(60,30,15),wear:.72,dirt:.48})
  turned(w,'crossbar','wood',0x88603a,b.far?[[0,-.355],[.026,-.355],[.026,.355],[0,.355]]:
    [[0,-.355],[.027,-.355],[.033,-.348],[.033,-.333],[.022,-.321],
    [.024,-.108],[.027,-.09],[.023,-.05],[.023,.05],[.027,.09],[.024,.108],[.022,.321],
    [.033,.333],[.033,.348],[.027,.355],[0,.355]],{at:[0,0,L],axis:'x',n:b.detail(18,12,6),wear:.77,dirt:.21})
  w.rig='fixed'
}

// Painted sideboards nail to the outside of the raking stanchions.
function body(w,m) {
  const b=w.b,H=m.eave,F=m.floor
  const side=y=>mix(.476,.59,(y-F)/(H-.08-F))
  for(const s of signs){
    const x=s*side(H-.08)
    for(const z of [-1.41,0,1.41]) {
      const id='post.'+s+'.'+z
      beam(w,id,[s*side(F),F-.004,z],[x,H-.078,z],[.079,.077],{key:z*51+s,color:0x855937,cut:.008})
      if(!b.far)for(const d of signs)if(z*d<=0){
        beam(w,id+'.knee.'+d,[s*side(2.06),2.06,z+.027*d],[x,H-.067,z+.341*d],
          [.047,.047],{side:X,key:s+z*109,color:tone(w,51+d,oak)})
      }
    }
    const boards=b.far?[[.184,.364,blue]]:[[.062,.121,blue],[.184,.12,0x27505a],[.306,.12,blue]]
    for(const [i,[height,h,color]] of [...boards,[.4,.066,red]].entries()){
      const y=F+height,top=i===boards.length,a=s*(side(y)+(top?.037:.054))
      beam(w,'side.'+s+'.'+i,[a,y,-1.49],[a,y,1.49],[top?.105:.038,h],
        {side:X,color,wear:top?.49:.11,key:39+i+s,dirt:top?.08:.18})
      if(b.near)for(const z of [-1.41,0,1.41]){
        const face=a+s*(top?.052:.018)
        pole(w,'peg.'+i+'.'+s+'.'+z,[face-s*.019,y,z],[face+s*.004,y,z],.007,
          {name:'steel',color:iron,bow:0,steps:1,n:7})
      }
    }
    if(!b.far)for(const [i,y] of [F+.026,F+.34].entries()){
      const a=s*(side(y)+.073)
      beam(w,'bead.'+s+'.'+i,[a,y,-1.491],[a,y,1.491],[.008,.014],
        {side:X,color:gold,cut:.002,rough:0,wear:.26})
    }
    beam(w,'plate.'+s,[x,H-.044,-1.5],[x,H-.044,1.5],[.08,.083],{side:X,key:11+s,color:0x805536})
    const z=s*1.41
    beam(w,'lintel.'+s,[-.551,H-.05,z],[.551,H-.05,z],[.06,.07],{key:43+s,color:tone(w,47+s,oak)})
    for(const d of signs)beam(w,'stay.'+d+'.'+s,[d*side(2.13)-.026*d,2.13,z],[.293*d,H-.075,z],
      [.052,.052],{color:0x754a2a,key:52-d})
  }
}

function canopy(w,m) {
  const b=w.b,H=m.eave,[W,D]=m.roof,reach=1.5
  const arch=t=>H+m.rise*(1-t*t)
  for(let i=0;i<5;i++){
    const z=D*(i-2)/2
    const points=path(b.detail(32,16,8),u=>{
      const t=(2*u-1)*.967
      return [W*t,arch(t)-.024*Math.hypot(1,2*m.rise*t/W),z]
    })
    w.sweep('bow.'+i,'wood',tone(w,i+4,oak),points,.024,{normal:Z,n:b.detail(10,6,4)})
  }
  beam(w,'ridge',[0,H+m.rise-.073,-1.49],[0,H+m.rise-.073,1.49],[.054,.054],
    {side:X,key:52,color:0x7d5938})
  // Slack goes to zero at each bow and over the side plates.
  const roof=(t,z)=>{
    const sway=Math.max(0,1-t*t)**.65,tuck=abs(sin(2*PI*z/D))
    return [t*W,arch(t)+sway*tuck*(-.031+.005*sin(14*t+8*z)+.004*sin(39*t+z)),z]
  }
  const spans=b.detail(16,8,2),rows=4*spans+2
  const at=j=>j===0?-reach:j===rows?reach:D*((j-1)/spans*.5-1)
  const panels=b.far?[[-1,-.77,red],[-.77,-.106,ivory],[-.106,.106,blue],[.106,.77,ivory],[.77,1,red]]:
    [[-1,-.82,red],[-.82,-.77,gold],[-.77,-.16,ivory],[-.16,-.106,red],
      [-.106,.106,blue],[.106,.16,red],[.16,.77,ivory],[.77,.82,gold],[.82,1,red]]
  const seam=[...path(b.detail(60,36,12),t=>2*t-1),...panels.slice(1).map(p=>p[0])].sort((a,b)=>a-b)
  for(const [i,[start,end,c]] of panels.entries()){
    const points=seam.filter(t=>t>=start&&t<=end)
    w.skin('awning.'+i,'cloth',c,points.length-1,rows,(u,v,k,j)=>{
      const t=points[k],z=at(j)
      return [...roof(t,z),t*W/.28,z/.28,.98+.032*sin(43*t+z*5)]
    },{reverse:true,wear:.08,dirt:.06})
  }
  for(const s of signs) {
    // A sewn band follows each scallop. Its top edge shares the canvas cut.
    const trim=(id,n,edge,offset,count,color,ends=false)=>{
      const reverse=(offset[0]||-offset[2])<0
      const at=(u,v)=>{
        const a=u*TAU*count,p=edge(u),scallop=.5-.5*cos(a)
        const depth=.103+.071*scallop
        const flare=v*(.008+.017*scallop+.006*sin(a*2))*Math.min(1,36*u,36*(1-u))
        return [p[0]+offset[0]*flare,p[1]-depth*v,p[2]+offset[2]*flare]
      }
      const section=(name,lo,hi,dye,rows)=>w.skin(id+name,'cloth',dye,n,rows,(u,v,k)=>{
        if(ends)u=(seam[k]+1)/2
        const t=mix(lo,hi,v)
        return [...at(u,t),u*.98*count,t*.6,.86+.18*t+.07*sin(u*TAU*count)]
      },{reverse,wear:.12,dirt:.046})
      section('.drop',0,.82,color,b.detail(4,2,1))
      section('.welt',.82,1,gold,1)
    }
    trim('side.'+s,10*b.detail(10,6,4),t=>[s*W,H,reach*(2*t-1)],[s,0,0],10,blue)
    trim('end.'+s,seam.length-1,t=>roof(2*t-1,s*reach),[0,0,s],6,red,true)
    if(!b.far)for(const z of [-1.41,-.73,0,.73,1.41]){
      pole(w,'tack.'+s+'.'+z,[s*(W-.018),H-.036,z],[s*(W+.009),H-.036,z],.007,
        {color:gold,bow:0,steps:1,n:8,wear:.5})
    }
  }
}

function festivalCart(w,m) {
  if(w.b.far)w.slots={...w.slots,steel:w.slots.wood}
  runningGear(w,m)
  drawbar(w,m)
  body(w,m)
  canopy(w,m)
  for(const s of signs){
    const n=[s,0,0],front=[0,0,s],y=m.floor+.4
    for(const k of [-1,0,1]){
      const root=[.613*s,y,1.41*k],id='side.'+s+'.'+k
      if(k<1)festoon(w,id,root,[.613*s,y,1.41*(k+1)],n,.175,1.41)
      rosette(w,id,[.634*s,y,1.41*k],n,.098)
    }
    const p=x=>[x,m.eave-.07,s*1.474]
    festoon(w,'end.'+s,p(-.44),p(.44),front,.104,.88)
    for(const k of signs)rosette(w,'end.'+s+'.'+k,[k*.44,m.eave-.07,s*1.497],front,.071)
  }
}

// A sheaf of cut boughs pressed into the earth. The first joint of each
// switch is inside the binding. Branches start at actual nodes on the stem.
function bough(w,m,id,index,tip) {
  const b=w.b,theta=index*2.399
  const side=Math.atan2(tip[0],tip[2]),n=[sin(side),0,cos(side)],across=cross(Y,n)
  const angle=(index-1)*TAU/12
  const root=index?[.039*sin(angle),0,.039*cos(angle)]:[0,0,0],base=add(root,[0,m.tie,0])
  const wood=tone(w,25+index,[0x614d29,0x775332,0x5b482b,0x6a542d])
  const length=Math.hypot(...sub(tip,base))
  const tipLeaf=mul(unit(sub(tip,base)),.113),end=sub(tip,tipLeaf)
  const count=length>.78?7:5
  const nodes=path(count+1,t=>{
    const f=t**1.36
    return [mix(base[0],end[0],f)+.024*sin(PI*t)*cos(8*t+theta),
      mix(base[1],end[1],t)+.052*sin(PI*t),
      mix(base[2],end[2],f)+.023*sin(PI*t)*sin(7*t+theta)]
  })
  const foot=[root[0]*.91,m.soil-.016,root[2]*.91]
  w.sweep(id,'wood',wood,[foot,...nodes],t=>.0093-.0076*t,{n:b.detail(8,5,3),dirt:.26})
  const face=unit(add(n,[.33*sin(theta),.74,.35*cos(theta)]))
  leaf(w,id+'.tip',end,tipLeaf,face,.035,225+index,true)
  for(const s of signs){
    const base=add(mul(end,.80),mul(nodes[count],.20))
    const reach=add(mul(tipLeaf,.53),add(mul(across,s*.076),[0,.03,0]))
    leaf(w,id+'.tip.'+s,base,reach,face,.028,240+index*2+s,true)
  }
  for(let i=1;i<=count;i++) {
    const key=139*index+19*i,s=i%2?-1:1,from=nodes[i],t=i/count
    const a=theta+i*1.77,scale=(.75+.36*sin(t*PI))*Math.min(1,length*1.6)
    const run=add(mul(across,s*(.109+.055*sin(a))),mul(n,.061*cos(a)))
    const up=.086+.021*sin(theta)+.063*t
    const branch=path(3,u=>add(add(from,mul(run,u*scale)),[0,scale*u*(up-.039*(b.far?1:u)),0]))
    const name=id+'.twig.'+i
    w.sweep(name,'wood',wood,b.far?[from,branch[3]]:branch,q=>.004-.0027*q,{n:b.detail(5,4,3),cap:false})
    const axis=unit(sub(branch[3],from)),face=unit(add(n,[.31*cos(a),.33+.21*sin(a),.23*sin(a)]))
    const lateral=unit(cross(axis,face))
    for(const j of [1,2,3]){
      const d=j%2===1?s:-s
      const dir=unit(add(mul(axis,.64+.24*sin(j+a)),mul(lateral,d*.85)))
      leaf(w,name+'.blade.'+j,branch[j],mul(dir,.1*scale),face,.034*scale,key+j,true)
      if(!b.far&&(j===1||j===3)){
        const back=unit(add(mul(axis,.48),mul(lateral,-d*.68)))
        const start=mul(add(branch[j],branch[j-1]),.5)
        leaf(w,name+'.sprig.'+j,start,mul(back,.086*scale),add(face,mul(axis,.34)),.029*scale,key+17+j,true)
      }
    }
    leaf(w,name+'.end',branch[3],mul(axis,.092*scale),face,.031*scale,key,true)
  }
}
function festivalTub(w,m) {
  const b=w.b
  treeTub(w,b,m)
  const tips=[[.026,m.crown,-.041],[.053,1.23,.43],[.321,1.146,.372],[.221,1.665,.101],
    [.545,1.15,.095],[.423,1.04,-.251],[.35,1.46,-.27],[-.13,1.451,-.47],
    [-.342,1.24,-.35],[-.138,1.67,-.141],[-.567,1.29,-.042],[-.361,1.54,.22],[-.365,1.02,.37]]
  tips.forEach((v,i)=>bough(w,m,'bough.'+i,i,v))
  cord(w,'twine',path(b.detail(108,60,24),t=>[.049*sin(t*TAU*4),m.tie-.02+.036*t,.049*cos(t*TAU*4)]),
    .005,{color:0x9b7853,n:b.detail(8,5,3)})
  cord(w,'knot',[[0,m.tie-.02,.049],[.014,m.tie,.053],[0,m.tie+.016,.049],
    [-.014,m.tie+.01,.055],[0,m.tie,.062],[.017,m.tie-.028,.062],[.013,m.tie-.093,.067]],
    .005,{color:0x9b7853,n:b.detail(9,5,3)})
  const band=(key,rise,h,color)=>w.skin(key,'cloth',color,w.detail(80,40,20),2,(u,v)=>{
    const y=rise+v*h+.002*sin(6*PI*u),r=mix(m.foot,m.top,y/m.height)+.002
    return [r*sin(TAU*u),y,r*cos(TAU*u),u*8,v*h/.28,.91+.08*sin(48*PI*u)]
  },{seam:true,wear:.09,dirt:.078})
  band('ribbon',.481,.067,red)
  band('border',.548,.006,gold)
  band('selvage',.475,.006,gold)
  rosette(w,'cockade',[0,.518,.368],Z,.118)
}

const emitters={poleLantern,paperLantern,lanternString,pennantGarland:flags,festivalFlag:flags,festivalCart,festivalTub}
export function emit(b,plan) {
  emitters[plan.kind](crafted(b),plan.measures)
}
