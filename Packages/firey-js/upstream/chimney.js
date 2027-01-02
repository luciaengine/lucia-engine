import { Color, Group, Matrix4, Vector3 } from 'three'
import { clamp, number, random, smooth, TAU, vector, sortDescending } from './math.js'
import { makeCloud } from './particles.js'

// Domestic smoke without a visible fire. Any number of flues share one
// draw. A puff is a function of its age, so time can jump both ways and
// far chimneys cost the same as near ones: a few quads each.
export async function createChimneySmoke({
  renderer, flues, wind=[.8,0,.3], rise=1.15, life=13, puffs=30, density=1,
  tint=0xe6eaee, seed=1, sceneDepth, softDistance=.4
}={}) {
  if(!Array.isArray(flues)||!flues.length)throw new TypeError('flues requires at least one outlet')
  number(rise,'rise',.05,20);number(life,'life',1,120);number(density,'density',0,4);number(seed,'seed')
  if(!Number.isInteger(puffs)||puffs<4||puffs>200)throw new RangeError('Invalid puffs')
  const outlets=flues.map((f,i)=>{
    vector(f.position,3,'flue position')
    const rand=random(seed*7919+i*131)
    return {at:[...f.position],width:number(f.width??.3,'flue width',.01,20),strength:number(f.strength??1,'flue strength',0,4),
      shift:rand(),swing:rand()*TAU,odd:Array.from({length:puffs},()=>[rand(),rand(),rand()])}
  })
  const air=[0,0,0],colour=new Color(tint)
  let load=density,time=0
  setWind(wind)
  const object=new Group()
  object.name='FireyJS • chimney smoke'
  const cloud=await makeCloud({renderer,capacity:outlets.length*puffs,soot:true,sceneDepth,softDistance})
  object.add(cloud.mesh)
  const view=new Matrix4(),eye=new Vector3(),order=outlets.map((_,i)=>({i,d:0})),slots=Array.from({length:puffs},()=>({k:0,age:0}))

  function setWind(v){
    vector(v,3,'wind')
    air[0]=v[0];air[1]=v[1];air[2]=v[2]
  }
  function set({wind:v,density:d,tint:t}={}){
    if(v!=null)setWind(v)
    if(d!=null)load=number(d,'density',0,4)
    if(t!=null)colour.set(t)
  }
  /** Seconds since the start. Give the camera to draw the farthest plume first. */
  function update(seconds,camera){
    time=number(seconds,'time')
    if(camera&&outlets.length>1){
      object.updateWorldMatrix(true,false)
      view.copy(object.matrixWorld).invert()
      eye.setFromMatrixPosition(camera.matrixWorld).applyMatrix4(view)
      for(const o of order){
        const p=outlets[o.i].at
        o.d=(p[0]-eye.x)**2+(p[1]-eye.y)**2+(p[2]-eye.z)**2
      }
      sortDescending(order,'d')
    }
    const {r,g,b}=colour,slow=life*.42
    if(load>0)for(const {i} of order){
      const f=outlets[i]
      if(f.strength===0)continue
      for(let k=0;k<puffs;k++){
        const turn=time/life+f.shift+k/puffs
        slots[k].k=k;slots[k].age=turn-Math.floor(turn)
      }
      // Oldest first, so that fresh smoke at the flue covers thin smoke aloft.
      sortDescending(slots,'age')
      const gust=.8+.3*Math.sin(time*.31+f.swing)+.17*Math.sin(time*.83+f.swing*2.3)
      const w=Math.sqrt(f.width/.3)
      for(const {k,age} of slots){
        const [u,v,q]=f.odd[k],s=age*life
        // Warm gas leaves fast, mixes with the air and drifts with it.
        const up=rise*slow*(1-Math.exp(-s/slow))+.12*s+air[1]*s
        const along=gust*(s-2.2*(1-Math.exp(-s/2.2))),roam=.055*s
        const x=f.at[0]+air[0]*along+roam*Math.sin(u*40+s*.7)
        const y=f.at[1]+up+roam*.4*Math.sin(v*23+s*.9)
        const z=f.at[2]+air[2]*along+roam*Math.cos(q*31+s*.6)
        const size=(f.width*.8+(.13+.05*u)*s*w+.011*s*s*w)
        const alpha=load*f.strength*.42*smooth(0,.05,age)*(1-age)**1.7*(.75+.5*v)
        const lift=.86+.2*q
        cloud.put(x,y,z,x-air[0]*.12*size,y-.3*size,z-air[2]*.12*size,size,size*.9,
          clamp(r*lift),clamp(g*lift),clamp(b*lift),alpha,.35+.5*age,u*7+i*.37)
      }
    }
    cloud.commit()
  }
  function dispose(){object.removeFromParent();cloud.dispose()}
  update(0)
  return {object,set,update,dispose,get time(){return time}}
}
