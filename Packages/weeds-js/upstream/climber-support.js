import {Vector3} from 'three'
import {finite,positive} from './seed.js'

const v=(...args)=>new Vector3(...args)
const front=v(0,0,1),right=v(1,0,0)
const side=(p,n)=>p.clone().addScaledVector(n,-p.dot(n)).normalize()

// Guides use metres on the unfolded support. X runs across the wall, Y runs
// along the floor, up the front, over the coping and down the other side.
// A stem crossing a fold gets a real joint on the outside of that edge.
export function climberSupport(options,scale){
  const {depthAt,allowAt,clearanceAt,supportAt,support}=options
  for(const [name,fn] of Object.entries({depthAt,allowAt,clearanceAt,supportAt})){
    if(fn!=null&&typeof fn!=='function')throw new TypeError(name+' must be a function')
  }
  if(support!=null&&supportAt)throw new RangeError('Choose a support or supportAt')
  if(support!=null&&!['wall','pole','corner'].includes(support.type))throw new RangeError('Invalid climber support')
  const type=support?.type??(supportAt?'surface':'plane')
  const wall=type==='wall',pole=type==='pole',corner=type==='corner'
  const height=wall?positive(support.height,'support.height'):0
  const depth=wall?positive(support.depth,'support.depth'):0
  const radius=pole?positive(support.radius,'support.radius'):0
  if(pole&&radius<.012)throw new RangeError('Pole radius must be at least 0.012 m')
  const end=height+depth
  const relief=depthAt?(x,y)=>finite(depthAt(x*scale,y*scale),'depthAt result')/scale:()=>0
  const room=clearanceAt?p=>finite(clearanceAt(p.x*scale,p.y*scale),'clearanceAt result')/scale-.001:()=>Infinity
  function inside(p,r){
    if(wall&&p.y>end+height-r)return false
    if(room(p)<r)return false
    if(!allowAt)return true
    if(!allowAt(p.x*scale,p.y*scale))return false
    for(let i=0;i<8;i++){
      const a=i*Math.PI/4
      if(!allowAt((p.x+r*Math.cos(a))*scale,(p.y+r*Math.sin(a))*scale))return false
    }
    return true
  }
  function fits(a,b,r,n=0){
    if(!clearanceAt&&!allowAt&&!wall)return true
    const half=.5*a.distanceTo(b),mid=a.clone().lerp(b,.5)
    if(inside(mid,r+half))return true
    return n<7&&inside(mid,r)&&fits(a,mid,r,n+1)&&fits(mid,b,r,n+1)
  }

  // A custom sampler owns a small local chart. Only the skeleton needs
  // sampling, independent of the vertex count or the number of frames.
  function frame(q,lift){
    const {x,y}=q
    const p=v(x,y,0),n=front.clone(),u=right.clone()
    if(supportAt){
      const site={position:p,normal:n,right:u}
      supportAt(x,y,site)
      for(const a of [p,n,u])if(!Number.isFinite(a.lengthSq()))throw new TypeError('Invalid climber surface')
      if(n.lengthSq()<1e-10)throw new RangeError('Degenerate climber surface normal')
      n.normalize()
      u.copy(side(u,n))
      if(u.lengthSq()<.5)throw new RangeError('Supply a tangent in supportAt.right')
    }else if(pole){
      const a=x/radius
      n.set(Math.sin(a),0,Math.cos(a));u.set(n.z,0,-n.x)
      p.copy(n).multiplyScalar(radius);p.y=y
    }else if(corner){
      if(x>0){p.set(0,y,-x);n.set(1,0,0);u.set(0,0,-1)}
      if(x===0)p.x=lift
    }else if(wall){
      if(y<0){p.set(x,0,-y+lift);n.set(0,1,0)}
      else if(y<=height){
        // Ease the lead out of the inside corner over one internode.
        p.y+=lift*Math.max(0,1-y/.11)
        if(y===height)p.y+=lift
      }else if(y<end){p.set(x,height,height-y);n.set(0,1,0)}
      else{
        p.set(x,height-(y-end),-depth);n.set(0,0,-1)
        if(y===end)p.y+=lift
      }
    }
    const surface=p.clone().addScaledVector(n,relief(x,y))
    p.copy(surface).addScaledVector(n,lift)
    return {p,n,u,v:v().crossVectors(n,u),surface}
  }
  const folds=wall?[0,height,end]:corner?[0]:[]
  const axis=corner?'x':'y'
  function cuts(a,b){
    const out=[]
    for(const z of folds){
      const t=(z-a[axis])/(b[axis]-a[axis])
      if(t>1e-6&&t<1-1e-6){
        const q=a.clone().lerp(b,t);q[axis]=z
        out.push({q,t})
      }
    }
    if(out.length>1&&out[0].t>out[1].t)out.reverse()
    if(pole){
      const count=Math.ceil(Math.abs(b.x-a.x)/Math.min(.56*radius,Math.sqrt(.014*radius)))
      if(count>128)throw new RangeError('Pole guide requires shorter steps')
      for(let j=1;j<count;j++)out.push({q:a.clone().lerp(b,j/count),t:j/count})
    }
    return out
  }
  // Leaf blades stay rigid at an edge. A convex corner needs only the
  // supporting half-space. The inside bend needs both ground and wall.
  function constrain(p,site,gap=.003){
    if(type==='plane'){
      p.z=Math.max(p.z,relief(p.x,p.y)+gap)
    }else{
      const d=site.n.dot(p)-site.n.dot(site.surface)
      if(d<gap)p.addScaledVector(site.n,gap-d)
      if(wall&&site.q.y<height*.5){
        p.z=Math.max(p.z,gap)
        p.y=Math.max(p.y,gap)
      }
    }
    return p
  }
  return {type,radius,height,depth,end,frame,cuts,constrain,room,inside,fits,wall,pole,corner}
}
