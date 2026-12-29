import {cross,point,clamp,rise} from './gorge-field.js'
import {stream} from './geology.js'
import {chockSize} from './gorge-debris.js'

function span(p,a,b) {
  const x=p[3*a]-p[3*b],y=p[3*a+1]-p[3*b+1],z=p[3*a+2]-p[3*b+2]
  return x*x+y*y+z*z
}
// A monotone zipper joins dense shared station cuts to coarser inner rows.
export function strip(a,b,triangle,ua,ub,p) {
  let i=0,j=0
  while(i<a.length-1||j<b.length-1){
    // Split a regular face along the ledge. A fixed diagonal crosses
    // oblique seams and leaves a row of saw teeth at grazing angles.
    if(p&&i+1<a.length&&j+1<b.length&&(ua?
      ua[i]===ub[j]&&ua[i+1]===ub[j+1]:a.length===b.length&&i===j)&&
      span(p,a[i+1],b[j])<span(p,a[i],b[j+1])){
      triangle(a[i],b[j],a[i+1]);triangle(a[i+1],b[j],b[j+1])
      i++;j++
    }else if(j===b.length-1||i<a.length-1&&(ua?ua[i+1]<ub[j+1]:(i+1)*(b.length-1)<(j+1)*(a.length-1))){
      triangle(a[i],b[j],a[i+1]);i++
    }else{
      triangle(a[i],b[j],b[j+1]);j++
    }
  }
}

export function mesh(){
  return {p:[],rgb:[],mask:[],ao:[],age:[],tri:[],overrides:[]}
}
export function vertex(m,p,rgb,mask,ao,age=1) {
  const i=m.p.length/3
  m.p.push(...p);m.rgb.push(...rgb);m.mask.push(...mask)
  m.ao.push(ao);m.age.push(age)
  return i
}
function oriented(m,sign) {
  return sign<0?(a,b,c)=>m.tri.push(a,b,c):(a,b,c)=>m.tri.push(a,c,b)
}

function faceNormal(m,index,previous,next,tx,ty,tz,sign) {
  const dx=m.p[next*3]-m.p[previous*3],dy=m.p[next*3+1]-m.p[previous*3+1],dz=m.p[next*3+2]-m.p[previous*3+2]
  const x=ty*dz-tz*dy,y=tz*dx-tx*dz,z=tx*dy-ty*dx
  const factor=sign/(Math.hypot(x,y,z)||1)
  m.overrides.push(index,x*factor,y*factor,z*factor)
}

// The side and rear surfaces are generated once. Wall and block receive
// opposite windings of exactly the same triangles, including the torn rim.
function detach(cfg,side,cols,m) {
  const {i0,i1,j0,j1,seed,a,field}=cfg
  const sign=side==='left'?-1:1,wall=oriented(m,sign)
  const slab=mesh(),block=oriented(slab,sign)
  const random=stream(seed,a.id,'break/'+side)
  const width=i1-i0,height=j1-j0
  const origin=[],cut=[],stone=[],back=[],pairs=[],rim=[]
  let deepest=-Infinity
  const thickness=.39+.13*random(),lean=random()*.17-.08
  const id=(i,j)=>i*(height+1)+j
  for(let i=0;i<=width;i++)for(let j=0;j<=height;j++) {
    const v=cols[i0+i].face[j+j0]
    origin.push(v)
    deepest=Math.max(deepest,v.d)
    stone.push(vertex(slab,v.p,v.rgb,v.mask,v.ao))
  }
  const center=origin[id(width/2,height/2)].p
  for(const [k,v] of origin.entries()){
    const i=Math.floor(k/(height+1)),j=k%(height+1)
    const edge=!i||i===width||!j||j===height
    const u=i/width,t=j/height
    // Two changes of strike catch raking light on the fresh face. Keep
    // the same surface on both halves, including the small scar at the toe.
    const facet=u+.44*t-.91
    const splinter=rise(.108,.028,Math.abs(facet))*(1-rise(.32,.68,t))
    const d=.87*deepest+.13*v.d+thickness+(t-.5)*lean+.21*Math.abs(u-.36*t-.2)
      -.16*Math.abs(facet)-.063*splinter+.125*field.noise.fbm2(v.h*3,5*u,2)
    const p=point(v.c,sign*d,v.h)
    // The parting pinches towards its back. Two intersecting release planes
    // trim the brittle corners instead of extruding a rectangular sleeve.
    const inset=.041+.058*Math.abs(t-u)+.056*Math.max(0,2*u+t-1.42)
    for(let k=0;k<3;k++)p[k]+=(center[k]-p[k])*inset
    const rind=rise(.24,0,Math.min(u,t,1-u,1-t))
    const grey=.84+.34*field.noise.fbm2(6*u,5*t,2)-.16*rind-.23*splinter
    const rgb=(field.dry?[.47,.204,.102]:field.alpine?[.211,.222,.218]:[.306,.232,.157]).map(s=>s*grey)
    const mask=[0,0,.07,0]
    const b=vertex(slab,p,rgb,mask,.92-.17*rind,0)
    back.push(b)
    if(edge) {
      cut.push(vertex(m,p,rgb,mask,.45,0))
      pairs.push(v.index,stone[k])
    }else{
      const k=v.index
      // The unbroken skin is now part of the block. Reuse its interior
      // wall vertices for the scar rather than leaving unused vertices.
      for(let f=0;f<3;f++){m.p[3*k+f]=p[f];m.rgb[3*k+f]=rgb[f]}
      for(let f=0;f<4;f++)m.mask[4*k+f]=mask[f]
      m.age[k]=0;m.ao[k]=.76-.18*rind
      cut.push(k)
    }
    pairs.push(cut[k],b)
    v.index=cut[k]
  }
  for(let i=0;i<width;i++){
    const col=(table,n)=>table.slice(id(n,0),id(n,0)+height+1)
    strip(col(stone,i),col(stone,i+1),block,null,null,slab.p)
    strip(col(back,i),col(back,i+1),(a,b,c)=>block(a,c,b))
    strip(col(cut,i),col(cut,i+1),wall)
  }
  for(let i=0;i<width;i++)rim.push(id(i,0))
  for(let j=0;j<height;j++)rim.push(id(width,j))
  for(let i=width;i>0;i--)rim.push(id(i,height))
  for(let j=height;j>0;j--)rim.push(id(0,j))
  for(const [i,p] of rim.entries()){
    const q=rim[(i+1)%rim.length]
    const v=origin[p].skin,z=origin[q].skin
    wall(v,z,cut[q]);wall(v,cut[q],cut[p])
    block(stone[p],back[q],stone[q]);block(stone[p],back[p],back[q])
  }
  return {slab,pairs}
}

// Estimate the two crossed horizons on the common four-step lattice.
// This sees the real lip of a cavity. A change of tier cannot slide the
// shade along the rock, and there is no screen pass or extra vertex data.
function shelter(cols,rows,m,dry) {
  const anchors=cols.filter(c=>c.u%4===0).map(c=>c.face.filter((_,k)=>c.axis[k]%4===0))
  const across=anchors.length-1,up=rows/4
  const values=new Float32Array((up+1)*(across+1))
  const angle=(a,b)=>{
    const d=a.d-b.d,x=b.c.x-a.c.x,z=b.c.z-a.c.z,y=b.p[1]-a.p[1]
    return d/Math.sqrt(x*x+y*y+z*z+d*d+.0001)
  }
  for(let i=0;i<=across;i++)for(let j=0;j<=up;j++){
    const a=anchors[i][j]
    let top=0,base=0,side=0
    if(j&&j<up){
      const hi=angle(a,anchors[i][j+1]),lo=angle(a,anchors[i][j-1])
      top=Math.max(0,hi,j+3<=up?angle(a,anchors[i][j+3]):0)
      base=Math.max(0,hi+lo)
    }
    if(i&&i<across)side=Math.max(0,angle(a,anchors[i-1][j])+angle(a,anchors[i+1][j]))
    values[i*(up+1)+j]=clamp(1-(dry?.93:1.04)*(.34*top+.19*base+.31*side),.31,1)
  }
  for(const col of cols){
    const u=col.u*.25,i=Math.min(across-1,Math.floor(u)),left=i*(up+1),right=left+up+1
    for(let n=0;n<col.face.length;n++){
      const v=col.axis[n]*.25,j=Math.min(up-1,Math.floor(v)),offset=v-j
      const a=values[left+j]*(1-offset)+values[left+j+1]*offset
      const b=values[right+j]*(1-offset)+values[right+j+1]*offset
      m.ao[col.face[n].skin]*=a+(b-a)*(u-i)
    }
  }
}

export function wall(cfg,side) {
  const {a,b,field,seed,fall,rows,chock}=cfg
  // Pin a cut and its mating block to the same samples at every tier. A
  // contact strip also stays dense where a chock bears on the two walls.
  const source=fall===side,broke=source&&cfg.rockfall
  const step=48/cfg.w,lo=field.alpine?25:20
  const height=(a[side]+b[side])*.5
  const thickness=clamp(.24*Math.min(a.width,b.width),.91,1.52)
  const hi=lo+clamp(2*Math.round(.5*thickness*rows/(height+.46)*(field.alpine?1.19:1)),6,12)
  const stations=[],levels=[],all=Array.from({length:rows+1},(_,i)=>i)
  for(let i=0;i<=48;i++)if(i%step===0||source&&i>=16&&i<=32||chock&&i>=12&&i<=36)stations.push(i)
  for(let j=0;j<=rows;j++)if(j%step===0||source&&j>=lo&&j<=hi||chock&&j>=12&&j<=40)levels.push(j)
  const w=stations.length-1,low=levels.indexOf(lo),high=levels.indexOf(hi)
  const i0=stations.indexOf(16),i1=stations.indexOf(32)
  const sign=side==='left'?-1:1,m=mesh(),triangle=oriented(m,sign)
  const phase=stream(seed,a.id,'tilt/'+side)()*6.28,cols=[]
  const support=chock?chockSize(cross(a,b,.5),cfg.material):null
  for(let i=0;i<=w;i++){
    const u=stations[i]/48,end=!i||i===w,axis=end?all:levels
    const face=[],c=cross(a,b,u)
    for(const level of axis){
      const v=level/rows
      const waver=end?0:Math.sin(Math.PI*u)*(1-rise(.74,.988,v))
      // Slip and differential compaction skew the parting without moving
      // either station. The offset is a function of position, not LOD.
      let q=u+waver*(.041*Math.sin(8*v+phase)+.014*Math.sin(18*v+u*5+phase))
      let t=v+waver*Math.sin(Math.PI*v)*(.016*Math.cos(u*11+phase)+.009*Math.sin(u*19+v*5))
      if(source&&!end){
        const x=(u-.5)*6,y=(level-(lo+hi)*.5)*2/(hi-lo)
        const flank=clamp(x,-1,1)*clamp(2-Math.abs(x))
        const brow=clamp(y,-1,1)*clamp(2-Math.abs(y))
        const bevel=Math.max(0,Math.abs(brow)-.32)
        q-=.054*flank*bevel*(.91+.14*brow+.095*flank)
        t-=(.091*(hi-lo)/rows)*brow*Math.max(0,Math.abs(flank)-.41)
        // Ragged diagonal breaks follow a weaker bed. Taper gently into
        // the adjacent uncut samples, without moving the station rails.
        const cut=rise(2.42,1.02,Math.abs(x))*rise(2.82,1,Math.abs(y))
        // Apply the tilt *after* the horizontal shear, along its new
        // coordinate. Independent offsets can fold the triangular corner
        // against the back of the socket when their gradients oppose.
        q+=.009*brow*clamp(2-Math.abs(x))+.008*cut*field.noise.fbm2(phase+x,.74*y,2)
        const shear=(q-.5)*6
        const slip=.092*Math.sin(phase+.87)+.069*sign
        const parting=slip*clamp(shear,-1.23,1.23)+.048*field.noise.fbm2(shear*2.15+phase,.56*y,2)
        t+=cut*(hi-lo)*parting/rows
      }
      const f=end?c:cross(a,b,q)
      const sample=field.face(f,side,t)
      if(cfg.recess===side&&!end)field.recess(sample,f,sign,(q-.5)*Math.hypot(a.x-b.x,a.z-b.z),rise(0,.18,Math.min(q,1-q)))
      if(support&&!end){
        // A resistant bed projects into the throat. Its sloping shoulders
        // catch the block above the water, with a scour pocket underneath.
        const level=sample.h-support.height-support.lean*sign
        const local=(q-.5)*Math.hypot(a.x-b.x,a.z-b.z)
        const weight=(1-rise(.84,1.87,Math.abs(local)))*(1-rise(.79,1.45,Math.abs(level)))
        const shelf=f.width*.5-.34+.31*level+.078*local*sign+.064*field.noise.fbm2(local*2,level*3,2)
        sample.d+=weight*(Math.max(.78,shelf)-sample.d)*.9
        sample.p=point(f,sign*sample.d,sample.h)
        sample.ao*=1-.43*weight*(1-rise(.26,.98,Math.abs(level)))
      }
      // The block releases along the competent bed above the hollow.
      // Its skin is a quieter, coherent panel. Limit the relief *before*
      // copying it so neither the loose block nor its socket has thin fins.
      if(source&&!end){
        const border=rise(.285,.163,Math.abs(u-.5))*rise(lo-4,lo,level)*rise(hi+4,hi,level)
        const v=sample.h,depth=sample.d-f.width*.5
        const angular=.135*Math.abs(v*.88-q*1.22-1.42)+.085*Math.abs(q*4-.44*v-1.32)
        const x=(u-.5)*6,y=(level-(lo+hi)*.5)*2/(hi-lo)
        const corner=rise(.61,1.52,Math.abs(.87*x+.64*y))
        const wedge=clamp(.58*x-.45*y+.41*sign,-.6,.86)
        const face=f.width*.5-.295+clamp(depth,-.43,.57)*.39+Math.min(.19,angular)
          +.071*field.noise.fbm2(q*15,v*2.7,2)+.152*corner+.14*wedge
        sample.d+=(face-sample.d)*border
        sample.p=point(f,sign*sample.d,v)
      }
      // The soft bench retreats first. Its overhanging roof is the source
      // of the failure. Keep the recess when restoring the unbroken panel.
      if(source&&!end&&level<lo) {
        const erosion=rise(0,4,lo-level)*rise(.481,.271,Math.abs(q-.5))
        const hollow=Math.max(0,f.width*.5+.68+.105*field.noise.fbm2(q*6,sample.h*2,2)-sample.d)
        sample.d+=hollow*erosion
        sample.p=point(f,sign*sample.d,sample.h)
        sample.ao*=1-.24*erosion
      }
      const index=vertex(m,sample.p,sample.rgb,sample.mask,sample.ao)
      face.push({...sample,index,skin:index,c:f})
    }
    const skin=face.map(v=>v.skin)
    cols.push({c,face,skin,axis,u:stations[i]})
    if(end)for(let j=0;j<=rows;j++){
      const v=face[j],step=.075
      const d=dir=>field.face({...c,x:c.x+dir*step*c.nz,z:c.z-dir*step*c.nx},side,j/rows).p
      const l=d(-1),r=d(1)
      faceNormal(m,v.index,skin[Math.max(0,j-1)],skin[Math.min(rows,j+1)],r[0]-l[0],r[1]-l[1],r[2]-l[2],-sign)
    }
  }
  shelter(cols,rows,m,field.dry)
  for(let i=0;i<w;i++){
    const l=cols[i].skin,r=cols[i+1].skin
    if(broke&&i>=i0&&i<i1){
      strip(l.slice(0,low+1),r.slice(0,low+1),triangle,null,null,m.p)
      strip(l.slice(high),r.slice(high),triangle,null,null,m.p)
    }else strip(l,r,triangle,cols[i].axis,cols[i+1].axis,m.p)
  }
  const breakage=broke?detach({...cfg,i0,i1,j0:low,j1:high},side,cols,m):null
  m.front=m.tri.length
  // The host can render just the face and rim. Preserve the closed back,
  // bottom and caps in the raw index buffer for export and solid queries.
  for(const [i,col] of cols.entries()) {
    const {c,face}=col,end=!i||i===w
    const back=[],top=face.at(-1),r=end?face.length-1:1
    for(let j=0;j<=r;j++){
      const v=face[j*(face.length-1)/r]
      back.push(vertex(m,point(c,sign*(c.width*.5+2.6),v.h),v.rgb,v.mask,v.ao))
    }
    col.back=back
    const lip=[top.skin]
    for(const f of [.18,.52]) {
      const d=top.d+(c.width*.5+2.6-top.d)*f
      lip.push(vertex(m,point(c,sign*d,top.h+.14),top.rgb,[1,0,0,1],1))
    }
    lip.push(back.at(-1))
    col.lip=lip
    if(i)strip(cols[i-1].lip,lip,triangle)
  }
  m.visible=m.tri.length
  for(let i=0;i<w;i++){
    const l=cols[i],r=cols[i+1]
    strip(r.back,l.back,triangle)
    strip([l.back[0],l.skin[0]],[r.back[0],r.skin[0]],triangle)
  }
  for(const [i,col] of [[0,cols[0]],[w,cols[w]]]){
    if(!i)strip(col.back,col.skin,triangle)
    else strip(col.skin,col.back,triangle)
    // The top edge of the cap is split by the two shoulder samples.
    // Replace its last triangle with a fan over all three lip edges.
    const tip=i?col.skin.at(-2):col.back.at(-2)
    m.tri.length-=3
    for(let j=0;j<col.lip.length-1;j++){
      const p=col.lip[j],q=col.lip[j+1]
      if(i)triangle(tip,q,p);else triangle(tip,p,q)
    }
  }
  // Parametric sample addresses let a host interpolate a new detailed
  // surface on the old triangles with no spatial search or extra vertex data.
  m.grid={columns:stations,levels,rows,lip:cols.flatMap(c=>c.lip.slice(1))}
  return {m,breakage}
}
