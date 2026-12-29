import {MathUtils} from 'three/webgpu'
import {finite,positive,unit} from './foliage.js'

// Positive distance runs from the open edge of the path through the verge
// towards the crop. All distances are local meters. Sample only at placement.
export function createMarginProfile({
  seed=713,width=2.8,edgeAt=x=>x,moisture=.43,disturbance=.56,
  moistureAt,disturbanceAt,coverAt
}={}){
  positive(width,'width')
  finite(seed,'seed')
  unit(moisture,'moisture')
  unit(disturbance,'disturbance')
  for(const [key,fn] of Object.entries({edgeAt,moistureAt,disturbanceAt,coverAt})){
    if(fn!=null&&typeof fn!=='function')throw new TypeError(key+' must be a function')
  }
  const ramp=(a,b,x)=>MathUtils.smoothstep(x,a,b)
  const sat=x=>MathUtils.clamp(x,0,1)
  const distance=(x,z)=>finite(edgeAt(x,z),'edgeAt result')
  const cover=(x,z)=>coverAt?sat(finite(coverAt(x,z),'coverAt result')):1
  const p=seed*.127
  function patch(x,z){
    return .5+.27*Math.sin(1.47*z+.93*x+p+.86*Math.sin(2.23*x-.73*z))
      +.15*Math.sin(3.21*x+1.79*z-p)+.08*Math.sin(6.11*z-4.29*x)
  }
  const dampAt=(x,z,g)=>moistureAt?unit(moistureAt(x,z),'moistureAt result'):
    sat(moisture+.19*Math.sin(.82*x-.51*z+p)+.12*(g-.5))
  const openAt=(x,z,g)=>disturbanceAt?unit(disturbanceAt(x,z),'disturbanceAt result'):
    sat(disturbance+.47*(g-.5)+.1*Math.sin(z*1.72-x*1.2))
  function composition(x,z,d){
    const g=patch(x,z),damp=dampAt(x,z,g),open=openAt(x,z,g)
    const sunlit=ramp(.04,.44,d)*(1-ramp(width-.09,width+.60,d))
    const annuals=sunlit*cover(x,z)*(.34+.66*open)*(1-ramp(.66,.96,damp))
    const ribbon=.5+.5*Math.sin(2.62*z+.62*x+1.7*Math.cos(x*3.13-z*.7+p))
    const poppy=annuals*(.035+.98*ramp(.36,.79,g))*ramp(.16,.76,open)
    const cornflower=annuals*(.065+.63*(1-g)**2)*(.55+.45*ramp(.12,.86,d/width))
    const chamomile=annuals*(.048+.34*ribbon**2)*(1-.67*ramp(.25,.87,d/width))
    return {poppy,cornflower,chamomile,damp,open,distance:d}
  }
  const sample=(x,z)=>composition(x,z,distance(x,z))
  function mixAt(x,z){
    const d=distance(x,z)
    return d<=.04||d>=width+.60?null:composition(x,z,d)
  }
  const grass={
    densityAt(x,z){
      const d=distance(x,z)
      if(d<=0||d>=width+.34)return 0
      const g=patch(x,z),damp=dampAt(x,z,g),open=openAt(x,z,g)
      return cover(x,z)*ramp(0,.27,d)*(1-ramp(width-.42,width+.34,d))
        *sat(.84+.51*damp-.57*open)
    },
    heightScaleAt(x,z){
      const g=patch(x,z)
      return (.19+.79*ramp(.04,.97,distance(x,z)))*(.65+.6*dampAt(x,z,g)+.18*g)
    }
  }
  const crop={
    densityAt(x,z){
      // The irregular boundary moves by at most 24.5 cm. Most stalks
      // need only a distance test, with no patch or mask on the path.
      const d=distance(x,z)
      if(d<=width-.545)return 0
      if(d>=width+.495)return cover(x,z)
      return cover(x,z)*ramp(width-.3,width+.25,d+(patch(x,z)-.5)*.49)
    }
  }
  const wildflowers={
    mixAt,
    densityAt(x,z){
      const w=mixAt(x,z)
      return w?sat(w.poppy+w.cornflower+w.chamomile):0
    },
    heightScaleAt:(x,z)=>.84+.29*dampAt(x,z,patch(x,z))
  }
  return {grass,crop,wildflowers,sample,width}
}
