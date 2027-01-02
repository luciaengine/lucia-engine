import {Box3,Matrix4,Vector3} from 'three/webgpu'
import {foliage} from './habits.js'
import {shootCentre} from './shoots.js'

// A box around just the shoot bases is enough for the handover to leaf
// geometry. In particular a tall beech can be overhead without a single
// nearby leaf. Keep separate bounds for the cards and for the base of the
// stem. Root shoots shouldn't lower the whole crown to ground level.
export function crownOf(t){
  const bases=new Box3(),body=new Box3(),foot=new Box3(),point=new Vector3()
  const p=t.packets
  let longest=0,sprout=0
  for(let i=0;i<12*t.count;i+=12){
    point.fromArray(p,i);bases.expandByPoint(point)
    if(p[i+11]<0){
      foot.expandByPoint(point);sprout=Math.max(sprout,p[i+3])
    }else{
      body.expandByPoint(point);longest=Math.max(longest,p[i+3])
    }
  }
  // Enough room for the longest variant and the top of the tree bending.
  const wind=t.height*.055
  // A small stratified sample of real spray centres. Its summed area
  // estimates leaf overlap along the eye rays, including holes in a crown.
  const n=Math.min(192,t.count),sites=new Float32Array(4*n),leaf=foliage[t.kind]
  const area=(t.shoots.area??0)*t.count/n*leaf.clumping*leaf.beside
  for(let i=0;i<n;i++){
    shootCentre(p,12*i,sites,4*i)
    sites[4*i+3]=p[12*i+3]**2*area
  }
  return {bases,body,foot,reach:longest*1.5,sprout:sprout*1.5,wind,sites}
}

export function atPlace(shape,root,turn,scale,tall,diameter,height){
  const stretch=new Vector3(scale,scale*tall,scale)
  const pose=new Matrix4().makeRotationY(turn).scale(stretch).setPosition(root)
  const bases=shape.bases.clone().applyMatrix4(pose),body=shape.body.clone().applyMatrix4(pose)
  const foot=shape.foot.isEmpty()?null:shape.foot.clone().applyMatrix4(pose)
  const size=scale*Math.max(1,tall),w=diameter*1.25
  const bole=new Box3(new Vector3(-w,-.4,-w),new Vector3(w,Math.min(4,height*.25)*tall*scale,w)).translate(root)
  const reach=shape.reach*size,sprout=shape.sprout*size,wind=shape.wind*size
  const all=bases.clone().union(bole).expandByScalar(Math.max(2.4*reach+wind,diameter*4))
  return {pose,bases,body,foot,bole,all,reach,sprout,wind,sites:shape.sites}
}

// Actual wood bounds, including the roots. Keep fallen leaves separate. A
// single leaf patch can more than double the span of a slender summer tree.
export function woodBounds(w){
  const bare=new Box3(),autumn=new Box3(),point=new Vector3()
  for(let i=0;i<w.position.length;i+=3){
    point.fromArray(w.position,i)
    if(!w.graft||w.graft[i+2]>=-2.5)bare.expandByPoint(point)
    else autumn.expandByPoint(point)
  }
  return {bare,autumn:autumn.union(bare)}
}

// Visit trees front to back. Splat the projected area of each sample into
// four cells, after reading the cover of closer trees. This is a soft LOD
// weight only. Even a completely covered tree keeps its coarse silhouette.
export function overlapMap(){
  const w=64,h=36,layer=new Float32Array(w*h),pending=new Float32Array(192*4),clip=new Matrix4()
  let focal
  function begin(camera,density){
    const p=camera.projectionMatrix.elements
    focal=density*p[0]*p[5]*w*h*.25
    layer.fill(0)
  }
  function cover(row,view){
    const {sites,pose}=row.bounds,m=clip.multiplyMatrices(view,pose).elements
    const weight=focal*row.scale*row.scale
    let at=0,hidden=0
    for(let i=0;i<sites.length;i+=4){
      const x=sites[i],y=sites[i+1],z=sites[i+2],d=m[3]*x+m[7]*y+m[11]*z+m[15]
      if(d<.1)continue
      const u=(m[0]*x+m[4]*y+m[8]*z+m[12])/d*w*.5+(w-1)*.5
      const v=(m[1]*x+m[5]*y+m[9]*z+m[13])/d*h*.5+(h-1)*.5
      if(u<0||u>=w-1||v<0||v>=h-1)continue
      const a=u-(u|0),b=v-(v|0),j=(u|0)+w*(v|0)
      const depth=(layer[j]*(1-a)+layer[j+1]*a)*(1-b)+(layer[j+w]*(1-a)+layer[j+w+1]*a)*b
      hidden+=1-Math.exp(-depth)
      pending[at++]=j;pending[at++]=a;pending[at++]=b;pending[at++]=Math.min(4,sites[i+3]*weight/(d*d))
    }
    for(let i=0;i<at;i+=4){
      const j=pending[i],a=pending[i+1],b=pending[i+2],t=pending[i+3]
      layer[j]+=t*(1-a)*(1-b);layer[j+1]+=t*a*(1-b)
      layer[j+w]+=t*(1-a)*b;layer[j+w+1]+=t*a*b
    }
    return hidden/Math.max(8,at/4)
  }
  return {begin,cover}
}

// Is there any distance along a ray away from the sun at which the
// box can touch the view? Each frustum plane bounds that distance from
// above or below. Using the most favourable corner on every plane is
// conservative. A tree behind the eye can still cast into the picture.
export function castsInto(box,frustum,toSun,margin){
  const {min,max}=box
  let enter=0,leave=Infinity
  for(const {normal:n,constant} of frustum.planes){
    const c=constant+margin+n.x*(n.x<0?min.x:max.x)+n.y*(n.y<0?min.y:max.y)+n.z*(n.z<0?min.z:max.z)
    const d=n.dot(toSun)
    if(d>0)leave=Math.min(leave,c/d)
    else if(d<0)enter=Math.max(enter,c/d)
    else if(c<0)return false
    if(enter>leave)return false
  }
  return true
}
