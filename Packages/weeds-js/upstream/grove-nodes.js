import {shadowClearance,canopyShadow} from './tree-projection.js'
import {corkRamp} from './tree-skin.js'
import {applyLeafTransmissionNode,leafOptics} from './transmission-node.js'
import {MeshPhysicalNodeMaterial,Vector4,DoubleSide,CustomBlending,OneFactor,ZeroFactor,OneMinusSrcAlphaFactor} from 'three/webgpu'
import {lightShadowMatrix,Fn,If,context,attribute,uniform,uniformArray,positionLocal,screenCoordinate,vec2,vec3,sin,fract,faceDirection,frontFacing,texture,diffuseColor,uv,normalLocal,normalViewGeometry,positionView,positionViewDirection,modelViewMatrix,modelWorldMatrix,positionWorld,normalWorld,reference,lightPosition,lightTargetPosition,float,vec4} from 'three/tsl'

/** Pass as the material option with WebGPURenderer, including its WebGL backend. */
export function matureMaterial(map,wind,eye,band){
  const m=new MeshPhysicalNodeMaterial({vertexColors:true,side:DoubleSide,roughness:1})
  const base=attribute('base','vec4'),loose=attribute('loose','float')
  const air=uniform(wind),observer=uniform(eye),limits=uniform(band)
  const h=positionLocal.y.sub(base.y).max(0),t=air.w,phase=base.xz.dot(vec2(.17,.23))
  const sway=h.mul(h).mul(.0012).mul(sin(t.mul(.9).add(phase)))
  const branch=h.mul(.006).mul(sin(t.mul(2).add(positionLocal.x.mul(.7)).add(phase)))
  const flutter=loose.max(0).mul(.035).mul(sin(t.mul(7).add(positionLocal.z.mul(5))))
  m.positionNode=positionLocal.add(air.xyz.mul(sway.add(branch).add(flutter)))
  const d=base.xyz.sub(observer).length().div(base.w)
  const detail=attribute('detail','vec4'),rind=attribute('rind','vec4')
  const warm=rind.x.lessThan(-.5),lamina=rind.x.lessThan(-1.5)
  m.aoNode=rind.w.abs().mul(warm.select(.73,1))
  const far=band.y>1e9,baked=map.userData.baked
  const oak=!far&&map.userData.summerOak,leaf=rind.z.greaterThan(0)
  if(oak)m.aoNode=leaf.select(rind.w.mul(.66).add(.085),m.aoNode)
  const onlyOak=oak&&map.userData.onlyOak
  let canopy,bladeRelief,shadeBark,mask,centre,sprayCoverage,vein=0
  if(far){
    // Far normals come from the depth atlas, leaving the vertex
    // normal available for signed quad extents in the shadow pass.
    const size=attribute('normal','vec3')
    const axes=modelViewMatrix.transpose()
    const right=axes.mul(vec4(1,0,0,0)).xyz.normalize()
    const up=axes.mul(vec4(0,1,0,0)).xyz.normalize()
    centre=base.xyz.add(vec3(0,size.z,0))
    const axis=axes.mul(vec4(0,0,1,0)).xyz.normalize()
    const card=right.mul(size.x).add(up.mul(size.y)).add(air.xyz.mul(sway.add(branch)))
    m.castShadowPositionNode=centre.add(card.sub(axis.mul(axis.dot(card))))
  }else{
    const shift=detail.x.mul(base.w).mul(observer.sub(positionLocal).length().smoothstep(6,8).oneMinus())
    m.positionNode=m.positionNode.add(normalLocal.mul(oak?leaf.select(0,shift):shift))
  }
  if(far||oak){
    function offsetToCaster(sun){
      const ray=lightPosition(sun).sub(lightTargetPosition(sun)).normalize()
      const bias=reference('normalBias','float',sun.shadow)
      // Use the host's bias along the sun ray on both sides of a leaf.
      if(!far)return leaf.select(ray.sub(normalWorld).mul(bias),vec3(0))
      // The far vertex normal encodes card size. Undo its normal bias
      // and project the receiver onto the plane facing this light.
      const delta=modelWorldMatrix.mul(vec4(centre,1)).xyz.sub(positionWorld)
      return ray.mul(delta.dot(ray).add(shadowClearance)).sub(normalWorld.mul(bias))
    }
    m.contextNode=context({
      getShadow({light,shadowColorNode}){
        if(!light.isDirectionalLight)return shadowColorNode
        return shadowColorNode.context({shadowPositionWorld:positionWorld.add(offsetToCaster(light))})
      },
      // r188 moved the per-light override from the colour to the filter.
      shadowFilter(input){
        return Fn(builder=>{
          const {shadow,shadowCoord}=input
          const {light,shadowNode}=builder.lightsNode.getLightNodes(builder).find(n=>n.light?.shadow===shadow)
          const filter=shadow.filterNode??shadowNode.getShadowFilterFn(builder.renderer.shadowMap.type)
          if(!light.isDirectionalLight)return filter(input)
          // The renderer flips texture Y before filtering.
          const offset=lightShadowMatrix(light).mul(vec4(offsetToCaster(light),0)).xyz
          return filter({...input,shadowCoord:shadowCoord.add(offset.mul(vec3(1,-1,1)))})
        })()
      }
    })
  }
  function sampleAt(xy){
    const q=fract(xy.xyx.mul(vec3(.1031,.11369,.13787)))
    const v=q.add(q.dot(q.yzx.add(19.19)))
    return fract(v.x.add(v.y).mul(v.z))
  }
  const width=map.userData.stride
  const cut=sampleAt(screenCoordinate.xy).mul(.24).add(.88)
  const noise=sampleAt(screenCoordinate.yx.add(73))
  const visible=loose.lessThan(-2.5).select(noise.lessThan(loose.negate().sub(3)),noise.greaterThanEqual(loose.negate().sub(1)))
  m.maskNode=visible.and(d.greaterThan(limits.x.mul(cut)).and(d.lessThanEqual(limits.y.mul(cut))))
  const fixed=loose.equal(0)
  const cols=width/1024,cell=uv().mul(cols).floor()
  const leaves=map.userData.leaves??[new Vector4(1,1,1,1),new Vector4(0,0,0,1)]
  const swatches=uniformArray(leaves,'vec4')
  const slot=cell.x.add(cell.y.mul(cols)).clamp(0,leaves.length/2-1).mul(2).toInt()
  const underside=swatches.element(slot),passLight=swatches.element(slot.add(1))
  const reverse=frontFacing.not().and(loose.greaterThan(0).or(lamina))
  const tint=reverse.select(underside.rgb,vec3(1))
  if(far){
    const other=sampleAt(screenCoordinate.xy.add(37)).lessThan(rind.x)
    const coord=other.select(detail.xy,uv())
    const offset=other.select(rind.yz,detail.zw)
    const field=texture(baked,coord).grad(uv().dFdx(),uv().dFdy())
    const target=coord.sub(offset.mul(field.b.sub(.502)).mul(field.a.mul(2).min(1)))
    const tiles=width/256
    const inside=target.mul(tiles).floor().equal(coord.mul(tiles).floor())
    const at=inside.all().select(target,coord)
    const surface=texture(baked,at).grad(uv().dFdx(),uv().dFdy())
    canopy=surface.a.mul(2).sub(1).clamp(0,1)
    const normal=surface.rg.sub(.502).mul(2)
    m.normalNode=vec3(normal,float(1).sub(normal.dot(normal)).max(.05).sqrt()).normalize()
    const shadow=Fn(builder=>builder.renderer.shadowMap.enabled&&
      builder.lightsNode.getLights().some(light=>light.castShadow&&light.shadow)?vec3(...canopyShadow):vec3(1))()
    m.colorNode=texture(map,at).grad(uv().dFdx(),uv().dFdy()).mul(vec4(tint.mul(shadow.sub(1).mul(canopy).add(1)),1))
  }else{
    const wood=rind.x.greaterThan(.5)
    const mature=oak?rind.z.lessThan(0).select(rind.x.sub(1).saturate(),1):float(1)
    const du=uv().dFdx(),dv=uv().dFdy(),px=positionView.dFdx(),py=positionView.dFdy()
    const hand=du.x.mul(dv.y).sub(du.y.mul(dv.x)).sign()
    const direction=v=>v.mul(hand).div(v.length().max(1e-12))
    const tangent=direction(px.mul(dv.y).sub(py.mul(du.y)))
    const up=direction(py.mul(du.x).sub(px.mul(dv.x)))
    const origin=detail.w.add(.5).floor()
    const tile=vec2(origin.mod(cols),origin.div(cols).floor()).mul(1024)
    const start=tile.x.add(8)
    const wrapped=uv().x.mul(width).sub(start).mod(1008).add(start).div(width)
    const over=uv().y.mul(width).sub(tile.y).sub(504),span=rind.y.max(1)
    const along=over.mod(span.mul(2)).sub(span)
    const height=tile.y.add(504).sub(span).add(along.abs()).div(width)
    const fold=over.greaterThan(0).select(along.sign(),1)
    const barkUV=vec2(wrapped,over.greaterThan(0).select(height,uv().y))
    const read=(tex,at)=>texture(tex,at).grad(uv().dFdx(),uv().dFdy())
    const coord=detail.yz.add(detail.zy.mul(vec2(.09,-.18))).div(vec2(.72,.108))
    const weave=detail.yz.mul(vec2(4,3)).div(vec2(.72,.108))
    const strength=d.smoothstep(2,7).oneMinus().mul(rind.x.greaterThan(5.5).select(.24,1))
    const textured=wood.and(strength.greaterThan(0))
    // Neither the leaves nor the wood of a tree beyond seven metres show
    // the fibres. Skip the lookups there. Take the derivatives outside
    // the branch, where neighbouring pixels still run together.
    const fibres=Fn(()=>{
      const out=vec3(0,0,1).toVar()
      const reach=vec2(720,108).div(width)
      const cx=coord.dFdx().mul(reach).toVar(),cy=coord.dFdy().mul(reach).toVar()
      const wx=weave.dFdx().mul(reach).toVar(),wy=weave.dFdy().mul(reach).toVar()
      If(textured,()=>{
        function grain(at,gx,gy){
          const repeat=at.mod(2)
          const fold=repeat.sub(1).abs().oneMinus()
          const sample=texture(baked,tile.add(vec2(16,908)).add(fold.mul(vec2(720,108))).div(width)).grad(gx,gy).toVar()
          return {sample,slope:sample.rg.sub(.502).mul(repeat.oneMinus().sign())}
        }
        const fibre=grain(coord,cx,cy),grit=grain(weave,wx,wy)
        out.assign(vec3(fibre.slope.add(grit.slope.mul(.88)),
          fibre.sample.a.mul(fibre.sample.b.mul(.99).add(.52)).mul(grit.sample.b.mul(.88).add(.65))))
      })
      return out
    })().toVar()
    const ray=vec2(positionViewDirection.dot(tangent),positionViewDirection.dot(up).mul(fold))
    const relief=oak&&map.userData.oakHeight
    const lens=positionView.length().div(base.w)
    const fineRange=rind.x.lessThan(2.5).and(mature.greaterThan(0)).and(lens.lessThan(4.6))
    // From here a pixel is wider than a texel of the finer chart.
    const coarse=lens.smoothstep(2.6,4.6)
    // A raking view crosses more texels. Filter those a little sooner.
    const raking=positionViewDirection.dot(normalViewGeometry).abs().max(.16).sqrt()
    const fineLod=lens.mul(.46).div(raking).max(1).log2()
    const offset=Fn(()=>{
      const out=vec2(0).toVar(),gx=du.toVar(),gy=dv.toVar(),towards=ray.toVar()
      If(textured,()=>{
        const height=texture(baked,barkUV).grad(gx,gy).b
        out.assign(towards.mul(height.sub(.502)).mul(strength).mul(vec2(9,3)).div(width))
      })
      return out
    })().toVar()
    // Most rays stop on the worn face. Only trace below the surface
    // inside a crack. Interpolate the first crossing, with the travel
    // bounded by the guard around each chart at grazing incidence.
    const shift=relief?Fn(()=>{
      const parallax=offset.toVar()
      If(rind.z.lessThan(0).and(fineRange),()=>{
        const centre=vec2(barkUV.x,barkUV.y.mul(2).sub(tile.y.div(width)))
        const incidence=positionViewDirection.dot(normalViewGeometry).abs().max(.36)
        const step=ray.mul(vec2(rind.z.negate(),128)).mul(.56).div(incidence).clamp(-204,204).div(width)
        const probe=z=>texture(relief,centre.add(step.mul(vec2(z,2*z)))).level(fineLod).r.mul(.032).sub(.025+z)
        const top=probe(0),hit=top.toVar()
        If(top.lessThan(0),()=>{
          const a=probe(-.004),b=probe(-.011),c=probe(-.025)
          const crossing=(h,l)=>h.negate().div(l.sub(h).max(.00001)).clamp(0,1)
          hit.assign(a.greaterThanEqual(0).select(crossing(top,a).mul(-.004),
            b.greaterThanEqual(0).select(crossing(a,b).mul(-.007).sub(.004),crossing(b,c).mul(-.014).sub(.011))))
        })
        parallax.assign(coarse.mix(step.mul(hit),offset))
      })
      return parallax
    })().toVar():offset
    const shifted=barkUV.add(shift)
    const guard=shifted.x.mul(width).sub(start).mod(1008).add(start).div(width)
    const wrap=onlyOak?guard:rind.z.lessThan(0).select(guard,shifted.x)
    const at=wood.select(oak?vec2(wrap,shifted.y):shifted,uv()).toVar()
    // Undo the blurred stain of the colour chart and put it back at the
    // depth of the finer relief. The dark then ends at the true shoulder.
    const stain=z=>z.sub(.502).mul(.102).sub(corkRamp.low).div(corkRamp.high-corkRamp.low).clamp(0,1)
      .mix(vec3(...corkRamp.tint),vec3(1))
    let field,sharpen=vec3(1)
    if(oak){
      const large=leaf.and(lamina),local=uv().mul(width).mod(1024)
      const chart=map.userData.oakChart
      const range=chart?vec2(1/chart.dx,1/chart.dy):vec2(1)
      const scale=leaf.select(large.select(vec2(104/74,4),range),vec2(1))
      const uvBlade=cell.mul(1024).add(vec2(896,544)).add(scale.mul(vec2(local.x.mod(192).sub(96),local.y.sub(906))))
      const spray=chart?cell.mul(1024).add(vec2(chart.x,chart.y)).add(local.sub(vec2(0,512)).mul(range)).div(width):uv()
      field=texture(baked,leaf.select(large.select(uvBlade.div(width),spray),at)).grad(du.mul(scale),dv.mul(scale))
      bladeRelief=field
    }else field=read(baked,at)
    const enlarged=point=>vec2(point.x,point.y.mul(2).sub(tile.y.div(width)))
    const fineUV=enlarged(at)
    function profile(simple,centre,enabled){
      if(!relief)return simple
      const density=relief.image.width/width,texel=1/relief.image.width
      const sample=simple.toVar()
      If(enabled,()=>{
        const read=(x,y)=>texture(relief,centre.add(vec2(texel*x,texel*y))).level(fineLod).r.mul(.032).sub(.025)
        const h=read(0,0),left=read(-1,0),right=read(1,0),down=read(0,-1),above=read(0,1)
        const slope=vec2(left.sub(right),down.sub(above)).mul(vec2(rind.z.negate(),256)).mul(.5*density)
        // The floor sees the sky through a narrow slot. A chip on
        // its rim also shields the adjacent side from diffuse light.
        const lid=left.add(right).add(down).add(above).mul(.25).sub(h).max(0)
        const depth=float(.0018).sub(h).max(0).mul(136)
        const sky=depth.mul(depth).add(lid.mul(143)).add(1).reciprocal().mul(.83).add(.17)
        const full=vec4(slope.div(2.1).add(.502),h.div(.102).add(.502),sky)
        sample.assign(coarse.mix(full,simple))
      })
      return sample
    }
    if(relief){
      const simple=field
      field=Fn(()=>profile(simple,fineUV,rind.z.lessThan(0).and(fineRange)))()
      sharpen=rind.z.lessThan(0).select(stain(field.b).div(stain(simple.b)),vec3(1))
    }
    const slope=field.rg.sub(.502).mul(vec2(1,fold)).add(fibres.xy.mul(strength))
    const facing=normalViewGeometry.mul(faceDirection)
    let delta=tangent.mul(slope.x).add(up.mul(slope.y)),occlusion=field.a,ink=relief?read(map,at).mul(vec4(sharpen,1)):read(map,at)
    let primary=float(1),cheek
    if(oak&&band.x<0){
      // Never interpolate the UVs across the return. Read the cheek
      // along its own axes, then mix the two surface responses.
      const turn=detail.w.sub(origin).mul(4).smoothstep(.06,.82)
      const active=rind.z.lessThan(0).and(turn.greaterThan(0))
      const weight=active.select(turn,0)
      const metric=detail.yz.mul(vec2(rind.z.negate(),128)).add(vec2(512,8+1.18*128))
      const top=metric.y.sub(504),foldB=top.mod(span.mul(2)).sub(span)
      const y=top.greaterThan(0).select(foldB.abs().sub(span).add(504),metric.y)
      const b=tile.add(vec2(metric.x.sub(8).mod(1008).add(8),y)).div(width)
      const xGrad=metric.dFdx().div(width),yGrad=metric.dFdy().div(width)
      const side=Fn(()=>{
        const out=vec4(0).toVar()
        const gx=xGrad.toVar(),gy=yGrad.toVar(),dx=px.toVar(),dy=py.toVar()
        If(active,()=>{
          const coat=profile(texture(baked,b).grad(gx,gy),enlarged(b),fineRange)
          const axis=gx.x.mul(gy.y).sub(gx.y.mul(gy.x)).sign()
          const T=dx.mul(gy.y).sub(dy.mul(gx.y))
          const B=dy.mul(gx.x).sub(dx.mul(gy.x))
          const cross=T.mul(axis).div(T.length().max(1e-12))
          const along=B.mul(axis).div(B.length().max(1e-12))
          const sx=coat.r.sub(.502),sy=coat.g.sub(.502).mul(top.greaterThan(0).select(foldB.sign(),1))
          out.assign(vec4(cross.mul(sx).add(along.mul(sy)),coat.a))
        })
        return out
      })()
      cheek=side
      delta=weight.mix(delta,side.xyz)
      occlusion=weight.mix(occlusion,side.w)
      primary=weight.oneMinus()
      const pigment=ink
      ink=Fn(()=>{
        const rgb=pigment.toVar(),gx=xGrad.toVar(),gy=yGrad.toVar()
        If(active,()=>{
          const coat=texture(map,b).grad(gx,gy)
          if(relief){
            const wide=texture(baked,b).grad(gx,gy).b
            const h=texture(relief,enlarged(b)).level(fineLod).r.mul(.032).sub(.025).div(.102).add(.502)
            const crisp=fineRange.select(coarse.mix(h,wide),wide)
            rgb.assign(weight.mix(pigment,coat.mul(vec4(stain(crisp).div(stain(wide)),1))))
          }else rgb.assign(weight.mix(pigment,coat))
        })
        return rgb
      })()
    }
    if(oak){
      const plates=ink
      ink=Fn(()=>{
        // Colour, normal and shading sit in separate branches of the
        // generated shader and each would trace the relief again. Read
        // it here once, ahead of the first branch.
        const first=float(0).toVar()
        for(const shared of [field,fibres,cheek])if(shared)first.assign(shared.x)
        const pigment=plates.toVar()
        const distance=detail.zy.div(vec2(.37,.042))
        const young=tile.add(vec2(780,984)).add(distance.mod(2).sub(1).abs().mul(vec2(184,32))).div(width)
        const lod=lens.mul(.64).max(1).log2().min(3)
        If(rind.z.lessThan(0).and(mature.lessThan(1)),()=>{
          const skin=texture(map,young).level(lod).rgb.mul(1.37/2.35)
          pigment.assign(vec4(mature.mix(skin,plates.rgb),1))
        })
        return pigment
      })()
      delta=delta.mul(mature.mul(.91).add(.09))
    }
    m.normalNode=wood.select(facing.add(delta.mul(2.1)).normalize(),
      fixed.or(lamina).select(facing,normalViewGeometry))
    if(oak){
      shadeBark=(L,lit)=>{
        If(rind.z.lessThan(0).and(mature.greaterThan(0)).and(d.lessThan(14)),()=>{
          const step=vec2(L.dot(tangent).mul(rind.z.negate().min(212)),L.dot(up).mul(fold).mul(128)).div(width)
          const lod=d.mul(.28).max(1).log2()
          const horizon=float(0).toVar()
          const broad=()=>{
            const lip=t=>texture(baked,at.add(step.mul(t))).level(lod).b.sub(field.b).div(t)
            horizon.assign(lip(.006).max(lip(.014)).max(lip(.028)).mul(.102))
          }
          if(relief)If(fineRange,()=>{
            const shift=step.mul(vec2(1,2))
            const z=field.b.sub(.502).mul(.102).add(.025)
            const lip=t=>texture(relief,fineUV.add(shift.mul(t))).level(fineLod).r.mul(.032).sub(z).div(t)
            horizon.assign(lip(.0035).max(lip(.009)).max(lip(.021)))
          }).Else(broad)
          else broad()
          const shadow=horizon.sub(facing.dot(L).max(0)).smoothstep(.01,.35)
          lit.mulAssign(shadow.mul(primary).mul(mature).mul(.84).mul(d.smoothstep(8,14).oneMinus()).oneMinus())
        })
      }
      const veins=tangent.mul(field.r.sub(.502)).add(up.mul(field.g.sub(.502)))
      const bladeNormal=facing.add(veins.mul(faceDirection).mul(1.38)).normalize()
      const tilt=field.rg.sub(field.a.mul(.502))
      const flush=tangent.mul(tilt.x).add(up.mul(tilt.y))
      const sprayNormal=normalViewGeometry.add(flush.mul(1.68)).normalize().mul(faceDirection)
      m.normalNode=leaf.select(lamina.select(bladeNormal,sprayNormal),m.normalNode)
    }
    const ao=mature.mix(1,occlusion).mul(fibres.z.sub(1).mul(strength).mul(mature.mul(.8).add(.2)).add(1))
    const close=d.smoothstep(3,7).oneMinus().mul(field.a.smoothstep(.75,1))
    const small=loose.greaterThan(0).and(lamina.not())
    const blade=(oak?small.and(leaf.not()):small).select(close,0)
    const rib=field.r.sub(.502).abs().smoothstep(.009,.036).oneMinus().mul(field.g.mul(.72).oneMinus())
    vein=blade.mul(rib)
    const pigment=tint.mul(vec3(1.7,1.3,.52).mul(blade).mul(rib).add(1))
    const opacity=onlyOak?float(1):field.b.smoothstep(.18,.48).oneMinus().mul(blade).oneMinus()
    let colour=wood.select(vec3(ao),onlyOak?tint:pigment)
    if(oak){
      // Evaluate the relief once outside the material branches. Repeating
      // it under each select duplicates the chart lookup in generated WGSL.
      const green=vec3(1.37,.68,.39).mul(field.b).add(field.a.mul(.92).add(.32))
      const weight=float(leaf.and(lamina))
      colour=green.sub(1).mul(weight).add(1).mul(colour)
      mask=wood.select(1,read(map,uv()).a.mul(opacity))
      const spread=du.dot(du).add(dv.dot(dv)).max(1e-18)
      const aspect=du.x.mul(dv.y).sub(du.y.mul(dv.x)).abs().div(spread)
      sprayCoverage=mask.sub(.0125).div(.56).clamp(0,1).mul(aspect.smoothstep(.094,.196))
    }
    m.colorNode=ink.mul(vec4(colour,opacity))
  }
  // The graph owns the sole colour/alpha lookup. Setting material.map
  // as well would multiply another, unshifted sample into shadow alpha.
  const twig=rind.w.lessThan(0),alpha=mask??m.colorNode.a
  const edge=loose.greaterThan(0).select(.025,.12)
  m.alphaToCoverage=true
  m.blending=CustomBlending
  m.blendSrc=OneFactor
  m.blendDst=ZeroFactor
  m.blendSrcAlpha=OneFactor
  m.blendDstAlpha=OneMinusSrcAlphaFactor
  // Shadow casters need the cutout, not the vein and bark relief.
  m.maskShadowNode=m.maskNode.and(onlyOak?rind.x.greaterThan(.5).or(texture(map,uv()).a.greaterThan(.35)):
    alpha.greaterThan(twig.select(.085,.35)))
  const cutoff=onlyOak?float(.12):twig.select(.12,edge)
  // A real blade has a geometric outline and a distance field for
  // insect bites. Only minified shoot projections need a screen rank.
  const steady=oak&&leaf.and(lamina.or(positionView.length().lessThan(.85)))
  const bite=oak&&alpha.sub(.5).div(alpha.fwidth().clamp(.035,1)).add(.5).saturate()
  const areaOak=oak?lamina.select(bite,sprayCoverage):null
  const covered=alpha.greaterThan(cutoff)
  m.maskNode=m.maskNode.and(oak?leaf.select(areaOak.greaterThan(.004),covered):covered)
  const pigment=far||onlyOak?m.colorNode.rgb:twig.select(vec3(1),m.colorNode.rgb)
  const fraction=alpha.sub(edge).div(loose.greaterThan(0).select(.56,.76)).clamp(0,1)
  let coverage=twig.select(alpha.mul(1.65).clamp(.25,1),fraction)
  const transparentTarget=m.transparentTarget=uniform(false,'bool')
  if(oak){
    const rank=screenCoordinate.xy.dot(vec2(.06711,.00584)).fract().mul(52.982).fract()
    const jitter=rank.sub(.5).mul(areaOak.oneMinus().mul(2).min(.245))
    const bladeCoverage=transparentTarget.or(steady).select(areaOak,areaOak.add(jitter).clamp(0,1))
    coverage=leaf.select(bladeCoverage,onlyOak?float(1):coverage)
  }
  const threshold=sampleAt(screenCoordinate.xy.add(119))
  m.maskNode=m.maskNode.and(transparentTarget.not().or(coverage.greaterThan(oak?steady.select(.5,threshold):threshold)))
  m.colorNode=vec4(pigment,transparentTarget.select(1,coverage))
  m.roughnessNode=lamina.select(frontFacing.select(passLight.w,underside.w),1)
  m.specularIntensityNode=lamina.select(frontFacing.select(.54,.14),loose.lessThanEqual(0).or(warm).select(0,1))
  // Recover the upper pigment from either side and the linear transmission
  // ratio from the packed swatch. Branches have zero blade area.
  const area=far?canopy:lamina.select(1,loose.abs().mul(4).min(1))
  const through=diffuseColor.rgb.div(tint.max(.0001)).mul(passLight.rgb).mul(Math.PI)
  let pass=through.mul(area).mul(rind.w.saturate())
  if(oak){
    // Use the shadowed light supplied by the renderer. The same lobes
    // and transmission term are evaluated in the classic material.
    const gloss=passLight.w.add(bladeRelief.a.sub(.79).mul(.5)).add(bladeRelief.b.mul(.18)).clamp(.26,.7)
    const face=frontFacing.select(lamina.select(gloss,.62),underside.w)
    const intensity=lamina.select(frontFacing.select(.54,.14),frontFacing.select(.16,.05))
    const weathered=rind.z.lessThan(0).and(rind.x.greaterThan(1))
    const dry=weathered.select(bladeRelief.a.smoothstep(.35,1).mul(.13),0)
    m.roughnessNode=leaf.select(face,dry.oneMinus().mul(onlyOak?1:m.roughnessNode))
    m.specularIntensityNode=leaf.select(intensity,dry.add(onlyOak?0:m.specularIntensityNode))
    const thickness=rind.z.mul(lamina.select(bladeRelief.b.mul(1.72).add(1),bladeRelief.b.sub(bladeRelief.a.mul(.5)).mul(.56).add(.92)))
    pass=leaf.select(through.mul(vec3(...leafOptics.oak.reliefTint)).div(thickness.max(.1)),pass)
    vein=leaf.and(lamina).select(bladeRelief.b,vein)
  }
  applyLeafTransmissionNode(m,{transmittance:pass,vein})
  if(oak){
    const setup=m.setupLightingModel
    m.setupLightingModel=function(builder){
      const model=setup.call(this,builder),direct=model.direct
      model.direct=function(input,builder){
        const {lightDirection:L,lightColor}=input
        const ray=modelViewMatrix.transpose().mul(vec4(L,0)).xyz.normalize()
        const openSky=vec3(ray.x.greaterThan(0).select(detail.x,detail.y),rind.y,
          ray.z.greaterThan(0).select(detail.z,detail.w))
        const beam=openSky.dot(ray.mul(ray)).smoothstep(.04,.86)
        const lit=lightColor.mul(leaf.select(beam,1)).toVar()
        shadeBark(L,lit)
        direct.call(this,{...input,lightColor:lit},builder)
      }
      return model
    }
  }
  return m
}
