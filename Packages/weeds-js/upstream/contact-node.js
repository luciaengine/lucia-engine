import {Matrix4,Vector3} from 'three'
import {Fn,If,cos,exp,sin,sqrt,uniform,vec3,vec4,mat3,float,dot,cross,smoothstep,max,min,mix,normalize,clamp,modelWorldMatrix} from 'three/tsl'
import {contactSlots} from './contacts.js'

// Keep the controller in world metres. The field already computes this inverse
// for the camera, so all of its draws can share it, including the shadow pass.
export function contactUniforms(controller,inverse){
  const actors=contactSlots(controller).map(({base,path,shape,up,wake,size})=>({
    base:uniform(base),path:uniform(path),shape:uniform(shape),up:uniform(up),wake:uniform(wake),size:uniform(size),
    projection:uniform(new Vector3(1,0,0))
  }))
  // Project the local height, radial disk and world trail onto each
  // actor axis once per field update, independent of the vertex count.
  const scale=uniform(1)
  function update(world){
    const m=world.elements
    scale.value=world.getMaxScaleOnAxis()
    for(const actor of actors){
      if(!actor.base.value.w)continue
      const {x,y,z}=actor.up.value,p=actor.path.value
      const dx=x*m[0]+y*m[1]+z*m[2],dy=x*m[4]+y*m[5]+z*m[6],dz=x*m[8]+y*m[9]+z*m[10]
      actor.projection.value.set(dy,Math.hypot(dx,dz),x*p.x+y*p.y+z*p.z)
    }
  }
  return {actors,inverse:uniform(inverse),scale,update}
}

// The trail guides the bend. Its nearest point is measured along the
// ground so a jump doesn't change the horizontal direction of travel.
// A wider envelope gives tall shoots more time to fold.
function sweepPlane(d,path,ground,radius,span,up){
  const trail=path.xyz.sub(ground.mul(dot(path.xyz,ground)))
  const back=clamp(dot(d,trail).negate().div(max(.000001,dot(trail,trail))),0,1)
  const across=d.sub(ground.mul(dot(d,ground))).add(trail.mul(back))
  const r=radius.add(.012)
  const envelope=r.add(min(.50,span.mul(.19)))
  const tilt=min(0,dot(across,across).sub(envelope.mul(envelope)))
  const tangent=across.mul(envelope.mul(2)).add(ground.mul(tilt))
  const lateral=tangent.sub(up.mul(max(0,dot(tangent,up))))
  const axis=normalize(dot(lateral,lateral).greaterThan(1e-14).select(lateral,up.negate()))
  const slack=max(0,dot(d,axis).add(min(0,dot(path.xyz,axis))).sub(r))
  return vec4(axis,slack)
}

// The current capsule has its own supporting plane. All three vertices of a
// triangle share one root, so their half-space also protects its interior.
function bodyPlane(d,r,stem,up,axial){
  const away=d.sub(up.mul(clamp(axial,0,stem)))
  const n=normalize(dot(away,away).greaterThan(1e-10).select(away,up.negate()))
  return vec4(n,max(0,dot(away,n).sub(r)))
}

// A plant leans the way the body went and out of its way, then swings back
// through its rest and a little past it. The place along the wake is the time
// since the body came by, so no plant needs a memory of its own.
function swingBack(offset,d,wake,radius,ground,span,rise,stiff){
  const way=wake.xyz.sub(ground.mul(dot(wake.xyz,ground)))
  const long=max(.000001,dot(way,way)),back=clamp(dot(d,way).negate().div(long),0,1)
  const across=d.sub(ground.mul(dot(d,ground))).add(way.mul(back)).toVar()
  const gap=sqrt(dot(across,across)),outer=radius.add(.10).add(min(.30,span.mul(.16)))
  const over=dot(d,ground).negate().sub(radius).max(0)
  const near=smoothstep(radius.mul(.55),outer,gap).oneMinus().mul(smoothstep(span.mul(.3),span.mul(.9).add(.02),over).oneMinus())
  const swing=exp(back.mul(-1.2)).mul(cos(back.mul(4.1))).mul(back.mul(back).oneMinus())
  // Nothing bends far ahead of the body.
  const ahead=smoothstep(0,radius.add(.06),dot(d,way).div(sqrt(long))).oneMinus()
  const towards=way.div(sqrt(long)).mul(.62).add(across.div(max(gap,radius.mul(.6))).mul(.8))
  const high=clamp(rise.div(span),0,1)
  const lean=near.mul(ahead).mul(swing).mul(wake.w).mul(stiff).mul(max(0,rise)).mul(high.mul(.65).add(.35))
  const size=sqrt(dot(offset,offset)).toVar(),moved=offset.add(towards.mul(lean))
  return vec4(moved.mul(size.div(max(.00001,sqrt(dot(moved,moved))))),near.mul(wake.w))
}

function resolvePlanes(offset,planes,ground,floor){
  // Keep the original root burial. When actors squeeze a plant against
  // each other the common root is always feasible for all half-spaces.
  offset.addAssign(ground.mul(max(0,floor.sub(dot(offset,ground)))))
  let previous
  for(const [index,p] of planes.entries()){
    const along=p.xyz.sub(ground.mul(min(0,dot(ground,p.xyz))))
    const depth=max(0,dot(offset,p.xyz).add(p.w).negate())
    const room=max(0,dot(offset,ground).sub(floor))
    const direct=min(depth,room.div(max(.00001,dot(ground,p.xyz).negate())))
    offset.addAssign(p.xyz.mul(direct).add(along.mul(depth.sub(direct).div(max(.00001,dot(along,p.xyz))))))
    if(previous){
      // Resolve the previous plane along the new contact. This keeps
      // two approaching bodies from crushing the whole stem to a point.
      const c=dot(p.xyz,previous.xyz)
      const axis=previous.xyz.sub(p.xyz.mul(c))
      const lack=max(0,dot(offset,previous.xyz).add(previous.w).negate())
      const fix=axis.mul(lack.div(max(.00001,c.mul(c).oneMinus())))
      const available=max(0,dot(offset,ground).sub(floor))
      offset.addAssign(fix.mul(min(1,available.div(max(.00001,dot(ground,fix).negate())))))
    }
    if(index<planes.length-1){
      previous=previous?dot(p.xyz,p.xyz).greaterThan(.5).select(p,previous):p
    }
  }
}

// A short blade that a body has stepped on lies along the way at its full
// length, stays down for a moment and rises again. Under the round foot of the
// body it goes flat. Returns that pose and its share.
function lieDown(offset,d,wake,radius,ground,span){
  const way=wake.xyz.sub(ground.mul(dot(wake.xyz,ground))),long=sqrt(max(.000001,dot(way,way)))
  const on=dot(d,way).div(long),high=dot(d,ground).negate(),back=clamp(on.negate().div(long),0,1)
  const flat=d.sub(ground.mul(dot(d,ground))),across=flat.add(way.mul(back)).toVar(),gap=sqrt(dot(across,across))
  // The root is under the body or behind it, and the body walks on this ground.
  const share=smoothstep(radius.mul(.55),radius.mul(1.05),on).oneMinus()
    .mul(smoothstep(radius.mul(.8),radius.mul(1.45),gap).oneMinus())
    .mul(smoothstep(radius.mul(1.05),radius.mul(1.5),high).oneMinus())
    .mul(smoothstep(.9,1.4,span).oneMinus()).mul(smoothstep(.7,.98,back).oneMinus())
  const down=smoothstep(.42,.97,back).oneMinus().mul(1.47).toVar()
  // Only the upright part turns. Both edges of a blade move alike, so a blade
  // that leans against the way cannot fan out.
  const towards=way.div(long).add(across.div(max(gap,radius)).mul(.45)).toVar(),heading=towards.div(max(.001,sqrt(dot(towards,towards)))).toVar()
  const tall=dot(offset,ground).toVar(),rise=tall.mul(cos(down)).toVar()
  const side=offset.sub(ground.mul(tall)).add(heading.mul(max(0,tall).mul(sin(down)))).toVar()
  for(let i=0;i<2;i++){
    const from=flat.add(side),inside=radius.mul(radius).sub(dot(from,from))
    // Headroom under the lower cap of the body at this place.
    const room=high.sub(sqrt(max(0,inside))).sub(.008).max(.006)
    const low=inside.greaterThan(0).select(min(rise,room),rise).toVar()
    side.addAssign(heading.mul(rise.sub(low).mul(.8)))
    rise.assign(low)
  }
  const fit=min(1,sqrt(dot(offset,offset).div(max(1e-9,dot(side,side).add(rise.mul(rise)))))).toVar()
  side.mulAssign(fit);rise.mulAssign(fit)
  return vec4(side.add(ground.mul(rise)),share.mul(clamp(wake.w,0,1)))
}

// Size is the local envelope radius for grass, or an instance scale for
// crops. Reuse the culling cylinder to reject jumps over low vegetation.
export function contactPose(contacts,pose,root,slope,size,bounds){
  const {actors,inverse,scale}=contacts
  const reach=bounds?size.mul(bounds.reach):size
  const span=reach.mul(scale)
  return Fn(()=>{
    const point=pose.toVar()
    const anchor=modelWorldMatrix.mul(vec4(root.xyz,1)).xyz
    const toLocal=mat3(inverse)
    const normal=slope?vec3(slope.x.negate(),1,slope.y.negate()):vec3(0,1,0)
    const ground=normalize(normal.mul(toLocal))
    const original=mat3(modelWorldMatrix).mul(point.sub(root.xyz)).toVar()
    const offset=original.toVar()
    const rise=dot(original,ground),floor=min(0,rise)
    const pad=clamp(rise.mul(.17),0,.042)
    const touched=float(0).toVar()
    const planes=[],flat=offset.toVar(),lying=float(0).toVar()
    for(const {base,wake,size:girth} of actors){
      const d=anchor.sub(base.xyz),far=span.add(girth.x).add(.4)
      const foot=d.add(wake.xyz.mul(clamp(dot(d,wake.xyz).negate().div(max(.000001,dot(wake.xyz,wake.xyz))),0,1)))
      If(wake.w.greaterThan(0).and(dot(foot,foot).lessThan(far.mul(far))),()=>{
        const bent=swingBack(offset,d,wake,girth.x,ground,span,rise,bounds?1.1:2.4)
        offset.assign(bent.xyz);touched.addAssign(bent.w)
        if(!bounds){
          const down=lieDown(original,d,wake,girth.x,ground,span).toVar(),share=down.w
          If(share.greaterThan(lying),()=>{flat.assign(down.xyz);lying.assign(share)})
        }
      })
    }
    for(const {base,path,shape,up,projection} of actors){
      const d=anchor.sub(base.xyz)
      const axial=dot(d,up),lateral=d.sub(up.mul(axial))
      let above=span,below=span
      if(bounds){
        const rim=projection.y.mul(bounds.radius)
        const top=projection.x.mul(bounds.top),baseHeight=projection.x.mul(bounds.bottom)
        above=max(top,baseHeight).add(rim).mul(size)
        below=rim.sub(min(top,baseHeight)).mul(size)
      }
      const margin=base.w.add(.055)
      const bound=span.add(margin).add(shape.y)
      const plane=vec4(0,0,0,1).toVar()
      planes.push(plane)
      If(base.w.greaterThan(0).and(dot(lateral,lateral).lessThan(bound.mul(bound)))
        .and(axial.add(max(0,projection.z)).greaterThan(above.add(margin).negate()))
        .and(axial.add(min(0,projection.z)).lessThan(shape.x.add(below).add(margin))),()=>{
        const p=sweepPlane(d,path,ground,base.w,span,up).toVar()
        plane.assign(bodyPlane(d,base.w,shape.x,up,axial))
        const tilt=max(0,dot(p.xyz,ground).negate())
        // Fold the lateral span gradually before the foot reaches the
        // root. A sideways parting survives the passage of the trailing end.
        const lift=dot(d,ground).negate().sub(base.w)
        const load=smoothstep(.29,.98,tilt).mul(smoothstep(.02,.38,lift).oneMinus())
        const close=load.mul(smoothstep(0,.01,dot(original,original)))
        offset.subAssign(offset.sub(ground.mul(dot(offset,ground))).mul(close))
        const gap=dot(offset,p.xyz).add(p.w)
        const overlap=max(0,pad.sub(gap))
        const depth=overlap.mul(overlap).div(overlap.add(pad).add(.000001))
        const travel=path.xyz.mul(path.w)
        const side=cross(travel,ground)
        const split=clamp(dot(side,d).div(base.w.mul(.21)),-1,1)
        const slide=side.mul(split).mul(tilt.mul(tilt))
        const meet=p.xyz.add(slide.sub(p.xyz.mul(dot(slide,p.xyz))))
        offset.addAssign(meet.mul(depth))
        touched.addAssign(max(max(load,overlap),dot(offset,plane.xyz).add(plane.w).negate()))
      })
    }
    If(touched.greaterThan(0),()=>{
      resolvePlanes(offset,planes,ground,floor)
      // Contract towards the root to prevent stretching and stay inside
      // the original streaming and shadow bounds.
      const local=toLocal.mul(offset).toVar()
      let ratio=dot(original,original).div(max(1e-10,dot(offset,offset)))
      if(bounds){
        const radial=size.mul(bounds.radius)
        const vertical=size.mul(local.y.lessThan(0).select(-bounds.bottom,bounds.top))
        ratio=min(ratio,radial.mul(radial).div(max(1e-10,dot(local.xz,local.xz))))
        ratio=min(ratio,vertical.mul(vertical).div(max(1e-10,local.y.mul(local.y))))
      }else ratio=min(ratio,reach.mul(reach).div(max(1e-10,dot(local,local))))
      let fraction=min(1,ratio.sqrt())
      for(const p of planes){
        const into=dot(offset,p.xyz).negate()
        fraction=min(fraction,into.greaterThan(p.w.add(.00001)).select(p.w.div(max(into,.00001)),1))
      }
      const stood=local.mul(fraction)
      point.assign(root.xyz.add(bounds?stood:mix(stood,toLocal.mul(flat),lying)))
    })
    return point
  })()
}

/**
 * The same contact for a material of your own. Every vertex gives its point,
 * the root it hangs on and the height of its plant, in the space of the mesh.
 */
export function plantContactNodes(controller){
  const inverse=new Matrix4(),contacts=contactUniforms(controller,inverse)
  return {
    bend:(point,root,height,slope=null)=>contactPose(contacts,point,root,slope,height),
    update(world=identity){inverse.copy(world).invert();contacts.update(world)}
  }
}
const identity=new Matrix4()
