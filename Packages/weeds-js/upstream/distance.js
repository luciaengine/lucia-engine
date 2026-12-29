import {Box3,Color,Vector3,MathUtils} from 'three'
import {plantBuilder,plantShape,orientFaces} from './plants.js'

const V=(x=0,y=0,z=0)=>new Vector3(x,y,z)
const up=V(0,1,0)
const {clamp}=MathUtils

// Large fern crowns carry many small leaflets. Start their stand while
// the last tier of leaflets is folding away, before it leaves gaps.
export function standDistance(profile,quality){
  if(profile.standAt)return profile.standAt*(quality===2?1.4:quality===0?.7:1)
  // A fruiting crown is already a useful silhouette from a few metres
  // away. Reserve the individual berries and leaflet teeth for close views.
  if(profile.harvest)return Math.max(1.86,profile.mid*(quality===2?.99:quality===0?.478:.674))
  if(profile.submerged)return quality===2?6.25:quality===0?3.5:4.7
  const woodland=profile.habitat==='primeval'
  const ratio=woodland?(quality===0?.73:.94):(quality===0?1.02:1.25)
  return Math.max(4.5,profile.mid*ratio)*(quality===2?1.23:1)
}

// Group by organ first. Farthest-point seeds preserve outlying heads and
// leave the gaps between spikes open. Nothing depends on the camera or time.
function lobes(points,limit,tolerance,vertical=false){
  const dist2=vertical?(p,q)=>(p.x-q.x)**2+(p.z-q.z)**2:(p,q)=>p.distanceToSquared(q)
  const centers=[points.reduce((a,b)=>a.p.y>b.p.y?a:b).p.clone()]
  while(centers.length<limit){
    let best,d2=tolerance*tolerance
    for(const {p} of points){
      let nearest=Infinity
      for(const q of centers)nearest=Math.min(nearest,dist2(p,q))
      if(nearest>d2){d2=nearest;best=p}
    }
    if(!best)break
    centers.push(best.clone())
  }
  let bins
  for(let pass=0;pass<3;pass++){
    bins=centers.map(()=>[])
    for(const sample of points){
      let k=0,dist=Infinity
      for(let j=0;j<centers.length;j++){
        const d=dist2(centers[j],sample.p)
        if(d<dist){dist=d;k=j}
      }
      bins[k].push(sample)
    }
    if(pass<2)bins.forEach((bin,j)=>{
      if(!bin.length)return
      const center=centers[j].setScalar(0)
      let total=0
      for(const {p,area} of bin){center.addScaledVector(p,area);total+=area}
      center.divideScalar(total)
    })
  }
  return bins.filter(bin=>bin.length)
}

// Weight pigment by triangle area. One inflorescence made from hundreds
// of small florets should not outweigh the whole leaf canopy.
function measure(points,kind){
  const a=new Color(0),b=new Color(0),box=new Box3(),center=V()
  let area=0,thin=0,birth=0
  for(const s of points){
    box.expandByPoint(s.p)
    for(const channel of ['r','g','b']){
      a[channel]+=s.fresh[channel]*s.area
      b[channel]+=s.ripe[channel]*s.area
    }
    thin+=s.thin*s.area
    birth+=s.birth*s.area
    center.addScaledVector(s.p,s.area)
    area+=s.area
  }
  a.multiplyScalar(1/area);b.multiplyScalar(1/area)
  const mat={a,b,kind,thin:thin/area}
  return {mat,box,area,birth:birth/area,center:center.divideScalar(area)}
}

// Opaque folded masses, in model space. Keeping the same organ IDs makes the
// reduced mesh respond to the same cut, growth, fruit and dormancy controls.
export function standShape(name,profile,source,variant,seed=0,underground=false){
  if(profile.pads||profile.submerged||profile.habitat==='primeval'||profile.habitat==='scrub'||profile.harvest){
    // Preserve the seams in a lily pad, the arches of each frond and the
    // positions of leaves that define the outer edge of a crown.
    const simple=plantShape(name,variant,seed,true,underground)
    const a=simple.attributes.hinge
    for(let i=0;i<a.count;i++)a.setW(i,-1)
    return simple
  }
  const b=plantBuilder(name)
  const {position,organ,ripeTint,tint}=source.attributes
  const refs=source.index.array,parts=new Map(),vertices=new Map()
  function vertex(i){
    if(vertices.has(i))return vertices.get(i)
    const kind=organ.getX(i)
    const v={i,p:V().fromBufferAttribute(position,i),area:0,
      fresh:new Color().fromBufferAttribute(tint,i),ripe:new Color().fromBufferAttribute(ripeTint,i),
      birth:organ.getW(i),thin:tint.getW(i)}
    if(!parts.has(kind))parts.set(kind,[])
    parts.get(kind).push(v)
    vertices.set(i,v)
    return v
  }
  const u=V(),v=V()
  for(let i=0;i<source.ranges[0];i+=3){
    const a=vertex(refs[i]),d=vertex(refs[i+1]),e=vertex(refs[i+2])
    const area=Math.max(1e-14,u.subVectors(a.p,d.p).cross(v.subVectors(e.p,d.p)).length()/6)
    a.area+=area;d.area+=area;e.area+=area
  }
  const h=profile.height,phase=variant*2.39996+.37
  const broad=profile.woody||profile.hanging||name==='woodFern'
  const hedge=profile.woody||profile.hanging||name==='uprightGeranium'
  const spikes={grapeHyacinth:1,purpleLoosestrife:[3,4,2][variant],lavender:10,mullein:1,cattail:2,teasel:3,greatBurnet:4}[name]
  const stems=parts.get(0)
  const wood=stems&&measure(stems,0)
  const root=V(0,Math.min(0,wood?.box.min.y??0),0)
  const high=stems?.reduce((a,b)=>a.p.y>b.p.y?a:b).p
  const fork=high&&root.clone().lerp(high,broad?.19:.51)
  const limbs=[]
  function cane(start,tip,r,angle){
    const side=V(Math.cos(angle),0,Math.sin(angle))
    for(let i=0;i<2;i++){
      const n=V(-side.z,.38,side.x).normalize()
      const k=b.point(start.clone().addScaledVector(side,-r),n,wood.mat,0,-1,.78,start,0,-.2)
      b.point(start.clone().addScaledVector(side,r),n,wood.mat,0,1,.85,start,0,-.2)
      b.point(tip.clone().addScaledVector(side,-.63*r),n,wood.mat,1,-1,.97,start,0,-.2)
      b.point(tip.clone().addScaledVector(side,.63*r),n,wood.mat,1,1,1,start,0,-.2)
      b.strip(k+2,2,0)
      side.set(-side.z,0,side.x)
    }
  }
  function kite(low,top,middle,side,half,n,material,base,birth){
    const k=b.point(low,n,material,.08,0,.78,base,0,birth)
    for(const s of [-1,1]){
      const normal=n.clone().addScaledVector(side,s*.47).normalize()
      b.point(middle.clone().addScaledVector(side,s*half),normal,material,.58,s,s<0?.95:1.04,base,0,birth)
    }
    b.point(top,n,material,1,0,1.08,base,0,birth)
    b.triangle(k,k+1,k+3,0);b.triangle(k,k+3,k+2,0)
  }
  for(const [kind,points] of parts){
    if(!kind||kind===2&&profile.woody)continue
    const leaf=kind===1||kind===9
    // A single simple leaf is already cheaper than a fitted cluster.
    // Keep its triangles intact instead of fitting a shape to each ring.
    if(leaf&&points.length<=28){
      const ids=new Map(),{normal,hinge}=source.attributes
      for(const {i,p,birth,fresh,ripe,thin} of points){
        const mat={a:fresh,b:ripe,thin,kind}
        const base=V().fromBufferAttribute(hinge,i)
        ids.set(i,b.point(p,V().fromBufferAttribute(normal,i),mat,organ.getY(i),organ.getZ(i),1,base,0,birth))
      }
      for(let j=0;j<source.ranges[0];j+=3){
        if(ids.has(refs[j]))b.triangle(ids.get(refs[j]),ids.get(refs[j+1]),ids.get(refs[j+2]),0)
      }
      continue
    }
    const spike=!leaf&&spikes&&kind!==4
    const limit=leaf?(hedge?26:broad?10:profile.floating?8:6):
      spike?spikes:kind===4?4:name==='meadowsweet'?8:broad?6:4
    const tolerance=profile.floating?.044:leaf?h*.075:spike?h*.043:h*.095
    let clusters
    if(kind===4&&name==='redCurrant'){
      // Keep each fruit clock intact. A pick must remove the same raceme
      // on either side of the transition.
      const racemes=new Map()
      for(const sample of points){
        if(!racemes.has(sample.birth))racemes.set(sample.birth,[])
        racemes.get(sample.birth).push(sample)
      }
      clusters=[...racemes.values()]
    }else clusters=lobes(points,limit,tolerance,spike)
    for(const [j,lobe] of clusters.entries()){
      const {mat,box,area,birth,center}=measure(lobe,kind)
      const size=box.getSize(V()),mid=box.getCenter(V()).lerp(center,.28)
      let angle=Math.hypot(mid.x,mid.z)>.006?Math.atan2(mid.z,mid.x):phase+j*2.4
      if(leaf&&hedge)angle+=1.03*Math.sin(phase+j*2.4)
      const axis=V(Math.cos(angle),0,Math.sin(angle)),side=V(-axis.z,0,axis.x)
      const radius=.5*Math.max(size.x,size.z,.001)
      const base=leaf?V(mid.x*.48,box.min.y,mid.z*.48):center
      if(leaf){
        // A patch of leaves forms a shallow fold. Include both real extreme
        // samples to retain the height of the canopy and its outside contour.
        let lo=Infinity,hi=-Infinity
        for(const {p} of lobe){
          const q=axis.dot(p)
          lo=Math.min(lo,q);hi=Math.max(hi,q)
        }
        const foot=mid.clone().addScaledVector(axis,lo-axis.dot(mid))
        const tip=mid.clone().addScaledVector(axis,hi-axis.dot(mid))
        foot.y=box.min.y;tip.y=box.max.y
        if(hedge&&j%3===0){foot.y=box.max.y;tip.y=box.min.y}
        if(foot.distanceToSquared(tip)<1e-12)continue
        const rise=profile.floating?0:Math.min(radius*.38,size.y*.18)
        const fill=hedge?(name==='nasturtium'?.87:.71):
          name==='wildGarlic'||name==='whiteClover'||name==='daisy'?1.31:
          name==='redClover'?1.18:name==='purpleLoosestrife'?.84:.96
        const half=clamp(area/foot.distanceTo(tip),radius*.24,radius*1.14)*fill
        const normal=up.clone().addScaledVector(axis,-.37).normalize()
        mid.y+=rise
        kite(foot,tip,mid,side,half,normal,mat,base,birth)
        if(broad||size.y>radius*1.3){
          if(hedge){
            mid.addScaledVector(side,half*.55)
            mid.y-=size.y*.27
            mat.a.multiplyScalar(j%2?.86:1.04)
          }
          kite(foot,tip,mid,axis,half*.74,normal,mat,base,birth)
        }
      }else{
        // Side-on spikes read as two intersecting folds. A flat corolla
        // keeps a tilted top face so its colour survives an overhead view.
        if(spike&&size.y>.002){
          // Fit an inclined axis to the flower positions. A long raceme
          // remains narrow even when its tip leans over another stem.
          let xx=0,zz=0,yy=0
          for(const {p,area:w} of lobe){
            const dy=p.y-center.y
            xx+=(p.x-center.x)*dy*w;zz+=(p.z-center.z)*dy*w;yy+=dy*dy*w
          }
          const slope=V(clamp(xx/yy,-.92,.92),1,clamp(zz/yy,-.92,.92))
          const foot=center.clone().addScaledVector(slope,box.min.y-center.y)
          const tip=center.clone().addScaledVector(slope,box.max.y-center.y)
          const r=name==='purpleLoosestrife'?.0126*h:name==='lavender'?Math.min(.014*h,radius):
            clamp(area/(size.y*5.4),radius*.43,radius*.98)
          for(const d of [side,axis]){
            const face=V(-d.z,.41,d.x).normalize()
            const rings=name==='lavender'?[[0,.44],[.51,1.16],[1,.32]]:[[0,.22],[.24,.93],[.67,1],[1,.14]]
            for(const [t,w] of rings){
              const p=foot.clone().lerp(tip,t)
              let k
              for(const s of [-1,1]){
                const id=b.point(p.clone().addScaledVector(d,r*w*s),face,mat,t,s,.8+.26*t,center,0,birth)
                if(s===-1)k=id
              }
              if(t)b.strip(k,2,0)
            }
          }
          if(wood&&foot.y>fork.y)limbs.push(foot)
          continue
        }
        const tall=size.y>radius*1.08
        const weight=name==='meadowsweet'?.83:name==='bugloss'||name==='sage'?.62:
          name==='redCurrant'?.74:name==='shrubRose'&&kind===4?.36:name==='thistle'?.88:
          name==='redClover'||name==='woodAnemone'||name==='shrubRose'?1.15:1
        const half=clamp(Math.sqrt(area*.34),radius*.46,radius*1.06)*weight
        const rise=Math.max(size.y*.5,radius*.33)*Math.sqrt(weight)
        const bottom=V(mid.x,mid.y-rise,mid.z),top=V(mid.x,mid.y+rise,mid.z)
        const n=axis.clone().addScaledVector(up,.42).normalize()
        kite(bottom,top,mid,side,half,n,mat,base,birth)
        if(tall)kite(bottom,top,mid,axis,half,side.clone().addScaledVector(up,.42).normalize(),mat,base,birth)
        else{
          const start=mid.clone().addScaledVector(axis,-half)
          const end=mid.clone().addScaledVector(axis,half)
          start.y-=rise*.53;end.y+=rise*.53
          kite(start,end,mid,side,half,up,mat,base,birth)
        }
        if(wood&&(kind!==4||broad)&&mid.y>fork.y&&high.distanceTo(mid)>h*.064)limbs.push(mid)
      }
    }
  }
  if(name==='fiddlehead'){
    // Preserve the single rolled tip. Average each authored stalk ring,
    // then keep every third centre along the outside of the spiral.
    const rings=new Map()
    for(const {i,p} of stems){
      const t=organ.getY(i)
      if(!rings.has(t))rings.set(t,{p:V(),count:0})
      const ring=rings.get(t)
      ring.p.add(p);ring.count++
    }
    const path=[...rings.values()].map(q=>q.p.divideScalar(q.count))
    let previous=root
    for(let i=2;i<path.length;i++){
      if(i>3&&i%3&&i<path.length-1)continue
      cane(previous,path[i],.0067-.0027*i/path.length,phase)
      previous=path[i]
    }
  }else if(wood){
    const r=clamp(wood.area/(h*19),h*.0048,h*(hedge?.011:broad?.019:.012))
    cane(root,high,r,phase)
    if(broad||!limbs.length||name==='dryStems'||name==='rush'){
      for(const bin of lobes(stems,broad||name==='rush'?6:4,h*.123)){
        const end=bin.reduce((a,b)=>a.p.y>b.p.y?a:b).p
        if(end.y>fork.y||profile.hanging)limbs.push(end)
      }
    }
    const ends=[high]
    for(const tip of limbs){
      if(ends.length>=(broad||name==='rush'?9:5)||ends.some(p=>tip.distanceToSquared(p)<(h*.075)**2))continue
      const base=hedge||name==='rush'||name==='dryStems'||name==='redClover'?root:fork
      cane(base,tip,r*(name==='rush'?1.2:.69),phase+ends.length*2.4)
      ends.push(tip)
    }
  }
  const shape=b.finish(),a=shape.attributes
  // A negative detail marker selects the complementary transition in the
  // shared material. It costs no extra vertex channel or shader variant.
  const xyz=[],normal=[]
  for(let i=0;i<a.position.count;i++){
    a.hinge.setW(i,-1)
    xyz.push(a.position.getX(i),a.position.getY(i),a.position.getZ(i))
    normal.push(a.normal.getX(i),a.normal.getY(i),a.normal.getZ(i))
  }
  orientFaces(shape.index.array,xyz,normal)
  return shape
}
