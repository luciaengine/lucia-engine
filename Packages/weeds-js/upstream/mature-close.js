import {BufferGeometry,Float32BufferAttribute,Matrix3,Matrix4,Euler,Vector3} from 'three'
import {oakBlades,oakTwig} from './oak-shoot.js'
import {stream} from './branching.js'
import {frames,leafyFrame,edgeStation} from './mature.js'

// Four opaque blade swatches in the unused colour rows over the fibre
// normal map. The actual outline, fold and curl come from the twig mesh.
export function paintBlades(pixels,stride,ox,oy,f,relief){
  if(f.summerOak&&relief)return oakBlades(pixels,relief,stride,ox,oy)
  const heart=f.profile==='linden'
  const random=stream(1281),pairs=f.mantle?5:f.tiers?8:6
  for(let i=0;i<4;i++){
    const veins=[]
    for(let n=0;n<pairs;n++)veins.push({
      start:(n+.31+random.range(-.085,.085))*.86/pairs,
      sweep:random.range(.153,.26)*(1-.56*n/pairs),skew:random.range(-.026,.026)
    })
    for(let y=0;y<124;y++)for(let x=0;x<192;x++){
      const u=(x-95.5)/79,rowT=(y-5.5)/112,t=heart?(rowT-.14)/.86:rowT,r=Math.abs(u),side=Math.sign(u)
      const mid=t<0&&heart?0:Math.max(0,1-r/(.024-.014*t))
      let vein=0,net=0
      for(const row of veins){
        const d=t-row.start-side*row.skew*r-row.sweep*(r+.32*r*r)
        const branch=Math.max(0,1-Math.abs(d)*116)
        vein=Math.max(vein,branch*(1-.58*r))
        const cross=Math.sin(47*r+19*d+2.6*Math.sin(21*d+i))
        net=Math.max(net,Math.max(0,1-7*Math.abs(cross))*Math.max(0,1-15*Math.abs(d)))
      }
      if(heart){
        const basal=Math.min(Math.abs(t+.08*r),Math.abs(t-.106*r))
        vein=Math.max(vein,.87*Math.max(0,1-107*basal)*(1-.59*r))
      }
      const pleat=Math.sin(6.283*pairs*(t-.144*r-.05*r*r)+i*.19)
      const tissue=.735+.088*t+.056*u+.061*Math.sin(17*t+4*u+i)+.063*net+
        .04*pleat+.038*Math.cos(23*u+9*t+i)+.095*(random()-.5)
      const rib=mid*(1-.61*t)+.79*vein
      const j=4*((oy+900+y)*stride+ox+192*i+x)
      pixels[j]=Math.min(255,235*tissue+94*rib)
      pixels[j+1]=Math.min(255,248*tissue+66*rib)
      pixels[j+2]=Math.min(255,211*tissue+51*rib)
      pixels[j+3]=255
    }
  }
}

// Interpolate the rim through four neighbouring stations. At a stem
// or tip, extrapolate the end tangent from the remaining three.
function marginCurve(p,x,y,n,q,base,tip){
  const d0=base?2*(y-x)-.5*(n-x):.5*(y-p)
  const d1=tip?2*(y-x)-d0:.5*(n-x)
  return x+(y-x)*q*q*(3-2*q)+q*(1-q)*((1-q)*d0-q*d1)
}

export function closeTwig(t,f,tileX,tileY,stride){
  if(f.summerOak)
    return oakTwig(t,f,tileX,tileY,stride)
  const geometry=new BufferGeometry()
  const rows=f.outline.length,points=t.position.slice(),index=t.index.slice(0,t.woodIndices)
  let span=1
  for(const w of f.outline)span=Math.max(span,w)
  const heart=f.profile==='linden',teeth=f.profile==='birch'
  const curved=heart||teeth,steps=curved?4:2
  // The long arc from the petiole to the shoulder takes an extra
  // group of samples. Preserve the same near pool as the wider leaves.
  const n=points.length/3+2*((steps-1)*(rows-1)+(curved?4:0))*t.blades.length
  const uv=new Float32Array(2*n),flex=new Float32Array(n),color=new Float32Array(3*n)
  color.set(t.color)
  for(let i=0;i<n;i++){
    uv[2*i]=(tileX+1000)/stride
    uv[2*i+1]=(tileY+998)/stride
    flex[i]=-1 // stem or stalk
  }
  for(let i=0;i<t.blades.length;i++){
    const start=t.blades[i]-3*Math.floor(rows/2)
    const bend=.48+.22*Math.sin(7.53*i)
    function blade(key,w,t,flexAt=t){
      uv[2*key]=(tileX+96+(i%4)*192+79*w/span)/stride
      uv[2*key+1]=(tileY+906+112*(heart?.14+.86*t:t))/stride
      flex[key]=bend*flexAt
    }
    function triangle(side,a,b,c){
      if(side===1)index.push(a,b,c)
      else index.push(a,c,b)
    }
    for(let j=0;j<rows;j++){
      const k=start+3*j,station=j/(rows-1)
      blade(k,0,station)
      for(let side=1;side<=2;side++){
        const sign=side===1?-1:1,w=f.outline[j]
        blade(k+side,sign*w,edgeStation(f,station),station)
        if(!j)continue
        const a=k-3,b=k,prior=f.outline[j-1],tip=j===rows-1,base=j===1
        const count=base&&curved?steps+4:steps
        const split=base?1:tip?count-1:count/2
        let last=a+side
        for(let l=1;l<count;l++){
          const m=points.length/3
          const wave=teeth?Math.sin(i*2.41+side*2.7+j*3.5+l):0
          const q=(l+(teeth?(l%2?.21:0)+.081*wave:0))/count
          const along=(j-1+q)/(rows-1)
          let width,edgeT=edgeStation(f,along)
          if(curved){
            // Project alternating sizes of teeth along the local outward
            // normal. A width-only offset loses them at the shoulders.
            const amp=l%4===1?.008:l%4===3?.020:-.0036
            const tooth=teeth?amp*(1+.18*wave)*Math.min(1,24*along,8*(1-along)):0
            const half=f.leaf[2]*.5
            const angle=Math.atan((w-prior)*half*(rows-1))
            const across=tooth*Math.cos(angle)/half,rise=-tooth*Math.sin(angle)
            edgeT+=rise
            width=marginCurve(f.outline[j-2],prior,w,f.outline[j+1],q,base,tip)+across
            const expansion=across/(prior+(w-prior)*q||1)
            for(let c=0;c<3;c++){
              const key=3*(a+side)+c,x=points[key],y=points[key+9]
              const rib=points[3*a+c],delta=points[3*b+c]-rib
              points.push(marginCurve(points[key-9],x,y,points[key+18],q,base,tip)+
                expansion*(x+(y-x)*q-rib-delta*q)+rise*(rows-1)*delta)
            }
          }else{
            // Oak lobes overhang their sinuses.
            const blend=f.mantle?(w>prior?.73:.27):.5,swell=f.mantle?1.045:1.027
            width=swell*(prior+(w-prior)*blend)
            for(let c=0;c<3;c++){
              const x=points[3*a+c],y=points[3*b+c]
              const left=points[3*(a+side)+c]-x,right=points[3*(b+side)+c]-y
              points.push(x+(y-x)*q+swell*(left+(right-left)*blend))
            }
          }
          for(let c=0;c<3;c++)color[3*m+c]=color[3*k+c]
          blade(m,sign*Math.min(1.11*span,width),edgeT,along)
          // Fan both cheeks off the first rib. At the tip, leave the
          // final fan on the penultimate rib to avoid zero-area faces.
          if(!base||l>1)triangle(side,last,l<=split?a:b,m)
          if(l===split)triangle(side,a,b,m)
          last=m
        }
        if(!tip)triangle(side,last,b,b+side)
      }
    }
  }
  const position=new Float32BufferAttribute(points,3)
  geometry.setAttribute('position',position)
  geometry.setIndex(index)
  geometry.computeVertexNormals()
  geometry.computeBoundingBox()
  return {position,normal:geometry.attributes.normal,color,uv,flex,
    centre:geometry.boundingBox.getCenter(new Vector3()),index:geometry.index.array}
}

// One bounded set of slots shared by the batch. Each occupied slot
// replaces the sheets for exactly one shoot, including its petioles.
// All scratch storage, transforms and update ranges live across frames.
export function closeSprays(trees,shapes,rows,width){
  let vertices=0,indices=0,available=0
  const rotation=new Euler(0,0,0,'YXZ'),matrix=new Matrix4(),normal=new Matrix3()
  const p=new Vector3(),worldEye=new Vector3()
  const sunlight=trees.some(tree=>frames.get(tree).woodForm.summerOak)
  const sources=trees.map((tree,i)=>{
    const sheet=shapes[i][0].userData.sprays
    if(!sheet)return
    const {woodForm:f,tips,basal,instances}=leafyFrame(tree)
    const twigs=tree.twigs.map(t=>closeTwig(t,f,i%width*1024,Math.floor(i/width)*1024,width*1024))
    for(const twig of twigs){
      vertices=Math.max(vertices,twig.position.count)
      indices=Math.max(indices,twig.index.length)
    }
    const centres=new Float32Array(3*sheet.count)
    let first=sheet.count,end=0
    for(let j=0;j<sheet.count;j++){
      const id=sheet.ids?.[j]??j
      if(id>=tips.length&&id<tips.length+basal){
        first=Math.min(j,first);end=j+1
      }
      const [variant,x,y,z,yaw,pitch]=instances[id]
      p.copy(twigs[variant].centre).applyEuler(rotation.set(pitch,yaw,0,'YXZ'))
      centres[3*j]=x+p.x;centres[3*j+1]=y+p.y;centres[3*j+2]=z+p.z
    }
    const oak=!!twigs[0].thickness
    let reach=0
    if(oak)for(const [j,t] of tree.twigs.entries()){
      for(const k of t.blades)reach=Math.max(reach,p.fromArray(t.position,3*k).distanceTo(twigs[j].centre))
    }
    return {sheet,twigs,centres,instances,first,end,oak,reach}
  })
  if(!vertices||!indices)return
  for(const row of rows){
    const source=sources[row.tree]
    if(!source)continue
    available+=source.sheet.count
    row.slots=new Int32Array(source.sheet.count).fill(-1)
    row.inverse=row.matrix.clone().invert()
  }
  // A full oak shoot must not reduce the number of close leaves on a
  // nearby birch. In a mixed grove pack only the occupied shoots by size.
  const large=sources.some(s=>s?.oak),mixed=large&&sources.some(s=>s&&!s.oak)
  const oakLimit=7
  const count=Math.min(available,mixed?96:Math.min(large?oakLimit:96,
    Math.floor(450000/indices),Math.floor(140000/vertices)))
  if(!count)return
  const capacity=mixed?140000:vertices*count,limit=mixed?450000:indices*count
  const distance=new Float64Array(count),shoot=new Int32Array(count),owner=new Int32Array(count)
  const kept=new Uint8Array(count),slots=Array.from({length:count},()=>({row:null,id:-1,twig:null,base:-1}))
  let start,attributes,ranges,extra=0
  function reserve(geometry,offset){
    start=offset
    attributes=geometry.attributes
    ranges=Object.values(attributes).filter(attr=>sunlight||attr!==attributes.detail)
      .map(attr=>({attr,range:{start:0,count:0}}))
    // Unused slots are not indexed. Keep their attributes well-defined.
    for(let i=start;i<start+capacity;i++){
      attributes.normal.setY(i,1)
      attributes.rind.setW(i,1)
      attributes.base.setW(i,1)
    }
  }
  function template(source,id){
    const j=source.sheet.ids?.[id]??id
    return source.twigs[source.instances[j][0]]
  }
  function place(s,base){
    const {row,id}=s,source=sources[row.tree],instance=source.instances[source.sheet.ids?.[id]??id]
    const t=s.twig,a=attributes
    s.base=base
    row.dirty=true
    matrix.makeRotationFromEuler(rotation.set(instance[5],instance[4],0,'YXZ'))
    matrix.setPosition(instance[1],instance[2],instance[3]).premultiply(row.matrix)
    normal.getNormalMatrix(matrix)
    // Inherit exactly the neighbour shade and season of the replaced card.
    const ref=row.runs[0][source.sheet.start+id*source.sheet.step]
    const red=a.color.getX(ref),green=a.color.getY(ref),blue=a.color.getZ(ref),sky=Math.abs(a.rind.getW(ref))
    const wood=row.tone*(.56+.44*sky)
    for(let i=0;i<t.position.count;i++){
      const k=base+i,w=t.flex[i],blade=w>=0
      p.fromBufferAttribute(t.position,i).applyMatrix4(matrix)
      a.position.setXYZ(k,p.x,p.y,p.z)
      p.fromBufferAttribute(t.normal,i).applyNormalMatrix(normal)
      if(!p.lengthSq())p.set(0,1,0)
      a.normal.setXYZ(k,p.x,p.y,p.z)
      a.color.setXYZ(k,t.color[3*i]*(blade?red:wood),t.color[3*i+1]*(blade?green:wood),t.color[3*i+2]*(blade?blue:wood))
      a.base.setXYZW(k,row.root.x,row.root.y,row.root.z,row.scale)
      a.uv.setXY(k,t.uv[i*2],t.uv[i*2+1])
      a.loose.setX(k,blade?w:0)
      if(blade&&a.rind.getZ(ref)>0){
        a.detail.copyAt(k,a.detail,ref)
        a.rind.setXYZW(k,-2,a.rind.getY(ref),a.rind.getZ(ref)*(t.thickness?.[i]??1),sky)
      }else{
        if(sunlight)a.detail.setXYZW(k,0,0,0,0)
        a.rind.setXYZW(k,blade?-2:0,0,0,sky)
      }
    }
  }
  // A long shoot may put a blade right at the lens while its centre is
  // behind several other sprays. Only visit midribs inside the reach bound.
  const blade=new Vector3()
  function bladeDistance(source,row,id){
    const instance=source.instances[source.sheet.ids?.[id]??id]
    const t=trees[row.tree].twigs[instance[0]]
    normal.setFromMatrix4(matrix.makeRotationFromEuler(rotation.set(instance[5],instance[4],0,'YXZ')))
    const x=p.x-instance[1],y=p.y-instance[2],z=p.z-instance[3]
    let best=Infinity
    for(let i=0;i<t.blades.length;i++){
      blade.fromArray(t.position,3*t.blades[i]).applyMatrix3(normal)
      const dx=x-blade.x,dy=(y-blade.y)*row.tall,dz=z-blade.z
      best=Math.min(best,dx*dx+dy*dy+dz*dz)
    }
    return best
  }
  function update(eye,world){
    let filled=0
    kept.fill(0)
    worldEye.copy(eye).applyMatrix4(world)
    for(let i=0;i<rows.length;i++){
      const row=rows[i]
      if(!row.slots||row.first!==0)continue
      // The base LOD follows tree size, but enlarging a placement or
      // its parent must never buy costly shoots past eight world metres.
      const local=row.root.distanceTo(eye)/row.scale
      if(local>=8)continue
      const d=Math.max(local,p.copy(row.root).applyMatrix4(world).distanceTo(worldEye))
      if(d>=8)continue
      const radius=Math.min(2.35,(8-d)*1.6)
      const source=sources[row.tree],{centres,first,end,oak}=source
      const margin=source.reach*Math.max(1,row.tall)
      let outer=(radius/Math.sqrt(.8)+margin)**2
      p.copy(eye).applyMatrix4(row.inverse)
      for(let j=0;j<row.slots.length;j++){
        const x=p.x-centres[3*j],y=(p.y-centres[3*j+1])*row.tall,z=p.z-centres[3*j+2]
        // Isolated basal shoots read edge-on against the trunk well
        // before the crown cards do. Give them priority in the same pool.
        const weight=j>=first&&j<end?.34:1
        const centre=x*x+y*y+z*z
        if(oak&&centre*weight>outer)continue
        const score=(oak?bladeDistance(source,row,j):centre)*weight*(row.slots[j]>=0?.8:1)
        if(score>radius*radius||filled===count&&score>=distance[count-1])continue
        let k=Math.min(filled,count-1)
        while(k&&score<distance[k-1]){
          distance[k]=distance[k-1];owner[k]=owner[k-1];shoot[k]=shoot[k-1];k--
        }
        distance[k]=score;owner[k]=i;shoot[k]=j
        if(filled<count)filled++
        // Beyond this bound even the closest blade with slot priority
        // cannot displace the most distant selected shoot.
        if(oak&&filled===count)outer=(Math.sqrt(distance[count-1]/.8)+margin)**2
      }
    }
    if(mixed){
      let n=0,v=0,t=0,oaks=0
      for(let i=0;i<filled;i++){
        const source=sources[rows[owner[i]].tree]
        const twig=template(source,shoot[i])
        if(source.oak&&oaks===oakLimit||v+twig.position.count>capacity||t+twig.index.length>limit)continue
        if(source.oak)oaks++
        v+=twig.position.count;t+=twig.index.length
        owner[n]=owner[i];shoot[n]=shoot[i];n++
      }
      filled=n
    }
    for(let i=0;i<filled;i++){
      const slot=rows[owner[i]].slots[shoot[i]]
      if(slot>=0)kept[slot]=1
    }
    let changed=false,free=0
    for(let i=0;i<count;i++){
      const s=slots[i]
      if(!kept[i]&&s.row){
        s.row.dirty=true
        s.row.slots[s.id]=-1;s.row=null;changed=true
      }
    }
    for(let i=0;i<filled;i++){
      const row=rows[owner[i]],id=shoot[i]
      if(row.slots[id]>=0)continue
      while(kept[free])free++
      const s=slots[free],source=sources[row.tree]
      s.row=row;s.id=id;s.base=-1
      s.twig=template(source,id)
      row.slots[id]=free++
      changed=true
    }
    if(!changed)return false
    let offset=start,lo=start+capacity,hi=start
    for(let i=0;i<count;i++){
      const s=slots[i]
      if(!s.row)continue
      const base=mixed?offset:start+i*vertices
      offset=base+s.twig.position.count
      if(s.base===base)continue
      place(s,base)
      lo=Math.min(lo,base);hi=offset
    }
    if(hi>lo)for(let i=0;i<ranges.length;i++){
      const {attr,range}=ranges[i],first=lo*attr.itemSize
      const end=hi*attr.itemSize
      const pending=attr.updateRanges.length!==0
      const last=pending?Math.max(end,range.start+range.count):end
      range.start=pending?Math.min(first,range.start):first
      range.count=last-range.start
      attr.updateRanges[0]=range
      attr.needsUpdate=true
    }
    return changed
  }
  function write(out,offset){
    let n=offset
    extra=0
    for(let i=0;i<count;i++){
      const s=slots[i]
      if(!s.row)continue
      const {base,twig:{index}}=s
      for(let j=0;j<index.length;j++)out[n++]=base+index[j]
      extra+=(index.length-sources[s.row.tree].sheet.step)/3
    }
    return n
  }
  // Fill each hole with an unselected card from the tail. The original
  // index run stays immutable and no subarrays are created during update.
  function trim(row,out,offset){
    const {start,step,count}=sources[row.tree].sheet
    let end=count
    for(let j=0;j<end;j++){
      if(row.slots[j]<0)continue
      do{end--}while(end>j&&row.slots[end]>=0)
      for(let k=0;k<step;k++)out[offset+start+j*step+k]=row.runs[0][start+end*step+k]
    }
    return start+end*step
  }
  return {vertices:capacity,indices:limit,reserve,update,write,trim,get extra(){return extra}}
}
