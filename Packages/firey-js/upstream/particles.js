import {
  AdditiveBlending, NormalBlending, Mesh, InstancedBufferGeometry, InstancedBufferAttribute,
  Float32BufferAttribute, DynamicDrawUsage, Sphere, Vector3, Vector4
} from 'three'
import { gust, random, TAU, smooth, windHistory } from './math.js'
import { jetSupply, splitAt, splitPeriod } from './combustion.js'
import { makeMaterial } from './shader.js'
import { acquireFlow } from './field.js'

const sparkCore = [10,4,.86]

const glVertex = soft => `
  attribute vec4 fyOrigin, fyTail, fyColor, fyShape;
  void main() {
    vec4 start = modelViewMatrix * vec4(fyOrigin.xyz,1.);
    vec4 end = modelViewMatrix * vec4(fyTail.xyz,1.);
    vec2 delta = start.xy - end.xy;
    float len = length(delta);
    vec2 axis = (delta + vec2(0.,0.0000001)) / max(0.0000001,length(delta + vec2(0.,0.0000001)));
    vec2 side = vec2(axis.y,-axis.x);
    float unit = length(modelViewMatrix[0].xyz);
    vec4 mid=mix(start,end,0.5);
    float pixel=fyInfo.z*abs((projectionMatrix*mid).w/projectionMatrix[1].y);
    float width=max(pixel,fyOrigin.w*unit);
    vec2 offset=side*position.x*width+axis*position.y*(len*0.5+max(pixel,fyTail.w*unit));
    ${soft?'vEyeZ=-mid.z;':''}
    gl_Position=projectionMatrix*(mid+vec4(offset,0.,0.));
    vLocal=vec4(position.xy,fyShape.xy);
    vDetail=vec4(fyColor.rgb,fyColor.a*fyOrigin.w*unit/max(width,.0000001));
  }`
function nodeVertex({ attribute, vec2, vec4, modelViewMatrix, cameraProjectionMatrix, positionGeometry: v },u) {
  const org = attribute('fyOrigin','vec4'), tail = attribute('fyTail','vec4')
  const shape = attribute('fyShape','vec4'), color = attribute('fyColor','vec4')
  const start = modelViewMatrix.mul(vec4(org.xyz,1))
  const end = modelViewMatrix.mul(vec4(tail.xyz,1))
  const delta = start.xy.sub(end.xy)
  const dir = delta.add(vec2(0,.0000001))
  const axis = dir.div(dir.length().max(.0000001))
  const side = vec2(axis.y,axis.x.negate())
  const unit = modelViewMatrix.element(0).xyz.length()
  const mid=start.add(end).mul(.5)
  const pixel=u.fyInfo.z.mul(cameraProjectionMatrix.mul(mid).w.div(cameraProjectionMatrix.element(1).y).abs())
  const width=org.w.mul(unit).max(pixel)
  const offset=side.mul(v.x.mul(width)).add(axis.mul(v.y.mul(delta.length().mul(.5).add(tail.w.mul(unit).max(pixel)))))
  return { point:vec4(v.xy,shape.xy), detail:vec4(color.rgb,color.a.mul(org.w).mul(unit).div(width.max(.0000001))),
    clip:cameraProjectionMatrix.mul(mid.add(vec4(offset,0,0))),viewDepth:mid.z.negate() }
}

const streak = `
  // A finite exposure through the head and the cooling wake. A
  // quadratic taper keeps slow sparks from looking like orange coins.
  float y=localPos.y;
  float x=localPos.x;
  float fade=(1.0-smoothstep(.72,.993,y))*smoothstep(-.98,.37,y);
  float r=x*x+(y-.53)*(y-.53)*.39;
  float head=exp(-r*11.87);
  float wake=exp(-x*x*(23.0-10.0*y))*fade;
  float mask=max(0.0,1.0-dot(localPos.xy,localPos.xy));
  float opacity=(head*.76+wake*.65+mask*mask*.039)*detail.w*(1.0-smoothstep(.79,.998,y));
  if (fyInfo.y == 1.0) { return vec4(localPos.z,1.0-localPos.z,0.0,mask); }
  return vec4(detail.rgb*vec3(.82+.39*head,.68+.58*head,.56+.73*head),opacity);
`
const smoke = softContact => `
  vec2 p = localPos.xy;
  float age = localPos.z;
  float phase = localPos.w;
  vec3 q = vec3(p.x*0.23+phase, p.y*0.23-age*0.33, phase*0.4+age*0.19);
  if(phase<0.0){q=vec3(.143*p.x+phase,age*2.76+p.y*.047,phase*.4+age*.63);}
  vec4 eddy = fieldAt(q,0.0)-vec4(0.5);
  vec4 fold = fieldAt(q*2.9 + eddy.yzx*0.23,0.0)-vec4(0.5);
  float distanceToRim = 1.0-length(p + eddy.xy*0.23);
  float soft = smoothstep(0.04,0.92,distanceToRim) * (1.0-smoothstep(0.78,1.0,length(p)));
  float billow = smoothstep(-.22,.213,eddy.z+fold.w*.61+soft*.121);
  // A soft light-facing shoulder rolls over the darker, denser lobe.
  float shoulder=dot(p,vec2(-.56,.81));
  float litSide = .42*shoulder+eddy.x*.86+fold.z*.43-.17*soft;
  float light = clamp(.89+litSide-billow*.27,.17,1.54);
  vec3 color = detail.rgb*light + vec3(.034,.041,.067)*max(.0,litSide);
  if(fyInfo.w>0.0){
    // A lower shoulder catches the fire. Upper edges see the sky.
    float scatter=exp(-age*5.7)*max(.0,.84-.61*p.y+eddy.w*.58+fold.x*.27);
    color=color+vec3(1.48,.46,.094)*scatter*fyInfo.w;
    billow=billow*(.93+.49*fold.x+.47*eddy.w);
  }
  if (fyInfo.y == 1.0) { color = vec3(age,1.0-age,0.0); }
  if(phase<0.0){
    // Cool smoke follows a connected filament before breaking into eddies.
    float lateral=p.x+eddy.y*(.15+.46*age);
    float thread=exp(-lateral*lateral*4.5-2.85*p.y*p.y)*(1.0-smoothstep(.74,1.0,abs(p.y)));
    soft=mix(thread,soft,smoothstep(.32,.89,age));
    billow=mix(.85+fold.w*.44,billow,age);
  }
  if(phase>=0.0 && fyInfo.x>0.0){
    float strand=p.x+eddy.y*.76+fold.x*.22;
    soft=soft*mix(1.0,.19+1.47*exp(-strand*strand*8.0),fyInfo.x*(1.0-smoothstep(.04,.31,age)));
  }
  float opacity=1.0-exp(-detail.w*soft*billow*1.17);
  ${softContact?`
  float opaque=fySoft.x/(1.0-fyDepth.x*(1.0-fySoft.x/fySoft.y));
  if(fySoft.z>.5){opaque=mix(fySoft.x,fySoft.y,fyDepth.x);}
  opacity=opacity*smoothstep(.0,fySoft.w,opaque-fyDepth.y);`:''}
  return vec4(color,opacity);
`

// A fixed-size set of camera-facing streaks or billows. Contents are
// streamed into the active prefix, leaving no dead triangles after a burst.
export async function makeCloud({ renderer, capacity, soot = false, sceneDepth, softDistance }) {
  const g = new InstancedBufferGeometry()
  g.setIndex([0,1,2,0,2,3])
  g.setAttribute('position',new Float32BufferAttribute([-1,-1,0, 1,-1,0, 1,1,0, -1,1,0],3))
  for (const key of ['fyOrigin','fyTail','fyColor','fyShape']) {
    g.setAttribute(key,new InstancedBufferAttribute(new Float32Array(capacity*4),4).setUsage(DynamicDrawUsage))
  }
  g.instanceCount = 0
  g.boundingSphere = new Sphere(new Vector3(),1)
  const {fyOrigin,fyTail,fyColor,fyShape} = g.attributes
  const flow = soot ? acquireFlow() : null
  const fyInfo = new Vector4()
  const soft=soot&&sceneDepth&&softDistance>0
  const fySoft=soft?new Vector4():null
  let material
  try {
    material = await makeMaterial({
      renderer, name:soft?'fySoftSmoke':soot?'fySmoke':'fyStreak',
      uniforms:soft?{fyInfo,fySoft}:{fyInfo}, field:flow?.map, sceneDepth:soft?sceneDepth:null,
      body:soot?smoke(soft):streak, glVertex:glVertex(soft), nodeVertex,
      options:{blending:soot?NormalBlending:AdditiveBlending}
    })
  } catch (e) { flow?.release(); g.dispose(); throw e }
  const mesh = new Mesh(g,material)
  mesh.name = soot?'FireyJS • smoke':'FireyJS • sparks'
  mesh.renderOrder = soot ? 4 : 6
  // A skirt of entrained dust can cut straight through the slope.
  // Fade by actual clearance in eye space as each billboard meets it.
  if(soft)mesh.onBeforeRender=(renderer,scene,eye)=>{
    fySoft.set(eye.near,eye.far,eye.isOrthographicCamera?1:0,softDistance*mesh.matrixWorld.getMaxScaleOnAxis())
  }
  // A streak thinner than a pixel still covers a complete scanline.
  // Widen its support in the vertex shader and conserve its energy.
  if(!soot)mesh.onBeforeRender=host=>{
    fyInfo.z=4.2/Math.max(1,host.getRenderTarget()?.height??host.domElement.height)
  }
  let count = 0, bound = 0
  function put(x,y,z, x2,y2,z2, width,height, r,g,b,alpha, age,phase) {
    if (count >= capacity || alpha < .0005) return
    fyOrigin.setXYZW(count,x,y,z,width)
    fyTail.setXYZW(count,x2,y2,z2,height)
    fyColor.setXYZW(count,r,g,b,alpha)
    fyShape.setXYZW(count,age,phase,0,0)
    bound = Math.max(bound,Math.abs(x),Math.abs(y),Math.abs(z),Math.abs(x2),Math.abs(y2),Math.abs(z2),width,height)
    count++
  }
  function commit(debug = 0,filaments=0,light=0) {
    fyInfo.w=light
    fyInfo.x=filaments
    fyInfo.y = debug === 6 ? 1 : 0
    mesh.visible = count > 0 && (debug === 0 || debug === 6)
    if (mesh.visible) {
      fyOrigin.needsUpdate = fyTail.needsUpdate = fyColor.needsUpdate = fyShape.needsUpdate = true
      g.boundingSphere.radius = bound * 3.5
    }
    g.instanceCount = count
    count = bound = 0
  }
  function dispose() {
    mesh.removeFromParent()
    material.dispose()
    g.dispose()
    flow?.release()
  }
  return {mesh,put,commit,dispose,capacity}
}

export async function createParticles({renderer, seed, profile, tier, preset,sparkPattern}) {
  const kind = profile.kind
  const scale=kind==='spark'&&sparkPattern==='scale'
  const electrode=kind==='spark'&&sparkPattern==='electrode'
  const stove=preset==='stove'
  const ballistic = kind === 'arc' || kind === 'spark'
  const wild = preset === 'forest' || preset === 'city'
  const n = Math.ceil(profile.sparks * tier.particles*(scale?1.86:electrode?.286:1))
  const m = profile.smoke || kind === 'wick' ? Math.ceil((wild?140:32) * tier.particles) : 0
  const coals=(kind==='wood'&&!wild)||kind==='ember'
  const extra=kind==='wick'&&preset!=='lighter'?Math.ceil(52*Math.sqrt(tier.particles)):coals?Math.ceil(29*tier.particles):0
  const sparks = n ? await makeCloud({renderer,capacity:n}) : null
  let vapor
  try { vapor = m ? await makeCloud({renderer,capacity:m+extra,soot:true}) : null }
  catch(e) { sparks?.dispose(); throw e }
  const rand = random(seed*7+319)
  const samples = Float32Array.from({ length: (m+n)*8 }, rand)
  const air=windHistory(true)
  const groups=coals?Array.from({length:4},()=>({})):null
  // The firebox admits air through the grate and collects it under
  // the flue. Let smoke converge on that outlet and disappear inside
  // the box, including when a hot bed is quenched.
  function flue(p,age,angle,alpha,color,phase){
    if(age<=0||age>=1)return
    const h=p.height
    const draw=smooth(.41,.967,age)
    const span=h*(.107+.181*age)*(1-.798*draw)
    const radius=.116*(1-draw)
    const x=p.x+p.width*Math.sin(angle)*radius
    const y=p.y+h*(.098+age*.723)
    const z=p.z+p.depth*(Math.cos(angle)*radius*.67-draw*.146)
    const fade=(1-smooth(.61,.969,age))*smooth(0,.15,age)
    vapor.put(x,y,z,x,y,z,span,span,color,color*.979,color*1.04,alpha*fade,age,phase)
  }
  function inside(x,y,z){
    if(!stove)return 1
    return (1-smooth(.636,.896,y))*(1-smooth(.337,.557,Math.abs(x)))*
      (1-smooth(.213,.368,Math.abs(z)))
  }
  function chips(t,ports,state,since,relit,cutPower){
    const {windX,windZ,power,palette,ash}=state
    const slot=Math.floor(t/splitPeriod)
    const cold=kind==='ember'
    const tint=palette.core
    const natural=palette.light===0xff8935
    let recent=null
    for(let k=0;k<4;k++){
      const index=slot-k
      const group=splitAt(seed,index,preset,groups[index&3])
      const age=t-group.time
      if(age<0||!group.strength)continue
      // A knot that has already split keeps its launch speed when the
      // burner is cut. No new fractures originate while the source is off.
      const current=state.lit&&age<=relit
      if(!current&&age<since)continue
      const launch=current?power:cutPower
      if(launch<=0)continue
      if(current)recent??=group
      const p=ports[Math.abs(index)%ports.length]
      const strength=group.strength*launch*p.gain
      const count=Math.ceil((.62+strength*(cold?5:12))*ash*tier.particles)
      const H=p.height,W=p.width
      for(let j=0;j<count;j++){
        const start=8*((j*7+Math.abs(index)*13)%(m+n))
        const size=samples[start],speed=samples[start+1],orbit=samples[start+2]*TAU
        const lag=j===0?0:samples[start+3]**2*.078
        const a=age-lag
        const life=(cold?.24:.42)+speed*(cold?.86:1.55)
        if(a<=0||a>=life)continue
        const s=a/life
        const drift=1-Math.exp(-a*6.6)
        const swirl=group.swirl+orbit+a*4.77
        const shoot=(.12+.27*strength)*drift*(.35+size*.81)
        const u=(.09+.22*strength)*drift+(.36+speed*.79)*a*(1-.18*s)
        const h=launch**.35*u*(cold?.57:1)
        const driftScale=gust(t,a,seed*.017),driftWind=air.over(a)
        const range=(.02+.039*speed)*a
        const x=p.x+(group.x+Math.cos(orbit)*shoot+Math.cos(swirl)*range)*W+(driftWind.x*driftScale+p.tiltX)*h*H
        const z=p.z+(group.z+Math.sin(orbit)*shoot+Math.sin(swirl)*range)*p.depth+(driftWind.z*driftScale+p.tiltZ)*h*H
        const y=p.y+(group.y+h)*H
        const drag=(1-drift)*shoot*.076
        const tx=x-(Math.cos(orbit)*drag-.052*Math.sin(swirl)*range)*W-windX*.009*H
        const tz=z-(Math.sin(orbit)*drag+.052*Math.cos(swirl)*range)*p.depth-windZ*.009*H
        const ty=y-(.0033+.0083*speed+.021*(1-drift))*H
        const w=(.00134+.00277*size*size)*(1-.59*s)*H
        const hot=(1-s)**2
        const flicker=.86+.14*Math.sin(a*21+orbit)
        const alpha=smooth(0,.014,a)*(1-smooth(.25,1,s))*flicker*(.31+.65*strength)*(current?1:1-smooth(.22,.96,since))
        sparks.put(x,y,z,tx,ty,tz,w,w,tint[0],tint[1]*(natural?.093+.577*hot:.86),tint[2]*(natural?.28*hot:.86),alpha*inside((x-p.x)/W,group.y+h,(z-p.z)/p.depth),s,orbit)
      }
    }
    state.fracture=recent
  }
  // Evaluate the path from the emission time. This also gives the same
  // fine curl after a time jump, without accumulating a particle history.
  function coolingSmoke(t,ports,state,elapsed,source){
    const wick=kind==='wick'
    const life=wick?1.13:1.41
    const duration=wick?1.34:1.07
    const phase=seed*.237+t*(wick?2.54:1.58)
    if(wick){
      const p=ports[0],H=p.height,head=Math.min(1,elapsed/life)
      const wax=preset==='candle',glass=preset==='lamp'
      const x0=p.x-(wax?.061:0)*H,y0=p.y+(wax?.232:.054)*H
      const lift=glass?1.76:2.86
      let x=x0,y=y0,z=p.z
      for(let j=1;j<=extra;j++){
        const s=head*j/extra,age=s*life,emitted=elapsed-age
        const {x:windX,z:windZ}=air.over(age)
        const rise=s*lift*(1.16-.16*s)
        const swirl=phase-rise*4.77
        const amplitude=s*(glass?.18:.61)
        const u=x0+H*(windX*rise*(glass?.4:1.76)+amplitude*(.59*Math.sin(swirl)+.29*Math.sin(1.72*swirl+rise*.83)))
        const v=y0+H*(rise+amplitude*(.44*Math.cos(swirl*.78)+.113*Math.cos(1.63*swirl)))
        const w=p.z+H*(windZ*rise+amplitude*.53*Math.cos(swirl*1.29))
        const width=H*(.031+.072*s+.258*s*s)*(.94+.28*Math.sin(swirl*1.33))
        const len=Math.hypot(u-x,v-y,w-z),span=Math.max(width,.97*len)
        const alpha=source*smooth(0,.086,emitted)*(1-smooth(.39,duration,emitted))*
          smooth(0,.054,s)*(1-smooth(.3,1,s))*(.36+.19*Math.cos(swirl*1.18))*
          len/(span+len*.5)
        vapor.put(u,v,w,x,y,z,width,span,.392,.414,.467,alpha*.84,s,-1.7)
        x=u;y=v;z=w
      }
      return
    }
    for(let i=0;i<extra;i++){
      const p=ports[i%ports.length],k=(i%(n+m))*8
      const age=(elapsed-duration*(i+samples[k])/extra)/life
      if(age<=0||age>=1)continue
      const a=samples[k+1]*TAU,swirl=a+age*3.1+.36*phase
      if(stove){
        flue(p,age,swirl,source*.177/tier.particles,.149,a)
        continue
      }
      const rise=age*(1.08+samples[k+2]*.94)
      const W=p.width,H=p.height
      const {x:windX,z:windZ}=air.over(age*life)
      const x=p.x+W*(.203*Math.cos(a)+.21*age*Math.cos(swirl))+H*windX*rise*1.61
      const y=p.y+H*(.046+rise)
      const z=p.z+p.depth*(.19*Math.sin(a)+.23*age*Math.sin(swirl))+H*windZ*rise*1.64
      const width=H*(.093+.49*age)*(.81+samples[k+3]*.72)
      const opacity=source*smooth(0,.112,age)*(1-smooth(.18,1,age))*(1-smooth(1.26,2.1,elapsed))
      const warm=.063*(1-smooth(.0,.48,age))
      vapor.put(x,y,z,x,y,z,width,width*1.24,.134+warm,.131+.39*warm,.145,
        opacity*(kind==='ember'?.16:.33)/tier.particles,age,a)
    }
  }
  function update(t, ports, state, debug, burst, since, relit, cutPower) {
    const { windX,windZ,power,palette,ash,soot } = state
    air.begin(state.instantWind?0:t,windX,windZ)
    const clock = t*profile.speed
    const end = ports.length ? n+m : 0
    state.fracture=null
    if(end&&coals&&n&&(power>0||since<.96))chips(t,ports,state,since,relit,cutPower)
    if(end&&extra&&since>0&&since<2.1&&cutPower>0){
      const residual=state.lit?1-smooth(0,.42,relit):1
      coolingSmoke(t,ports,state,since,cutPower*residual)
    }
    for (let i=0; i<end; i++) {
      const k = i*8
      const p = ports[i%ports.length]
      if (p.gain <= 0) continue
      const a=samples[k], b=samples[k+1], c=samples[k+2], d=samples[k+3], e=samples[k+4]
      const theta = a*TAU
      const dx = Math.cos(theta), dz = Math.sin(theta)
      const H = p.height, W = p.width
      if (i<n) {
        const life = ballistic ? .42+c*.55 : kind==='jet'?.47+c*.677:.86+c*1.55
        const localTime = clock/life + b
        let cycle = Math.floor(localTime)
        let age = localTime-cycle
        const erupt = burst >= 0 && burst < life && (ballistic || d<.52)
        if (erupt) { age = burst / life; cycle = 0 }
        if (kind === 'spark' && !erupt) continue
        if (!erupt&&age*life>relit*profile.speed) continue
        const feed=state.supply==null?power:state.supply*jetSupply(preset,t-age*life/profile.speed)
        const strength=kind==='spark'?state.burstStrength:1
        if (ash<=0 || (erupt?d>ash*p.gain*strength||power<=0:d>ash*feed*p.gain)) continue
        if(coals&&!erupt){
          const duty=kind==='ember'?.083:.164
          if(samples[k+7]>duty*(.88+.42*Math.cos(cycle*12.31+i)))continue
        }
        const pulse = .38+.62*Math.pow(.5+.5*Math.sin(clock*8.6+theta*7.0),2)
        const alpha = smooth(0,.06,age) * (1-smooth(.5,1,age)) * (erupt?strength:feed)*(scale?Math.exp(-burst*5.7):1)
        const shift = Math.sin(cycle*1.6+e*TAU)*.08
        let x,y,z,tx,ty,tz,w
        if(kind==='arc'){
          // Metre-scale ejecta in a small port. Reconstruct the short
          // exposure at the same age as the head, including gravity.
          const seconds=age*life/profile.speed
          const v=.12+.83*e, lift=.183+1.059*samples[k+6]
          const drag=(1-Math.exp(-seconds*4.28))/4.28
          const then=Math.max(.0,seconds-.0067-.0121*d)
          const earlier=(1-Math.exp(-then*4.28))/4.28
          if(samples[k+7]>.58+.246*Math.sin(cycle*2.7+i))continue
          x=dx*v*drag/H;z=dz*v*drag/H
          y=.061+(lift*seconds-4.905*seconds*seconds)/H
          if(y<.0)continue
          tx=dx*v*earlier/H;tz=dz*v*earlier/H
          ty=.061+(lift*then-4.905*then*then)/H
          w=.004+.0056*d
        }else if(scale){
          // A hammer shears off a thin, low spray of oxide. Fast pieces
          // fall past the anvil, the slower ones can glance off its face.
          const stamp=state.burstAt
          const az=theta+stamp*(2.37+.316*i)
          const speed=(.38+e*1.77)*(.493+.69*strength)
          const vx=Math.cos(az)*speed,vz=Math.sin(az)*speed
          const vy=(.184+samples[k+6]*.924)*strength
          const u=age*life, h0=-.034
          const contact=(vy+Math.sqrt(vy*vy-19.62*h0))/9.81
          const lateral=.011+.014*d
          const edge=Math.abs(Math.sin(az)*lateral+vz*contact)
          const bounce=u>contact&&edge>.042&&edge<.096&&Math.abs(vx*contact)<.191
          const since=bounce?u-contact:u
          const rise=bounce?(9.81*contact-vy)*.34:vy
          const height=(bounce?h0:0)+since*(rise-4.905*since)
          if(height<-.26||(bounce&&height<h0))continue
          const travel=(bounce?contact+.46*since:u)
          const shutter=Math.min(since,.0064+samples[k+7]*.0127)
          x=(Math.cos(az)*lateral+vx*travel)/H
          z=(Math.sin(az)*lateral+vz*travel)/H
          y=height/H
          tx=x-vx*shutter*(bounce?.46:1)/H
          tz=z-vz*shutter*(bounce?.46:1)/H
          ty=y-shutter*(rise-9.81*since+4.905*shutter)/H
          w=(.00049+.00103*d)/H
        }else if(electrode){
          // Tiny incandescent fragments leave one of the two tips.
          // Their tails end on the same trajectory, never in mid-gap.
          const side=i%2?1:-1
          const az=theta+state.burstAt*.751
          const u=burst-.019*samples[k+7]**2
          if(u<0)continue
          const vx=Math.cos(az)*(.041+.097*b)-side*.046
          const vz=Math.sin(az)*(.087+.115*c)
          const vy=-.16+.771*samples[k+6]
          const stamp=Math.max(0,u-(.0041+.0068*d))
          x=side*.1135+vx*u/H;z=vz*u/H
          y=u*(vy-4.905*u)/H
          if(y<-.307)continue
          tx=side*.1135+vx*stamp/H;tz=vz*stamp/H
          ty=stamp*(vy-4.905*stamp)/H
          w=(.000061+.000097*d)/H
        }else if (ballistic) {
          const velocity = (.45+e*1.6) * (kind==='spark'?1.9:3.3)
          const u = age*life
          const rx = dx*velocity, rz = dz*velocity, ry = (.37+samples[k+6]*1.65)*velocity
          x=rx*u; y=ry*u - u*u*6.6; z=rz*u
          if (y < -.012) continue
          const shutter=Math.min(u,.016+samples[k+7]*.026)
          tx=x-rx*shutter;ty=y-(ry-u*13.2)*shutter;tz=z-rz*shutter
          w=kind==='spark'?.00192+d*.00354:.0047+d*.0078
        } else {
          const magic = kind === 'magic'
          const jet = kind === 'jet'
          const along=air.over(age*life/profile.speed)
          const wind=along.x+p.tiltX,cross=along.z+p.tiltZ
          const orbit = theta+age*(magic?9:2.4)+shift
          const r = (.07 + e*.29) * (jet?.055+age*.736:magic?1.1:.7+age*.64)
          const lift = (.065+age*(.73+samples[k+5]*1.5)) * (jet?.58:kind==='ember'?.51:1)
          x=wind*lift+Math.cos(orbit)*r+shift*age-(jet?.153*age*age:0)
          z=cross*lift + Math.sin(orbit)*r + Math.sin(age*12+a*37)*(jet?.031*age:.048)
          y=lift
          tx=x + Math.sin(orbit)*r*.041-wind*.018
          tz=z - Math.cos(orbit)*r*.041-cross*.018
          ty=y-(.005+samples[k+6]*.031) * (magic?.46:jet?1.86:coals?.44:1)
          if(jet){tx+=.004+age*(.008-.038*Math.cos(orbit));tz-=.019*age*Math.sin(orbit)}
          w=(.0022+.0054*e*e)*(1-age*.48)
        }
        const visible=inside(x*H/W,y,z*H/p.depth)*(electrode?1-smooth(.044,.144,burst):1)
        if(visible<.001)continue
        const color = ballistic ? sparkCore : palette.core
        const hot = (1-age) * pulse*(scale?Math.exp(-burst*6.37):1)
        const blue = color[2]>color[0]
        if(kind==='jet')w*=.307
        if(kind==='magic')w*=.696
        if(coals)w*=.591
        sparks.put(p.x+x*H,p.y+y*H,p.z+z*H,p.x+tx*H,p.y+ty*H,p.z+tz*H,
          w*H,w*H,color[0]*(blue?.79:1.65),color[1]*(blue?.76:.083+.85*hot),
          color[2]*(blue?.54+.75*hot:.025+.53*hot),alpha*p.gain*visible,age,a)
      } else {
        const puff=clock/(2.4+2.7*c)+b
        const epoch=Math.floor(puff),age=puff-epoch
        const travel=age*(2.4+2.7*c)/profile.speed
        const draft=air.over(travel)
        const carry=cutPower*(1-smooth(travel,travel+.4,since))*(1-smooth(.92,2.1,since))
        const sent=state.supply==null?power:state.supply*jetSupply(preset,t-travel-.218)
        // A parcel cannot predate ignition. The first fuel produces
        // narrow filaments which unravel on their own travel clock.
        const born=relit-travel
        const fresh=sent*(coals?smooth(.045,.34,born):smooth(travel*.63,travel*.63+.25,relit))
        const thread=coals?(1-smooth(.16,.88,born))*(1-smooth(.18,.57,age)):0
        const amount=soot*p.gain*Math.max(carry,fresh)
        if (amount <= .001) continue
        const near = kind==='wick'||kind==='arc'
        const sideways=preset==='dragon'
        const height = H*(sideways?.71:near?(kind==='arc'?6:2.5):(wild?4.7:2.6))
        const rise = age*height
        // Parcels expand while turning. A new eddy gets a different
        // direction each time this particle slot is reused.
        const turn=theta+epoch*2.39996+age*(1.91+e*2.57)
        if(stove){
          flue(p,age,turn,amount*.379/tier.particles,.094,a*10+epoch)
          continue
        }
        const r=(near?.057:coals?.112:.19)*(W+rise)
        const drift=coals||kind==='wick'?gust(t,travel,seed*.017):1
        const x=sideways?p.x-.056*H-.43*age*rise+dx*W*.092:
          p.x+Math.cos(turn)*r+(draft.x*drift+p.tiltX)*rise*1.52+Math.sin(age*5.7+t*.7)*rise*.11
        const z=p.z+Math.sin(turn)*r+(draft.z*drift+p.tiltZ)*rise*1.35
        const motion=state.travel
        const lag=motion?motion.x*(Math.min(motion.until,motion.elapsed)-Math.max(0,Math.min(motion.until,motion.elapsed-travel))):0
        const y = p.y + (near?.1:kind==='ember'?.07:.32)*H + rise
        const width=(sideways?.08+age*.224:.25+age*.56)*H*(.74+e*.68)*(kind==='arc'?1.39:near?.65:wild?1.75:1)
        const warm = Math.exp(-age*8.46)*power*(coals?.46*state.radiance:1)
        const shade = near?.35:wild?.058:coals?.081:.14
        const roll=.86+.28*Math.sin((t-travel)*2.12+turn*.28)
        const alpha = smooth(0,coals?.139:.18,age)*(1-smooth(.32,1,age))*amount*(wild?.91:coals?.71*roll:.64)/tier.particles
        // Align the long axis with the rising parcel, including crosswind.
        const span=thread*width*.33
        const leanX=span*(draft.x*drift+p.tiltX)*1.52
        const leanZ=span*(draft.z*drift+p.tiltZ)*1.35
        vapor.put(x-lag+leanX,y+span,z+leanZ,x-lag-leanX,y-span,z-leanZ,width*(1-.69*thread),width*(1.12+d*.44+.38*thread),
          shade+warm*.54,shade*1.06+warm*.14,shade*1.17+warm*.031,alpha,age,a*10+.618*(epoch%91+91))
      }
    }
    sparks?.commit(debug)
    vapor?.commit(debug,coals?1-smooth(.61,1.9,relit):0,state.underlight?power*state.radiance:0)
  }
  return { sparks,vapor,update,dispose() { sparks?.dispose(); vapor?.dispose() } }
}
