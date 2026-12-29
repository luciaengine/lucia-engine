import {BufferAttribute,Matrix4,Vector3} from 'three'
import {clamp,smooth} from './frame.js'
import {makeSkinGroup} from './skin.js'

const {atan2,acos,hypot,sin,cos,min,max}=Math
const n=10
// Independent progress on the two image axes at offsets 0,4,6,8,10,12.
const advance=[0,.093,.209,.419,.767,1]
const fall=[0,.119,.239,.477,.773,1]
// Lucastphotography, Great Blue Heron, frames 282–294 at 30 Hz.
// Frame offset, tail-to-shoulder pitch, bill pitch, then the tangents
// of ten fitted arc intervals, in milliradians. The second bend is
// nearer the shoulder on this skeleton, leaving room below the bill.
const strike=[
  [0,-369,-910,-289,109,718,1291,1576,1471,992,327,-193,-474],
  [4,-719,-953,-205,197,802,1365,1580,1413,908,252,-253,-527],
  [6,-846,-948,-380,-17,599,1232,1594,1532,1073,416,-103,-384],
  [8,-952,-1042,-402,-126,453,1114,1510,1372,807,93,-421,-679],
  [10,-1021,-1098,-586,-353,146,807,1317,1284,713,-44,-556,-791],
  [12,-1074,-1275,-715,-534,-158,465,978,995,446,-237,-647,-818],
]

// Fixed bind stations in the neck part's own coordinates. Closest-point
// weights keep the underside of an oblique section with its vertebra.
function line(model){
  const root=model.parts.find(p=>p.part==='neck').pivot
  const head=new Vector3(...model.anchors.head).sub(root)
  const bend=model.anchors.tuckedHead?-.063*head.length():0
  const points=[]
  for(let i=0;i<=n;i++){
    const u=i/n
    points.push(new Vector3(u*head.x+2*bend*sin(2*Math.PI*u)*sin(Math.PI*u),head.y*u,0))
  }
  return points
}

// The common standing, walking and flight poses continue to use rigid
// instancing. Allocate the cervical palette only on the first strike.
export function waderSkin(parent,model,capacity,level){
  const row=level.rows.find(p=>p.part==='neck')
  if(!row)return null
  let group,geo
  const proxy={}
  function setup(){
    const bind=line(model)
    geo=row.geo.clone()
    const attr=geo.attributes.position
    const index=new BufferAttribute(new Uint16Array(attr.count*4),4)
    const weight=new BufferAttribute(new Float32Array(attr.count*4),4)
    const v=new Vector3(),link=new Vector3(),r=new Vector3()
    for(let i=0;i<attr.count;i++){
      v.fromBufferAttribute(attr,i)
      let best=Infinity,at=0,f=0
      for(let j=0;j<n;j++){
        link.subVectors(bind[j+1],bind[j])
        r.subVectors(v,bind[j])
        const k=clamp(r.dot(link)/link.lengthSq())
        const d=r.addScaledVector(link,-k).lengthSq()
        if(d<best){best=d;at=j;f=k}
      }
      index.setXY(i,at,at+1)
      weight.setXY(i,1-f,f)
    }
    geo.setAttribute('skinIndex',index).setAttribute('skinWeight',weight)
    const part={geo,part:'neck',mat:row.mesh.material,triangles:row.triangles}
    const skin={key:model.key+'/neck',span:model.span,anchors:{skin:n+1},parts:[part]}
    group=makeSkinGroup(parent,skin,capacity,false,8)
    group.reset()
  }
  return {
    reset(){group?.reset()},
    place(pose){
      if(!pose.neckSkin)return false
      if(!group)setup()
      proxy.skin=pose.neckSkin
      proxy.position=pose.position
      proxy.forward=pose.forward
      proxy.up=pose.up
      proxy.bank=pose.bank
      proxy.pitch=pose.pitch
      proxy.aspect=pose.aspect
      proxy.scale=pose.scale
      group.place(proxy)
      return true
    },
    finish(stats){
      if(!group)return
      const used=group.finish()
      stats.triangles+=used.triangles
      stats.calls+=used.calls
      for(const part of group.parts)part.mesh.castShadow=row.mesh.castShadow
    },
    dispose(){group?.dispose();geo?.dispose()}
  }
}

export function waderStrike(model,tip){
  const socket=model.parts.find(p=>p.part==='neck')?.pivot
  if(!socket)return null
  const bind=line(model),rest=bind[n],curved=!!model.anchors.tuckedHead
  const hips=new Vector3(...model.anchors.feet)
  const bill=hypot(tip.x,tip.y),tilt=atan2(tip.y,tip.x)
  const links=[],angle=[],turn=[],final=[],skin=bind.map(()=>new Matrix4())
  const root=new Vector3(),v=new Vector3(),q=new Vector3(),delta=new Matrix4()
  const scale=-model.foot
  let span=0
  for(let j=0;j<n;j++){
    v.subVectors(bind[j+1],bind[j])
    links.push(v.length())
    span+=links[j]
    angle.push(atan2(v.y,v.x))
  }
  const pitch=atan2(rest.y,rest.x)
  return function drive(pose,t,reach,height,swivel=0,watch=0){
    const hold=t-.4,lift=smooth(.038,.493,hold)
    const u=max(smooth(0,.202,t),smooth(0,.367,watch+t))*(1-smooth(.313,.672,hold))
    const lock=smooth(.008,.249,t)
    reach=.521+(reach-.521)*lock
    swivel*=lock
    const f=clamp(t*30,0,12)*(1-lift)
    let k=0
    while(k<4&&f>strike[k+1][0])k++
    const a=strike[k],b=strike[k+1],r=(f-a[0])/(b[0]-a[0])
    const lean=(a[1]+(b[1]-a[1])*r)*.001*(curved?.773:.661)
    const low=smooth(2,12,f)
    // Back away from a near target and spare the knees in shallow
    // water. A deeper target needs more vertical travel at the hip.
    const extra=.91*min(0,.075-height)+.632*max(0,-height-.171)
    const down=scale*(u*(curved?.067:.072)+low*(curved?.123:.194))+low*extra
    const s=pose.transforms
    const base=atan2(s.neck.elements[1],s.neck.elements[0])
    const face=s.head.elements
    const headAngle=atan2(face[1],hypot(face[0],face[2]))
    const headTurn=atan2(face[2],face[0])
    const body=s.body.makeRotationZ(lean*u)
    v.copy(hips).applyMatrix4(body)
    const pull=clamp(.438-reach,0,.178)*u
    body.setPosition(hips.x-v.x+.066*scale*low-pull,hips.y-v.y-down,0)
    s.tail.premultiply(body)
    s.mantle?.premultiply(body)
    root.copy(socket).applyMatrix4(body)

    // The bill follows a moving target during preparation. The feet
    // stay on their prints when the neck sweeps out of the sagittal plane.
    // Lift and advance are measured separately. The film is oblique,
    // so the world supplies the endpoint, not a guessed camera depth.
    const tipX=advance[k]+(advance[k+1]-advance[k])*r
    const tipY=fall[k]+(fall[k+1]-fall[k])*r
    const range=reach-min(.186*span,max(0,reach-.429))*(1-tipX)
    const dx=range*cos(swivel)-root.x,dz=range*sin(swivel)
    const dy=model.foot+height+(.941*scale-height)*(1-tipY)-root.y
    const horizontal=hypot(dx,dz),distance=hypot(horizontal,dy)
    const yaw=atan2(dz,dx)*u
    const radius=clamp(distance,.061,span+bill-.0001)
    const beta=.001*(a[2]+(b[2]-a[2])*r)
    const goal=hypot(horizontal-bill*cos(beta),dy-bill*sin(beta))
    const length=clamp(goal,max(.515*span,Math.abs(radius-bill)+.0001),min(.998*span,radius+bill-.0001))
    // Preserve the measured S, changing the spread of its tangents.
    // The projected chord decreases monotonically over this interval.
    for(let j=0;j<n;j++)final[j]=.001*(a[j+3]+(b[j+3]-a[j+3])*r)
    let lo=0,hi=1.628,x=0,y=0,freq=1,chordSize=span
    for(let step=0;step<10;step++){
      x=y=0
      freq=(lo+hi)*.5
      for(let j=0;j<n;j++){
        x+=links[j]*cos(final[j]*freq)
        y+=links[j]*sin(final[j]*freq)
      }
      chordSize=hypot(x,y)
      if(chordSize>length)lo=freq
      else hi=freq
    }
    const alpha=atan2(dy,horizontal)+acos(clamp((radius*radius+chordSize**2-bill**2)/(2*radius*chordSize),-1,1))
    const offset=alpha-atan2(y,x)
    const billAim=atan2(dy-chordSize*sin(alpha),horizontal-chordSize*cos(alpha))-tilt
    x=y=0
    for(let j=0;j<n;j++){
      const start=angle[j]+base
      const value=start+(final[j]*freq+offset-start)*u
      turn[j]=value-angle[j]
      x+=links[j]*cos(value)
      y+=links[j]*sin(value)
    }
    const gaze=headAngle+(billAim-headAngle)*u
    const chordSizeNow=hypot(x,y)
    let chord=atan2(y,x)
    if(u<1){
      // While folding down from the tall stance, hold the bill over
      // the approach line instead of projecting it beyond the fish.
      const orig=socket.x+rest.length()*cos(pitch+base)+bill*cos(headAngle+tilt)
      const want=(orig-root.x)*(1-u)+u*horizontal-bill*cos(gaze+tilt)
      const correction=(acos(clamp(want/chordSizeNow,-1,1))-chord)*smooth(.14,.618,y/chordSizeNow)
      chord+=correction
      for(let j=0;j<n;j++)turn[j]+=correction
    }
    // A lower-detail renderer can still use the chord transform.
    s.neck.makeRotationY(-yaw).multiply(delta.makeRotationZ(chord))
      .multiply(delta.makeScale(chordSizeNow/rest.length(),1,1))
      .multiply(delta.makeRotationZ(-pitch)).setPosition(root)
    const cy=cos(yaw),sy=sin(yaw)
    v.copy(root)
    for(let j=0;j<=n;j++){
      const theta=j===0?turn[0]:j===n?turn[n-1]:.5*(turn[j-1]+turn[j])
      const m=skin[j].makeRotationY(-yaw).multiply(delta.makeRotationZ(theta))
      m.setPosition(q.copy(bind[j]).applyMatrix4(m).negate().add(v))
      if(j<n){
        const h=links[j]*cos(angle[j]+turn[j])
        v.x+=cy*h;v.z+=sy*h
        v.y+=links[j]*sin(angle[j]+turn[j])
      }
    }
    pose.neckSkin=skin
    s.head.makeRotationY(-yaw-(1-u)*headTurn).multiply(delta.makeRotationZ(gaze)).setPosition(v)
    pose.action=hold>0?'Lifting bill':f<7.46?'Aiming':'Striking'
  }
}
