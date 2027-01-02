import {Color,DirectionalLight,Group,HemisphereLight} from 'three/webgpu'
import {Fn,texture,uniform,vec2} from 'three/tsl'

// Two settings the trees were judged in. Any other light works as well.
export const lights={
  day:{turn:205,rise:42,sun:[1,.93,.82],power:5.2,sky:[.74,.85,1.05],ground:[.16,.19,.08],fill:1.5,back:[.36,.55,.86],exposure:1.25},
  evening:{turn:112,rise:11,sun:[1,.62,.32],power:4.6,sky:[.62,.68,.95],ground:[.17,.13,.09],fill:3.9,back:[.66,.52,.44],exposure:1.4}
}

// Nine taps in a fixed pattern. The filter of Three.js turns its samples from
// pixel to pixel, which shows as a grid of dots in wide, soft shadows.
const pattern=[[0,0,4],[1,0,2],[-1,0,2],[0,1,2],[0,-1,2],[1,1,1],[-1,1,1],[1,-1,1],[-1,-1,1]]
// Taps further apart than one texel show as fine lines next to small leaves.
// The dense pattern closes the gaps: 25 taps with binomial weights, one apart.
const dense=[1,4,6,4,1].flatMap((v,j)=>[1,4,6,4,1].map((w,i)=>[i-2,j-2,v*w/16]))
function evenShadow(shadow,pattern,sum){
  const step=uniform(vec2()).onRenderUpdate(()=>step.value.set(shadow.radius/shadow.mapSize.x,shadow.radius/shadow.mapSize.y))
  return Fn(({depthTexture,shadowCoord})=>pattern.map(([x,y,w])=>texture(depthTexture,shadowCoord.xy.add(step.mul(vec2(x,y)))).compare(shadowCoord.z).mul(w/sum)).reduce((a,b)=>a.add(b)))
}

/** Sun, sky and a background colour. `towards` points to another place of the sun. `fine` takes more samples, for shadows of leaves seen from close by. Move `sun.target` to where shadows are needed. */
export function treeLight(name='day',{reach=60,shadow=2048,towards=null,fine=false}={}){
  const l=lights[name]
  if(!l)throw new RangeError('Unknown light '+name)
  const group=new Group(),a=l.turn*Math.PI/180,b=l.rise*Math.PI/180,far=Math.max(120,reach*3)
  const sun=new DirectionalLight(new Color(...l.sun),l.power),sky=new HemisphereLight(new Color(...l.sky),new Color(...l.ground),l.fill)
  const from=towards?towards.map(v=>v*far/Math.hypot(...towards)):[Math.sin(a)*Math.cos(b)*far,Math.sin(b)*far,-Math.cos(a)*Math.cos(b)*far]
  sun.position.set(...from);sun.castShadow=true;sun.shadow.mapSize.set(shadow,shadow)
  Object.assign(sun.shadow.camera,{left:-reach,right:reach,top:reach,bottom:-reach,near:1,far:far*2})
  sun.shadow.bias=-.0004;sun.shadow.normalBias=.05;sun.shadow.radius=fine?1:1.4;sun.shadow.filterNode=fine?evenShadow(sun.shadow,dense,16):evenShadow(sun.shadow,pattern,16)
  group.add(sun,sun.target,sky)
  return {group,sun,sky,background:new Color(...l.back),exposure:l.exposure,
    /** Keep the shadows around a place, for instance ahead of the camera. */
    follow(x,y,z){sun.target.position.set(x,y,z);sun.position.set(x+from[0],y+from[1],z+from[2]);group.updateMatrixWorld(true)}}
}
