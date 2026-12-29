import { Assembly, tau, vec, xyz } from '../crossings/geometry.js'
import { face } from './strip.js'
import { sett } from './setts.js'

function dimensions(points,o){
  const [a,b]=points, length=Math.hypot(b.x-a.x,b.z-a.z)
  if(points.length!==2||length<2-1e-7||length>16+1e-7)
    throw new RangeError('Set two end centres 2 to 16 m apart for the plaza.')
  function value(key,fallback,min,max){
    const v=o[key]??fallback
    if(!Number.isFinite(v)||v<min||v>max)throw new RangeError('Choose '+key+' between '+min+' and '+max+'.')
    return v
  }
  const {shape='rectangle',pattern='diamonds'}=o
  if(!['rectangle','corner','island','triangle','grate','parterre'].includes(shape))
    throw new RangeError('Choose a rectangle, corner, island, triangle, grate or parterre.')
  if(!['diamonds','chevron','medallion','bond'].includes(pattern))
    throw new RangeError('Choose diamonds, chevron, medallion or bond.')
  const width=value('width',4,2,16), size=value('settSize',.16,.09,.55)
  const opening=value('openingRatio',.44,.22,.62)
  const axis=vec(b.x-a.x,0,b.z-a.z).normalize(),side=vec(-axis.z,0,axis.x)
  const center=vec((a.x+b.x)/2,0,(a.z+b.z)/2)
  const at=(x,z)=>center.clone().addScaledVector(axis,x).addScaledVector(side,z)
  return {length,width,center,axis,side,size,opening,shape,pattern,at,
    clearance:value('clearance',.035,.012,.2),headroom:value('headroom',1.9,0,12)}
}

const sand=0xe0cba3, slate=0x5d7073, copper=0xb36a45, clay=0xaa785a, blue=0x496b8c
function mosaic(i,j,n,m,pattern){
  const x=i-(n-1)/2,z=j-(m-1)/2
  const d=Math.min(i,j,n-1-i,m-1-j)
  const period=Math.max(3,Math.round(Math.min(m,n)/4))
  const wave=x=>Math.abs(x-Math.round(x/(2*period))*2*period)
  if(d===0)return pattern==='bond'?0x94775f:slate
  if(d===1&&Math.min(m,n)>11)return sand
  if(pattern==='bond')return 0xb69b7d
  if(pattern==='chevron'){
    const band=Math.round(z+wave(x)+period*4)%(2*period)
    return band===0?blue:band===1?sand:band===period?slate:band===period+1?0xd39b5e:clay
  }
  if(pattern==='medallion'){
    const r=Math.hypot(x,z), a=Math.atan2(z,x)
    const petal=Math.round(r-period*(.92+.40*Math.cos(8*a)))
    const ring=Math.round(r-period*1.65)
    if(r<period*.32)return sand
    if(ring===0||petal===0)return sand
    if(ring===1||petal===1)return slate
    if(petal<0)return blue
    return (Math.abs(x)+Math.abs(z))%8===0?0xc68a50:copper
  }
  const v=Math.floor(wave(x)+wave(z))
  return v===period?slate:v===period-1?sand:v<=1?blue:v>=2*period-1?copper:0xc39971
}

// A return removes a complete block of cells. Both runs share the inside
// corner stone. Ornament is part of the bond, so no decal covers a joint.
function rectangle(f,add) {
  const {length:L,width:W,shape,pattern,size}=f
  const n=Math.max(7,Math.min(96,Math.round(L/size)))
  const m=Math.max(7,Math.min(96,Math.round(W/size)))
  const cutX=Math.round(n*.61), cutZ=Math.round(m*.58)
  const corner=shape==='corner'
  const at=(i,j)=>[L*(i/n-.5),W*(j/m-.5)]
  const outline=[at(0,0),at(n,0),...(corner?[at(n,cutZ),at(cutX,cutZ),at(cutX,m)]:[at(n,m)]),at(0,m)]
  for(let j=0;j<m;j++) {
    const end=corner&&j>=cutZ?cutX:n
    const outer=j===0||j===m-1
    for(let i=0;i<end;){
      const notch=corner&&j===cutZ-1&&i>=cutX-1
      const rim=outer||notch||!i||i===end-1
      const stop=corner&&j===cutZ-1&&i<cutX-1?cutX-1:end-1
      const double=pattern==='bond'&&!rim&&i+1<stop&&(i>1||j%2===0)
      const k=i+(double?2:1)
      const c=rim?0xcfbfa3:mosaic(i-1,j-1,n-2,m-2,pattern)
      add(rim?'border-sett':'mosaic-sett',[at(i,j),at(k,j),at(k,j+1),at(i,j+1)],c)
      i=k
    }
  }
  return {outline,hole:[]}
}

// The same radial cuts run all the way from rim to rim. A rounded
// triangle uses a third harmonic; the two end centres stay fixed.
function island(f,add){
  const {length:L,width:W,opening,size}=f
  const tri=f.shape==='triangle'
  const n=12*Math.max(4,Math.min(28,Math.round(Math.PI*(L+W)/2/size/12)))
  const steps=Math.max(3,Math.round(Math.min(L,W)*.5*(1-opening)/size))
  const at=(i,r)=>{
    const a=tau*(i%n)/n, s=tri?(1+.105*Math.sin(a*3))/1.055:1
    return [L/2*Math.cos(a)*r*s,W/2*Math.sin(a)*r*s]
  }
  const outline=[],hole=[]
  for(let i=0;i<n;i++){
    hole.push(at(i,opening));outline.push(at(i,1))
    for(let j=0;j<steps;j++){
      const lo=opening+(1-opening)*j/steps, hi=opening+(1-opening)*(j+1)/steps
      const rim=j===0||j===steps-1
      const ribbon=j===1||j===steps-2
      add(rim?'border-sett':'mosaic-sett',[at(i,lo),at(i,hi),at(i+1,hi),at(i+1,lo)],
        rim?0xd8c6a9:ribbon?0x867261:0xb8a489,rim?.042:0)
    }
  }
  return {outline,hole}
}

// Fan the brick surround from a circular iron frame to a rectangular
// border. The diagonal seam always meets a corner of both rectangles.
// Spokes have real open slots on both sides of the middle hoop.
function grille(f,add){
  const {length:L,width:W,opening,size}=f
  const X=L/2,Z=W/2, R=Math.min(X,Z)*.71
  const rim=Math.min(.18,R*.17), inner=R*opening, t=Math.min(.048,R*.06)
  const n=8*Math.max(4,Math.min(18,Math.round(tau*R/.105/8)))
  const radial=(i,r)=>{
    const a=(i%n)/n*tau
    return [Math.cos(a)*r,Math.sin(a)*r]
  }
  const rect=(i,r)=>{
    const [x,z]=radial(i,1),d=Math.max(Math.abs(x),Math.abs(z))
    return [x/d*(X-r),z/d*(Z-r)]
  }
  const blend=(a,b,u)=>a.map((v,k)=>v*(1-u)+b[k]*u)
  const surround=(i,u)=>blend(radial(i,R),rect(i,rim),u)
  const rows=Math.max(2,Math.min(24,Math.round((Math.min(X,Z)-rim-R)/size)+1))
  const hole=[]
  const mid=(inner+R)/2
  for(let i=0;i<n;i++){
    const j=i+1
    add('border-sett',[rect(i,rim),rect(i,0),rect(j,0),rect(j,rim)],0xc9bba5)
    for(let k=0;k<rows;k++){
      const a=k/rows,b=(k+1)/rows
      add('mosaic-sett',[surround(i,a),surround(i,b),surround(j,b),surround(j,a)],k?0xb67e59:0xd9c3a0)
    }
    const bar=(role,a,b,u,v)=>add(role,[radial(u,a),radial(u,b),radial(v,b),radial(v,a)],0x47534b,.004,'metal')
    for(const [a,b] of [[inner,inner+t],[mid-t*.42,mid+t*.42],[R-t,R]])bar('grate-ring',a,b,i,j)
    for(const [a,b] of [[inner+t,mid-t*.42],[mid+t*.42,R-t]]){
      // A spoke shares the exact two chords of the adjacent hoops.
      const lerp=(r,u)=>blend(radial(i,r),radial(j,r),u)
      const w=i%(n/4)===0?.34:.17
      add('grate-spoke',[lerp(a,.5-w),lerp(b,.5-w),lerp(b,.5+w),lerp(a,.5+w)],0x47534b,.004,'metal')
    }
    hole.push(radial(i,inner))
  }
  return {outline:[[-X,-Z],[X,-Z],[X,Z],[-X,Z]],hole}
}

// Fit one plane through the bearing points. Then survey only the laid
// cells. A rise within an open bed must never lift the surrounding path.
function survey(f,cells,ground,level){
  const at=([x,z])=>f.at(x,z), y=p=>ground(p.x,p.z)
  const {length:L,width:W}=f
  const dx=level===undefined?(y(at([L/2,0]))-y(at([-L/2,0])))/L:0
  const dz=level===undefined?(y(at([0,W/2]))-y(at([0,-W/2])))/W:0
  const grade=([x,z])=>x*dx+z*dz
  if(Math.hypot(dx,dz)>.5)throw new RangeError('Choose a gentler grade for the plaza.')
  let low=Infinity,high=-Infinity
  for(const {foot} of cells){
    if(foot.length===4){
      const [a,b,c,d]=foot
      const n=Math.ceil(Math.max(Math.hypot(a[0]-b[0],a[1]-b[1]),Math.hypot(c[0]-d[0],c[1]-d[1]))/.17)
      const m=Math.ceil(Math.max(Math.hypot(a[0]-d[0],a[1]-d[1]),Math.hypot(c[0]-b[0],c[1]-b[1]))/.17)
      for(let i=0;i<=n;i++)for(let j=0;j<=m;j++){
        const u=i/n,v=j/m
        const p=a.map((t,k)=>(t*(1-u)+b[k]*u)*(1-v)+(d[k]*(1-u)+c[k]*u)*v)
        const h=y(at(p))-grade(p)
        low=Math.min(low,h);high=Math.max(high,h)
      }
    }else{
      const minX=Math.min(...foot.map(p=>p[0])),maxX=Math.max(...foot.map(p=>p[0]))
      const minZ=Math.min(...foot.map(p=>p[1])),maxZ=Math.max(...foot.map(p=>p[1]))
      const n=Math.max(1,Math.ceil((maxX-minX)/.17)),m=Math.max(1,Math.ceil((maxZ-minZ)/.17))
      const sample=p=>{
        const h=y(at(p))-grade(p)
        low=Math.min(low,h);high=Math.max(high,h)
      }
      for(const p of foot)sample(p)
      for(let i=0;i<=n;i++)for(let j=0;j<=m;j++){
        const x=minX+(maxX-minX)*i/n,z=minZ+(maxZ-minZ)*j/m
        let inside=false
        for(let a=0,b=foot.length-1;a<foot.length;b=a++){
          const [ax,az]=foot[a],[bx,bz]=foot[b]
          if((az>z)!==(bz>z)&&x<(bx-ax)*(z-az)/(bz-az)+ax)inside=!inside
        }
        if(inside)sample([x,z])
      }
    }
  }
  const base=level===undefined?high+f.clearance:level
  if(!Number.isFinite(base)||base<high+.009||base-low>12||Math.abs(base)>1e5)
    throw new RangeError('Choose a plaza elevation above all paving supports and within 12 m of the site.')
  const point=(p,h=0)=>at(p).setY(grade(p)+base+h)
  return {point,depth:Math.max(.115,base-low+.05)}
}

function radialCell(f,r0,r1,a0,a1){
  const at=(r,a)=>[r*Math.cos(a),r*Math.sin(a)]
  return [at(r0,a0(r0)),at(r1,a0(r1)),at(r1,a1(r1)),at(r0,a1(r0))]
}

function radialPavers(f,add,{sectors,tileSize,pathWidth,diskRadius,innerRadius,
  outerInnerRadius,radius}){
  const count=sectors, step=tau/count, axisAngle=0
  const half=at=>Math.asin(Math.min(.999999,pathWidth/(2*at)))
  const lower=(i,r)=>axisAngle+i*step+half(r)
  const upper=(i,r)=>axisAngle+(i+1)*step-half(r)
  const rows=(a,b)=>Math.max(1,Math.ceil((b-a)/tileSize))
  const acrossPath=()=>{
    const n=Math.max(1,Math.round(pathWidth/tileSize))
    return n%2?n:Math.max(1,n-1)
  }
  const fillArcBand=(r0,r1,role,color)=>{
    const radialRows=rows(r0,r1)
    for(let sector=0;sector<count;sector++){
      // Keep the angular facet count fixed across every radial row. Matching
      // vertices on adjoining rings prevent coplanar slivers and z-fighting.
      const span=Math.max(0,upper(sector,r1)-lower(sector,r1))
      const across=Math.max(1,Math.ceil(span*r1/tileSize))
      if(span<1e-7)continue
      for(let row=0;row<radialRows;row++){
        const lo=r0+(r1-r0)*row/radialRows,hi=r0+(r1-r0)*(row+1)/radialRows
        for(let col=0;col<across;col++){
          const u=col/across,v=(col+1)/across
          const a0=r=>lower(sector,r)+(upper(sector,r)-lower(sector,r))*u
          const a1=r=>lower(sector,r)+(upper(sector,r)-lower(sector,r))*v
          add(role,radialCell(f,lo,hi,a0,a1),color(sector,row,col,radialRows,across))
        }
      }
    }
  }
  const fillSpokes=()=>{
    const across=acrossPath()
    const endRadius=radius*Math.cos(half(radius))
    for(const [start,end] of [[diskRadius,innerRadius],[innerRadius,outerInnerRadius],[outerInnerRadius,radius]]){
      const radialRows=rows(start,end)
      for(let spoke=0;spoke<count;spoke++)for(let row=0;row<radialRows;row++){
        const lo=start+(end-start)*row/radialRows
        const hi=start+(end-start)*(row+1)/radialRows
        for(let col=0;col<across;col++){
          const u=col/across,v=(col+1)/across,angle=axisAngle+spoke*step
          const a0=r=>angle-half(r)+2*half(r)*u
          const a1=r=>angle-half(r)+2*half(r)*v
          const endCut=end===radius&&row===radialRows-1
          const chord=q=>[
            endRadius*Math.cos(angle)-pathWidth*(q-.5)*Math.sin(angle),
            endRadius*Math.sin(angle)+pathWidth*(q-.5)*Math.cos(angle)
          ]
          const foot=endCut?[
            [lo*Math.cos(a0(lo)),lo*Math.sin(a0(lo))],
            chord(u),chord(v),
            [lo*Math.cos(a1(lo)),lo*Math.sin(a1(lo))]
          ]:radialCell(f,lo,hi,a0,a1)
          add('mosaic-sett',foot,(row+col+spoke)%5===0?0x9d8b72:0xc1b293,endCut?0:undefined)
        }
      }
    }
  }

  const pathAcross=acrossPath(),diskAngles=[]
  for(let sector=0;sector<count;sector++){
    const phi=axisAngle+sector*step,lo=phi-half(diskRadius),hi=phi+half(diskRadius)
    for(let col=0;col<pathAcross;col++)diskAngles.push(lo+(hi-lo)*col/pathAcross)
    const gapLo=lower(sector,diskRadius),gapHi=upper(sector,diskRadius)
    const gapSpan=upper(sector,innerRadius)-lower(sector,innerRadius)
    const gapAcross=Math.max(1,Math.ceil(gapSpan*innerRadius/tileSize))
    for(let col=0;col<gapAcross;col++)diskAngles.push(gapLo+(gapHi-gapLo)*col/gapAcross)
  }
  const disk=diskAngles.map(a=>[diskRadius*Math.cos(a),diskRadius*Math.sin(a)])
  add('mosaic-sett',disk,0xb7a385)
  fillArcBand(diskRadius,innerRadius,'border-sett',()=>0xd0c1a4)
  fillSpokes()
  const rimBands=[0x8b8172,0xd1c2a5,0x748078,0xc0ad8e]
  fillArcBand(outerInnerRadius,radius,'border-sett',(sector,row,col,radialRows)=>
    rimBands[Math.min(rimBands.length-1,Math.floor((row+.5)*rimBands.length/radialRows))])

  const outline=[]
  for(let sector=0;sector<count;sector++){
    const phi=axisAngle+sector*step,lo=phi-half(radius),hi=phi+half(radius),
      endRadius=radius*Math.cos(half(radius))
    const chordPoints=acrossPath()
    for(let i=0;i<=chordPoints;i++){
      const s=pathWidth*(i/chordPoints-.5)
      outline.push([endRadius*Math.cos(phi)-s*Math.sin(phi),endRadius*Math.sin(phi)+s*Math.cos(phi)])
    }
    const gapLo=lower(sector,radius),gapHi=upper(sector,radius)
    const across=Math.max(1,Math.ceil((gapHi-gapLo)*radius/tileSize))
    for(let i=1;i<across;i++){
      const a=gapLo+(gapHi-gapLo)*i/across
      outline.push([radius*Math.cos(a),radius*Math.sin(a)])
    }
  }
  const beds=[]
  for(let sector=0;sector<count;sector++){
    const radialSteps=Math.max(4,Math.min(24,Math.ceil((outerInnerRadius-innerRadius)/.34)))
    const arcSteps=Math.max(4,Math.min(32,Math.ceil((upper(sector,outerInnerRadius)-lower(sector,outerInnerRadius))*outerInnerRadius/.24)))
    const outlineLocal=[]
    for(let i=0;i<=radialSteps;i++){
      const r=innerRadius+(outerInnerRadius-innerRadius)*i/radialSteps
      outlineLocal.push(radialCell(f,r,r,r=>lower(sector,r),r=>lower(sector,r))[0])
    }
    for(let i=1;i<=arcSteps;i++){
      const u=i/arcSteps,a=lower(sector,outerInnerRadius)*(1-u)+upper(sector,outerInnerRadius)*u
      outlineLocal.push([outerInnerRadius*Math.cos(a),outerInnerRadius*Math.sin(a)])
    }
    for(let i=radialSteps-1;i>=0;i--){
      const r=innerRadius+(outerInnerRadius-innerRadius)*i/radialSteps
      const a=upper(sector,r)
      outlineLocal.push([r*Math.cos(a),r*Math.sin(a)])
    }
    for(let i=arcSteps-1;i>=0;i--){
      const u=i/arcSteps,a=lower(sector,innerRadius)*(1-u)+upper(sector,innerRadius)*u
      outlineLocal.push([innerRadius*Math.cos(a),innerRadius*Math.sin(a)])
    }
    beds.push({sector,outline:outlineLocal.map(([x,z])=>{
      const p=f.at(x,z)
      return {x:p.x,y:f.ground(p.x,p.z),z:p.z}
    })})
  }
  return {outline,beds,step,pathAcross:acrossPath()}
}

function pedestalCourse(model,f,point,role,radius,bottomY,topY,color,gradeBottom=false,sides=48){
  const angle0=0,center=f.center
  const lowerRing=[],upperRing=[]
  for(let i=0;i<sides;i++){
    const angle=angle0+tau*i/sides,x=radius*Math.cos(angle),z=radius*Math.sin(angle)
    const world=f.at(x,z)
    lowerRing.push(gradeBottom?point([x,z]):world.clone().setY(bottomY))
    upperRing.push(world.clone().setY(topY))
  }
  const footCenter=gradeBottom?point([0,0]):center.clone().setY(bottomY)
  const capCenter=center.clone().setY(topY)
  const part=model.add(role,'stone',color,{center:xyz(capCenter),radius,height:topY-bottomY},batch=>{
    const tone=.96
    const top=batch.vertex(capCenter,vec(0,1,0),0,0,tone)
    for(const p of upperRing)batch.vertex(p,vec(0,1,0),p.x-center.x,p.z-center.z,tone)
    for(let i=0;i<sides;i++)batch.indices.push(top,top+1+(i+1)%sides,top+1+i)
    const dx=point([1,0]).y-point([0,0]).y,dz=point([0,1]).y-point([0,0]).y
    const down=vec(dx,-1,dz).normalize(),bottom=batch.vertex(footCenter,down,0,0,tone*.62)
    for(const p of lowerRing)batch.vertex(p,down,p.x-center.x,p.z-center.z,tone*.62)
    for(let i=0;i<sides;i++)batch.indices.push(bottom,bottom+1+i,bottom+1+(i+1)%sides)
    for(let i=0;i<sides;i++){
      const j=(i+1)%sides
      face(batch,upperRing[i],upperRing[j],lowerRing[j],lowerRing[i],
        upperRing[i].distanceTo(upperRing[j]),topY-bottomY,tone*.78)
    }
  })
  model.plan.surfaces.push({id:part.id,role:'slab',points:upperRing.map(xyz),
    below:Math.max(0,topY-Math.min(...lowerRing.map(p=>p.y)))})
  return {part,upperRing}
}

function buildParterre(kind,f,o,heightAt,site){
  if(!Number.isInteger(o.sectors??4)||(o.sectors??4)<3||(o.sectors??4)>8)
    throw new RangeError('Choose between 3 and 8 parterre sectors.')
  if(o.pedestal!==undefined&&typeof o.pedestal!=='boolean')
    throw new RangeError('Choose whether the parterre has a central pedestal.')
  const detail=o.detail??'full'
  if(detail!=='full'&&detail!=='low')throw new RangeError('Choose full or low plaza detail.')
  const sectors=o.sectors??4,pedestal=o.pedestal??true,diameter=f.width,radius=diameter/2
  const tileSize=detail==='full'?Math.max(f.size,diameter/96):Math.max(f.size*1.6,diameter/64)
  const pathWidth=Math.max(.075*diameter,.22)
  const ringWidth=Math.max(.06,.035*diameter)
  const outerWidth=.15*diameter
  const clearanceWidth=pathWidth/(2*Math.sin(Math.PI/sectors))
  const innerRadius=Math.max(.16*diameter,clearanceWidth+Math.max(.045,f.size*.32)+ringWidth)
  const diskRadius=innerRadius-ringWidth
  const outerInnerRadius=radius-outerWidth
  if(innerRadius>=outerInnerRadius-.12)
    throw new RangeError('Choose a wider parterre for this sector count and paving size.')

  f.ground=heightAt
  const cells=[],add=(role,foot,color,bevel)=>cells.push({role,foot,color,bevel,lift:0,material:'stone'})
  const grid=radialPavers(f,add,{sectors,tileSize,pathWidth,diskRadius,innerRadius,
    outerInnerRadius,radius})
  const {point,depth}=survey(f,cells,heightAt,o.levelY)
  const world=p=>xyz(point(p))
  const outline=grid.outline.map(world)
  const connectorRadius=radius*Math.cos(Math.asin(pathWidth/(2*radius)))
  const plan={kind,anchors:f.anchors,length:f.length,width:diameter,seed:o.seed??19,detail,closed:false,
    parts:[],connectors:[],surfaces:[],plaza:{shape:'parterre',pattern:null,center:world([0,0]),
      outline,hole:[],radius,pathWidth,connectorRadius,diskRadius,centerRadius:innerRadius,bedOuterRadius:outerInnerRadius,
      sectors,pedestal,beds:grid.beds}}
  const model=new Assembly(plan)
  for(const {role,foot,color,bevel,lift,material} of cells){
    const top=foot.map(p=>point(p,lift))
    for(const mesh of site?.meshes??[])if(mesh.lift(top,{above:f.headroom})>0)
      throw new RangeError('A rock intersects the paving or its headroom.')
    sett(model,role,material,color,top,depth+lift,bevel??(role==='border-sett'?.009:.004),'slab')
  }
  if(pedestal){
    const centerY=point([0,0]).y,diskR=diskRadius
    const baseH=Math.min(.12,Math.max(.06,diameter*.03)),capH=Math.min(.09,Math.max(.05,diameter*.022))
    const totalH=Math.min(.8,Math.max(.28,diameter*.14)),shaftTop=centerY+totalH-capH
    const base=pedestalCourse(model,f,point,'pedestal-base',diskR*.70,centerY,centerY+baseH,0xcbbb9f,true)
    const shaft=pedestalCourse(model,f,point,'pedestal-shaft',diskR*.52,centerY+baseH,shaftTop,0xb7a384,false)
    const cap=pedestalCourse(model,f,point,'pedestal-cap',diskR*.62,shaftTop,centerY+totalH,0xd3c2a2,false)
    for(const row of [base,shaft,cap])for(const mesh of site?.meshes??[])
      if(mesh.lift(row.upperRing,{above:f.headroom})>0)
        throw new RangeError('A rock intersects the parterre pedestal or its headroom.')
  }
  for(let i=0;i<sectors;i++){
    const angle=i*grid.step,local=[connectorRadius*Math.cos(angle),connectorRadius*Math.sin(angle)]
    const direction=f.axis.clone().multiplyScalar(Math.cos(angle))
      .addScaledVector(f.side,Math.sin(angle))
    const acrossLocal=[-Math.sin(angle),Math.cos(angle)]
    const left=point([local[0]-acrossLocal[0]*pathWidth/2,local[1]-acrossLocal[1]*pathWidth/2])
    const right=point([local[0]+acrossLocal[0]*pathWidth/2,local[1]+acrossLocal[1]*pathWidth/2])
    plan.connectors.push({id:'radial-'+i,position:xyz(point(local)),direction:xyz(direction),width:pathWidth,
      paving:{crossSlope:(right.y-left.y)/pathWidth}})
  }
  return model.compile()
}

export function buildPlaza(kind,points,o={},heightAt=()=>0,site){
  const f=dimensions(points,o), cells=[]
  if(f.shape==='parterre'){
    f.anchors=points
    return buildParterre(kind,f,o,heightAt,site)
  }
  const add=(role,foot,color,lift=0,material='stone')=>cells.push({role,foot,color,lift,material})
  const {shape,pattern,width,length,axis}=f
  const make=shape==='grate'?grille:shape==='triangle'||shape==='island'?island:rectangle
  const {outline,hole}=make(f,add)
  const {point,depth}=survey(f,cells,heightAt,o.levelY)
  const world=p=>xyz(point(p))
  const plan={kind,anchors:points,length,width,seed:o.seed??19,detail:o.detail??'full',closed:false,
    parts:[],connectors:[],surfaces:[],plaza:{shape,pattern:make===rectangle?pattern:null,
      center:world([0,0]),outline:outline.map(world),hole:hole.map(world)}}
  const model=new Assembly(plan)
  for(const {role,foot,color,lift,material} of cells){
    const iron=material==='metal'
    const top=foot.map(p=>point(p,lift))
    for(const mesh of site?.meshes??[])if(mesh.lift(top,{above:f.headroom})>0)
      throw new RangeError('A rock intersects the paving or its headroom.')
    sett(model,role,material,color,top,iron?.067:depth+lift,iron?.002:role==='border-sett'?.009:.004,
      iron?'tree-grate':'slab')
  }
  for(const sign of [-1,1]){
    const p=shape==='triangle'?outline[sign<0?outline.length/2:0]:[sign*length/2,0]
    plan.connectors.push({id:sign<0?'start':'end',position:xyz(point(p,make===island?.042:0)),
      direction:xyz(axis.clone().multiplyScalar(sign)),width:make===island?Math.min(.6,width/3):width})
  }
  return model.compile()
}
