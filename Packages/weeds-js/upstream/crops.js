import * as T from 'three/webgpu'
import {identifyPlant} from './taxonomy.js'
import {pairLeaves,turnLeaves} from './leaf-spacing.js'
import {contactPose} from './contact-node.js'
export {createPlantContacts} from './contacts.js'
export {createObstacleMask} from './surface.js'
import {patternFor} from './cultivation.js'
import {windrowProfile} from './field-specialties.js'
import {standShape,standDistance} from './distance.js'
import {placedRoots,surfaceReader,fruitAmounts,fitCanopy} from './surface.js'
import {inSeason,winterLeaves,winterFruit,undergroundEnabled} from './seasons.js'
import {
  viewportSize,cameraProjectionMatrix,texture,attribute,uniform,min,vec2,vec3,float,mix,sin,cos,smoothstep,dot,normalize,abs,length,max,
  fwidth,positionGeometry,normalGeometry,transformNormalToView
} from 'three/tsl'
import {cellSeed,tileKeyFor,finite,positive,unit,fieldState,gustNode,centroid,pigment,maps,LeafMaterial,groundDetail,releaseGroundDetail,uploadPrefix} from './foliage.js'
import {plantShape,cropProfiles,understoryProfiles} from './plants.js'
import {tallGrassProfiles} from './stems.js'
import {attachClimberDetail,attachStraw,attachSunflowerDetail,attachLeafDetail,attachProduce,attachGardenLeaf,attachStorageDetail,attachPadDetail,attachPalmateDetail,attachStrapDetail} from './tissue.js'
import {wildPlantProfiles} from './species.js'
export {cropProfiles,tallGrassProfiles,understoryProfiles,wildPlantProfiles}

const tileSize=2.5
// The per-root blend extends 0.69 bands on either side of a centre
// offset by at most 0.3. Keep the two draws inside the outer thresholds.
const blendWidth=.69,blendJitter=.6
// Keep root crowns apart without simulating leaf collisions. This is the
// protected diameter in meters. Fine foliage can still interlock above it.
const rootGap={maize:.115,wheat:.017,barley:.019,rapeseed:.054,sunflower:.238,
  wildflowers:.044,hay:.032,reeds:.069,bramble:.22,nettle:.082,hollyhock:.22,sage:.118,
  potato:.173,beet:.15,rye:.021,oats:.025,flax:.025,buckwheat:.057}

// The return stroke travels across a bed more slowly than a gust.
// Height, rather than a leaf's UV, sets lag so adjacent branches stay joined.
function surge(root,u,f){
  const x=dot(root.xyz,u.flowX.xyz),z=dot(root.xyz,u.flowZ.xyz)
  const wave=sin(x.mul(1.42).add(z.mul(.75)).sub(u.time.mul(1.21)).add(f.mul(.86)))
  const eddy=sin(z.mul(2.4).sub(x.mul(.82)).sub(u.time.mul(.74)).add(f.mul(.61)))
  return wave.mul(.72).add(eddy.mul(.29)).mul(u.gusts).add(.34)
}

function cropMaterial(name,profile,u,detail,mid,close,wide,prefilter,onSlope,standAt,band,underground,fixedDistance,pattern,contactBounds,separate){
  const animal=profile.kingdom==='Animalia',rigid=animal&&!profile.flex
  const shoulder=profile.kitchen&&profile.harvest==='lift'
  const pick=profile.harvest==='pick',head=profile.harvest==='head'
  const nightshade=name==='tomato'||name==='bellPepper'
  const maize=name==='maize',rape=name==='rapeseed',flowers=name==='wildflowers'
  const wild=Object.hasOwn(wildPlantProfiles,name)
  const understory=wild||Object.hasOwn(understoryProfiles,name)
  const leafy=name==='potato'||name==='beet',blue=name==='flax',ivory=name==='buckwheat'
  const sunflower=name==='sunflower',blooming=profile.blooms||rape||blue||ivory||name==='potato'||flowers||sunflower||(wild?profile.blooms:understory&&name!=='nettle')
  const reeds=name==='reeds',hay=name==='hay'
  const root=attribute('root','vec4'),habit=attribute('habit','vec4'),zone=attribute('zone','vec4')
  const hinge=attribute('hinge','vec4'),organ=attribute('organ','vec4')
  const green=attribute('tint','vec4'),ripe=attribute('ripeTint','vec3')
  const {x:kind,y:t,z:side,w:birth}=organ
  const leaf=(name==='redClover'||profile.kitchen?kind.equal(1).or(kind.equal(9)):kind.equal(1)).select(1,0)
  const whisker=kind.equal(5).select(1,0)
  const p=root.xz
  const screen=length(u.eye.xz.sub(p))
  const altitude=max(0,u.eye.y.sub(root.y).sub(u.height))
  const range=length(vec2(screen,altitude))
  const far=smoothstep(2.2,11.5,range)
  const aerial=smoothstep(1.6,6.6,altitude)
  // Fixed produce shares one distance cutoff. Reuse its instance
  // channel for individual harvests without adding a vertex attribute.
  const end=fixedDistance?float(fixedDistance):zone.y
  const remaining=fixedDistance?u.fruit.mul(zone.y):u.fruit
  const keep=smoothstep(0,1.35,end.sub(screen))
  const extra=float(1).sub(smoothstep(detail*.53,detail,range))
  const middle=float(1).sub(smoothstep(mid*.63,mid,range))
  // A sea star's raised knobs and the skin beneath them must stay together.
  // Swap complete animal shells at the cut, without shrinking their accents.
  let level=animal?float(1):hinge.w.greaterThan(1.5).select(extra,hinge.w.greaterThan(.5).select(middle,1))
  const vigor=habit.z,individual=habit.w.sub(.5)
  const clock=u.growth.add(u.growth.mul(float(1).sub(u.growth)).mul(vigor.sub(.5).mul(.5).add(individual.mul(.29))))
  const size=root.w.mul(u.height).div(profile.height)
  // Basal leaves and petioles persist at the crown. Mowing shortens only
  // exposed scapes. The existing instance and its silhouette stay planted.
  const basal=profile.basal
  const crownLeaf=kind.equal(1)
  const cut=basal?min(1,u.cut.div(max(.0001,size.mul(profile.height)))):null
  const stage=basal?crownLeaf.select(1,mix(cut,1,clock)):clock
  const field=pattern?attribute('cultivation','vec4'):null
  const shift=vigor.sub(.5).mul(-.39).add(individual.mul(.085))
  // On a mixed plot the patch, plant and flower clocks converge at the
  // ends of the season. A fully ripe seed crop must not keep flowering.
  const window=field||profile.bloomColor||animal?min(1,min(u.ripe,u.ripe.oneMinus()).mul(4)):1
  const age=u.ripe.add((field?shift.add(field.w):shift).mul(window)).saturate()
  const stress=u.stress.mul(float(1.12).sub(vigor.mul(.32))).saturate()
  const organClock=basal?crownLeaf.or(kind.equal(0)).select(stage,cut.greaterThanEqual(1).select(1,clock)):stage
  const opening=smoothstep(birth,birth.add(.19),organClock)
  const currant=name==='redCurrant'
  let emerge=opening
  const ripenAt=pick?age.add(float(.345).sub(birth).mul(.91)):null
  if(pick){
    const flower=smoothstep(.085,.29,ripenAt).mul(float(1).sub(smoothstep(.38,.655,ripenAt)))
    const rank=birth.mul(173.7).fract().mul(.84)
    const fruit=smoothstep(.232,.541,ripenAt).mul(smoothstep(rank,rank.add(.16),remaining))
    emerge=emerge.mul(kind.equal(3).select(flower,kind.equal(4).select(fruit,1)))
  }else if(head){
    const cutPart=profile.kitchen?kind.equal(2).or(kind.equal(9)):kind.equal(2)
    emerge=emerge.mul(cutPart.select(smoothstep(.11,.725,age).mul(remaining),1))
  }else if(blooming){
    // Older, lower blooms set seed first. Age is constant for all
    // vertices attached at the same raceme joint.
    const stagger=profile.bloomColor?min(1,min(age,age.oneMinus()).mul(4)):1
    const ripeness=profile.pads?age.add(individual.mul(.43)):
      understory||profile.blooms?age.add(float(.51).sub(hinge.y.div(profile.height)).mul(.27).mul(stagger)):age
    const berry=name==='bramble',dandelion=name==='dandelion'
    const flower=smoothstep(.12,.4,ripeness).mul(float(1).sub(smoothstep(berry?.47:dandelion?.54:.69,berry?.70:dandelion?.68:.93,ripeness)))
    const pod=currant?smoothstep(.22,.42,ripeness):smoothstep(berry?.43:dandelion?.62:.56,berry?.70:dandelion?.78:.88,ripeness)
    emerge=emerge.mul(kind.equal(3).select(flower,kind.equal(4).select(pod,1)))
  }
  if(name==='redClover'){
    emerge=emerge.mul(kind.equal(9).select(smoothstep(.03,.24,clock),1))
  }
  if(understory||flowers||hay||reeds){
    // Retain the scaffold and only some of the fruit or seed clusters.
    // The rank is shared at each joint, including across LODs.
    const retain=hinge.y.mul(17.61).add(birth.mul(5.31)).fract().lessThan(pick?0:winterFruit(name))
    const bare=kind.equal(1).select(winterLeaves(name,profile),
      kind.equal(4).select(retain.select(1,0),kind.equal(3).or(kind.equal(9)).select(0,1)))
    emerge=mix(emerge,opening.mul(bare),u.winter)
    if(currant)emerge=emerge.mul(kind.equal(4).select(birth.mul(173.7).fract().lessThan(u.fruit).select(1,0),1))
  }
  if(underground)emerge=emerge.mul(kind.greaterThan(9.5).select(mix(.21,1,smoothstep(.092,.778,age)),1))
  if(sunflower)emerge=emerge.mul(kind.greaterThan(1.5).select(mix(.37,1,smoothstep(.08,.38,age)),1))
  // Awn tips gather towards the ear as they become subpixel. Keep the
  // basal attachment fixed, including during the detail-level transition.
  if(name==='barley')emerge=emerge.mul(float(1).sub(whisker.mul(t).mul(smoothstep(.86,6.35,screen)).mul(.46)))
  const anchor=profile.branched||rape||flowers||understory?attribute('anchor','vec3'):hinge.xyz
  let form=positionGeometry,surface=normalGeometry
  if(maize){
    const ripeness=u.ripe.add(individual.mul(.06)).sub(vigor.sub(.5).mul(.09))
    const dy=u.eye.y.sub(root.y).sub(root.w.mul(u.height).mul(.49))
    const fine=float(1).sub(smoothstep(close*.54,close,length(vec2(screen,dy))))
    const peel=smoothstep(.682,.99,ripeness).mul(smoothstep(.68,.92,stage)).mul(mix(.29,1,fine))
    form=positionGeometry.add(attribute('curl','vec3').mul(peel))
    surface=normalGeometry.add(attribute('curlNormal','vec3').mul(peel))
    level=hinge.w.greaterThan(2.5).select(fine,level)
  }
  if(sunflower){
    const nod=smoothstep(.62,1,age).mul(smoothstep(.68,.92,stage))
    form=positionGeometry.add(attribute('curl','vec3').mul(nod))
    surface=normalGeometry.add(attribute('curlNormal','vec3').mul(nod))
  }
  if(name==='bramble'){
    const dy=u.eye.y.sub(root.y).sub(root.w.mul(u.height).mul(.78))
    const fine=float(1).sub(smoothstep(close*.63,close,length(vec2(screen,dy))))
    level=hinge.w.greaterThan(2.5).select(fine,level)
  }
  if(flowers){
    // Cup each flower a little differently. Warp around the blade's own
    // attachment so petals, anthers and the centre stay together.
    const head=kind.equal(3).select(1,0)
    const offset=form.sub(hinge.xyz)
    const tilt=offset.x.mul(individual).add(offset.z.mul(vigor.sub(.5))).mul(.42)
    form=form.add(vec3(0,tilt.mul(head),0))
    surface=surface.sub(vec3(individual,0,vigor.sub(.5)).mul(surface.y).mul(head).mul(.42))
  }
  if(profile.lily){
    // Petals rise from the calyx, then lower their tips as they open.
    // Transform the normals with the same radial bend as the surface.
    const delta=form.xz.sub(hinge.xz),reach=length(delta)
    const fold=kind.equal(3).select(float(1).sub(emerge),0)
    const spread=float(1).sub(fold.mul(.73)),lift=fold.mul(.98)
    const xz=hinge.xz.add(delta.mul(spread))
    const face=surface.xz.sub(delta.mul(surface.y.mul(lift).div(max(.0001,reach))))
    form=vec3(xz.x,form.y.add(reach.mul(lift)),xz.y)
    surface=vec3(face.x,surface.y.mul(spread),face.y)
  }
  // Lobes along a fern blade have anchors on the open leaf. First fold
  // those lobes into the margin, then apply growth to the whole blade.
  const forest=profile.habitat==='primeval'
  const axial=forest||wild&&!!profile.harvest
  let pos=axial?mix(hinge.xyz,mix(anchor,form,level),emerge):mix(anchor,mix(hinge.xyz,form,emerge),level)
  if(underground&&!axial)pos=kind.greaterThan(9.5).select(mix(hinge.xyz,mix(anchor,form,level),emerge),pos)
  if(profile.harvest==='cut')pos=pos.mul(kind.equal(9).select(1,remaining))
  let motion=level
  if(standAt){
    // Gently narrow both layers around their attachments. Stagger the
    // change by plant, so a moving camera never crosses a line of pops.
    const d=range.add(individual.mul(band*blendJitter))
    // A single smoothstep on each width keeps thick fruit from pulsing
    // inward at the midpoint. The end positions are still exact.
    const blend=profile.harvest?d.sub(standAt-band*blendWidth).div(2*band*blendWidth).saturate():
      smoothstep(standAt-band*blendWidth,standAt+band*blendWidth,d)
    // A broad leaf loses projected area on two axes at once. Let the
    // new fan fill its footprint before the old one closes to the stem.
    const handoff=name==='butterbur'?.526:name==='giantHorsetail'?.638:
      name==='tomato'||name==='carrot'?.684:name==='bellPepper'||name==='bean'?.609:
      profile.harvest?(profile.woody&&name!=='fig'?.736:.531):forest?.773:.84
    const width=hinge.w.lessThan(0).select(smoothstep(0,handoff,blend),float(1).sub(smoothstep(1-handoff,1,blend)))
    if(axial){
      pos=mix(hinge.xyz,pos,width)
      motion=level.mul(width)
    }else{
      const lateral=mix(hinge.xz,pos.xz,width)
      pos=vec3(lateral.x,pos.y,lateral.y)
    }
  }
  // A trailing shoot is exposed to the sky even below the soil line.
  const f=(profile.hanging?length(pos):pos.y).div(profile.height).saturate()
  // A stake and its old wood never shrink. Only the shoots follow the clock.
  const height=profile.stake?size:size.mul(stage).mul(float(1).sub(stress.mul(.09)))
  const open=profile.stake?float(1):mix(.25,1,smoothstep(0,.64,stage))
  const baseWidth=keep.mul(size).mul(open)
  let width=baseWidth.mul(individual.mul(.35).add(1))
    .mul(far.mul(profile.spread??(maize||sunflower?.20:reeds?.37:flowers?.52:hay?.79:rape?.82:1.3)).add(1))
  // A second falloff beyond the normal field envelope lets sparse,
  // broad silhouettes cover the horizon without adding a draw pass.
  if(animal)width=baseWidth
  else if(wide)width=width.mul(smoothstep(20,50,screen).mul(.64).add(1))
  const rotate=v=>vec2(v.x.mul(habit.x).sub(v.y.mul(habit.y)),v.x.mul(habit.y).add(v.y.mul(habit.x)))
  let gust=rigid?float(0):profile.submerged?surge(root,u,f):gustNode(root,u,individual.mul(.07).add(maize?.28:rape?.18:.24),maize||sunflower?.70:reeds?.47:hay?.74:flowers?.55:rape?.63:.36)
  // Phase follows the attachment on the oral disc. Every cross-section
  // of one tentacle drifts together, with a different lag at each tip.
  if(name==='seaAnemone'){
    const pulse=sin(dot(hinge.xz,vec2(57,36)).add(u.time.mul(1.86)).sub(f.mul(2.4)))
    gust=gust.add(pulse.mul(.36).mul(u.gusts)).mul(smoothstep(.25,.87,f))
  }
  const wind=u.wind.mul(zone.x)
  const delta=p.sub(u.contact),r=length(delta)
  const push=float(1).sub(smoothstep(.02,u.radius,r)).mul(u.press)
  const force=u.direction.mul(gust.mul(wind).mul(profile.flex).mul(mix(.36,1,stage)))
  const naturalLean=profile.floating?vec2(0):onSlope?vec2(individual,habit.z.sub(.5)).mul(.094):zone.zw
  const load=force.add(naturalLean).add(delta.div(max(r,.04)).mul(push.mul(maize||sunflower?.53:reeds?.84:1.25)))
  let bend=rigid?vec2(0):load.div(float(1).add(dot(load,load).mul(.55)))
  // Staked shoots grip the pole. Only the free ends sweep through the wind.
  const support=profile.pole??profile.stake
  if(support)bend=bend.mul(smoothstep(support,.193,length(pos.xz)))
  // A cantilever profile keeps the stem planted. Extra movement starts at
  // the leaf attachment, so gusts don't detach grain, silks or flowers.
  const wave=sin(u.time.mul(3.54).add(habit.w.mul(6.28)).add(birth.mul(13)).sub(t.mul(2.4)))
  const blade=t.mul(t).mul(leaf).mul(emerge).mul(motion).mul(profile.leafLoad??(basal?.12:1))
  const droop=profile.submerged?float(0):blade.mul(stress.mul(.082).add(u.wet.mul(.025))
    .add(wave.mul(wind.clamp(-1,1)).mul(u.gusts).mul(.031).mul(float(1).sub(far))))
  const lateral=rotate(pos.xz)
  let radial=lateral.mul(width)
  let y=pos.y.mul(height)
  let rotated=rotate(surface.xz),up=surface.y
  // Rotate a whole cross section around a low hinge. The precomputed
  // horizontal sine vector and cosine rotate normals without another
  // sample or trigonometric operation, including for the shadow pass.
  if(pattern?.lodging){
    const sine=field.xy,cosine=field.z
    const base=height.mul(profile.height*.073)
    const bent=max(0,y.sub(base)),weight=smoothstep(.04,.29,f)
    const across=dot(radial,sine)
    const projected=dot(rotated,sine)
    radial=radial.add(sine.mul(bent.sub(across.mul(weight).div(cosine.add(1)))))
    y=max(y.mul(.068),y.add(bent.mul(cosine.sub(1))).sub(across.mul(weight)))
    rotated=rotated.add(sine.mul(up.sub(projected.div(cosine.add(1)))).mul(weight))
    up=up.add(up.mul(cosine.sub(1)).sub(projected).mul(weight))
    bend=bend.mul(cosine)
  }
  if(profile.cereal){
    // Grain weight increases late in the season, including after rain.
    // Continue the bend through the neck with zero slope at its base.
    const tip=max(0,f.sub(.48))
    const pull=smoothstep(.43,.96,age).mul(u.wet.mul(.056).add(.085)).mul(tip)
    const axis=habit.xy
    radial=radial.add(axis.mul(y.mul(pull).mul(tip)))
    up=up.sub(dot(rotated,axis).mul(pull).mul(1.7))
  }
  const footprint=keep.mul(float(2).sub(keep))
  let xz=p.add(radial).add(bend.mul(y.mul(f).mul(footprint)))
  if(profile.drift){
    const glide=sin(u.time.mul(.49).add(habit.w.mul(6.28))).mul(profile.drift).mul(wind.clamp(-1,1))
    xz=xz.add(u.direction.mul(glide))
  }
  const shorten=dot(bend,bend).mul(f.mul(f)).mul(.59)
  // With terrain normals the last two instance channels carry the slope.
  // Lower blades follow the surface. The upper canopy still grows upright.
  const skirt=onSlope?profile.bottom?float(1):float(1).sub(smoothstep(.15,.55,f)):null
  const incline=onSlope?zone.zw.clamp(-1,1):null
  // Widening a distant silhouette must not raise it through the water.
  const lift=onSlope?dot(profile.submerged?lateral.mul(baseWidth):radial,incline).mul(skirt):0
  const vertical=profile.floating?pos.y.mul(size).mul(stage):
    y.mul(float(1).sub(shorten)).sub(droop.mul(size).mul(profile.height).mul(stage)).add(lift)
  const m=new LeafMaterial({side:T.DoubleSide})
  m.positionNode=vec3(xz.x,root.y.add(vertical),xz.y)
  if(separate)m.positionNode=turnLeaves(m.positionNode,root,range,u.eye,leaf,t,detail)
  if(contactBounds)m.positionNode=contactPose(u.contacts,m.positionNode,root,onSlope?zone.zw:null,size,contactBounds)

  const slope=bend.mul(f.mul(1.45))
  let n=rotated.add(slope.mul(up))
  if(onSlope)n=n.sub(incline.mul(skirt).mul(up))
  const ny=up.sub(dot(rotated,slope))
  const blend=mix(forest?.117:maize||sunflower?.24:rape?.46:.53,forest?.88:1.76,far).add(kind.equal(5).select(.85,0))
  const liftNormal=animal?mix(.09,.68,far):shoulder?kind.equal(2).or(kind.greaterThan(9.5)).select(.14,blend):pick||currant?kind.equal(4).select(mix(.035,blend,far),blend):
    head?kind.equal(2).select(.11,blend):underground?kind.greaterThan(9.5).select(.04,blend):blend
  // Use one projected footprint for pigment and light. The narrow edges
  // of bearded ears otherwise alternate between two unrelated face normals
  // while sliding through a pixel. Follow the wind at canopy scale.
  let footprintFilter
  if(prefilter&&(rape||ivory||profile.cereal||profile.bloomColor||name==='stubble')){
    const px=viewportSize.y.mul(cameraProjectionMatrix.element(1).y).mul(.5).mul(size)
    const depth=mix(range,1,cameraProjectionMatrix.element(3).w)
    const bearded=name==='barley'||name==='einkorn'||name==='triticale'||name==='rye'
    footprintFilter=smoothstep(px.mul(bearded?.00059:.00082),px.mul(bearded?.00267:.00385),depth)
  }
  const grainFilter=prefilter&&profile.cereal?footprintFilter.mul(smoothstep(.39,.89,f)):null
  let normal=vec3(n.x,ny.add(liftNormal),n.y)
  if(grainFilter)normal=mix(normal,vec3(slope.x.negate(),1.15,slope.y.negate()),grainFilter.mul(kind.equal(2).select(.41,.78)))
  m.normalNode=normalize(centroid(transformNormalToView(normal)))
  // Lower leaves cure first. The ears and upper leaves retain independent
  // pigment, while wetness only changes the surface film.
  const edge=abs(side)
  const low=float(1).sub(f)
  const drying=stress.mul(low.mul(.31).add(.63).add(edge.mul(.15)))
  const ripen=smoothstep(maize?.61:leafy?.74:blooming||wild?.71:reeds?.54:hay?.28:.22,maize?1.12:leafy?1.19:blooming||wild||reeds?1.02:.86,age.add(low.mul(.11)))
    .mul(smoothstep(.12,.82,stage))
  let amber=animal?age:mix(wild&&profile.harvest?ripen.mul(.26):ripen,1,max(drying.saturate(),u.autumn.mul(profile.evergreen?.44:1)))
  if(name==='hops')amber=leaf.equal(1).select(amber.mul(.41),amber)
  if(pick){
    const flush=nightshade?ripenAt.add(t.sub(.43).mul(.102)):ripenAt
    amber=kind.equal(4).select(smoothstep(.514,.826,flush),amber)
  }
  if(head)amber=kind.equal(2).select(smoothstep(.25,.85,age),amber)
  if(underground||shoulder){
    const skin=shoulder?kind.equal(2).or(kind.greaterThan(9.5)):kind.greaterThan(9.5)
    amber=skin.select(smoothstep(.23,.82,age),amber)
  }
  // Upper leaves get sky light. A spike rising through its neighbors also
  // picks up direct sun, while a folded stalk drops into the cooler canopy.
  const tall=f.mul(float(1).sub(shorten)).mul(individual.mul(.105).add(1))
  const exposure=profile.floating?float(.95):smoothstep(.08,1.02,tall)
  const broadleaf=understory||leafy||profile.blooms
  const crown=smoothstep(maize||sunflower||reeds?.48:broadleaf?.29:flowers?.49:rape?.63:.73,
    maize||sunflower?1.04:broadleaf?.87:flowers?.82:1.02,tall)
  const mass=max(max(far,aerial),smoothstep(.75,4.25,screen).mul(maize?.05:rape?.31:.37))
  const openingSky=profile.floating?float(.96):basal?mix(.69,1,exposure):mix(mix(broadleaf?.33:.16,1,exposure).mul(crown.mul(.43).add(.65)),.98,mass.mul(.89))
  const sunAccess=profile.floating?float(.91):mix(basal?crown.mul(.35).add(.68):crown.mul(.74).add(.29),.94,mass.mul(.81)).mul(push.mul(-.53).add(1))

  const wet=u.wet.mul(exposure.mul(.43).add(.57)).mul(vigor.mul(.20).add(.8))
  const ear=maize?kind.greaterThan(5.5).select(float(1).sub(smoothstep(.93,3.8,screen).mul(.89)),0):float(0)
  const occ=mix(openingSky,.88,ear).mul(smoothstep(.055,.91,vigor).mul(.61).add(.56)).mul(float(1).sub(push.mul(.42)))
  const variation=individual.mul(.15).add(1).mul(float(1).sub(whisker.mul(.12)))
  let tint=mix(green.rgb,ripe,amber)
  if(nightshade||name==='pumpkin'){
    // A warm flush between green and red keeps ripening skins golden.
    const transition=amber.mul(amber.oneMinus()).mul(max(0,ripe.r.sub(green.r)))
    tint=tint.add((nightshade?vec3(2.694,.277,-.024):vec3(1.48,.614,-.061)).mul(transition).mul(kind.equal(4).select(1,0)))
  }
  if(!animal)tint=tint.mul(mix(vec3(.83,.94,1.18),vec3(1),mix(crown,1,mass)))
  if(rape){
    // Reflected flower color on upper pedicels softens the transition
    // between yellow petals and the green structure immediately below.
    const bloom=smoothstep(.12,.4,age).mul(float(1).sub(smoothstep(.69,.93,age)))
    const bounce=bloom.mul(crown).mul(smoothstep(.57,.85,stage))
    tint=mix(tint,vec3(.69,.53,.058),bounce.mul(kind.equal(3).select(.12,.31)))
  }
  if(broadleaf&&!animal){
    const flush=smoothstep(.14,.86,vigor.add(tall.mul(.26)))
    const foliage=mix(vec3(1,.90,.70),vec3(.78,1.10,1.01),flush)
    tint=tint.mul(mix(vec3(1),foliage,leaf))
    if(currant){
      const ripeLevel=smoothstep(.38,.85,age.add(float(.37).sub(birth).mul(.89)))
      tint=kind.equal(4).select(mix(green.rgb,ripe,ripeLevel),tint)
    }
    if(name==='bramble'){
      const berry=kind.equal(4)
      const dark=smoothstep(.61,.95,age.add(t.mul(.055)))
      tint=berry.select(mix(green.rgb,ripe,dark),tint)
    }
  }
  // Average small, bright organs toward their own stand as their projected
  // width approaches a pixel. Use the actual viewport and lens so a
  // magnified study holds its colour without a temporal history buffer.
  if(footprintFilter){
    const opening=rape||ivory||profile.bloomColor
    const group=footprintFilter.mul(profile.bloomColor?.49:opening?.7:profile.cereal?.79:.67)
    let mean=mix(pigment(0x91aa52),pigment(name==='barley'?0xd4aa62:name==='rye'?0xb78a48:profile.gold),amber)
    if(opening){
      const cover=smoothstep(.12,.4,age).mul(float(1).sub(smoothstep(.69,.93,age)))
      const seed=mix(pigment(0x61843e),pigment(0x9b803d),amber)
      mean=mix(seed,pigment(profile.bloomColor??(rape?0xe9c425:0xe9dacb)),cover.mul(rape?.65:.43))
    }
    tint=mix(tint,mean,group.mul(exposure).mul(profile.cereal?kind.equal(2).select(.76,1):1))
  }
  if(profile.pads)tint=tint.mul(kind.equal(3).select(.79,1))
  if(basal)tint=tint.mul(mix(vec3(1),vec3(1.48,1.24,.91),leaf))
  // A fruit hangs outside the canopy. A light probe based on height
  // alone would bury a low tomato or a strawberry in the root shadow.
  const exposed=pick?kind.equal(4).or(kind.equal(3)):head?kind.equal(2):null
  const access=exposed?exposed.select(sunAccess.mul(.51).add(.49),sunAccess):sunAccess
  const occlusion=exposed?exposed.select(occ.mul(.52).add(.431),occ):occ
  const bulb=shoulder?kind.equal(2).or(kind.greaterThan(9.5)):null
  if(shoulder){
    // One skin crosses the cut plane. Blend its illumination by depth
    // instead of changing it abruptly where the storage mesh starts.
    const depthFade=smoothstep(-.16,.11,pos.y)
    tint=bulb.select(mix(green.rgb,ripe,amber).mul(mix(1.07,.75,depthFade)),tint)
  }else if(underground){
    const skin=mix(green.rgb,ripe,amber).mul(mix(2.63,1.92,mass))
    tint=kind.greaterThan(9.5).select(skin,tint)
  }
  let brightness=(shoulder?bulb.select(.91,occlusion):occlusion).mul(variation)
  if(grainFilter){
    const average=mix(.43,.88,vigor).sub(whisker.mul(.16)).add(kind.equal(2).select(.136,0))
    brightness=mix(brightness,average,grainFilter.mul(.52))
  }
  if(animal)brightness=variation.mul(exposure.mul(.31).add(profile.bottom?.81:.72))
  const albedo=tint.mul(brightness).mul(float(1).sub(wet.mul(.30)))
  const uv=centroid(vec3(side,t,maize?leaf.add(kind.equal(6).select(.69,0)):leaf))
  const rib=float(1).sub(smoothstep(.015,.14,abs(uv.x)))
  const filter=float(1).sub(smoothstep(.15,.83,fwidth(uv.x)))
  let detailColor=rib.mul(maize?.41:.20).add(abs(uv.x).mul(.095))
  if(maize){
    const fibers=cos(uv.x.mul(41).add(uv.y.mul(2))).mul(.042)
    detailColor=detailColor.add(fibers.mul(float(1).sub(smoothstep(.023,.078,fwidth(uv.x)))))
  }
  m.colorNode=animal?centroid(albedo):centroid(albedo).mul(detailColor.mul(filter).mul(uv.z).add(1))
  if(name==='windrow')attachStraw(m,xz)
  if(sunflower)attachSunflowerDetail(m,organ,age,stage)
  let skin
  if(name==='stakeVine')attachClimberDetail(m,organ,true)
  else if(pick)skin=attachProduce(m,organ,name)
  else if(profile.pads&&name!=='pondweed')attachPadDetail(m,organ)
  else if(name==='beetroot'||name==='cabbage'||profile.gardenLeaf)attachGardenLeaf(m,organ,
    ['savoy','redCabbage','kale'].includes(name)?'cabbage':name)
  else if(name==='hartsTongue')attachStrapDetail(m,organ)
  else if(name==='butterbur')attachPalmateDetail(m,organ)
  else if(!animal&&(understory||leafy||ivory||blue||profile.blooms))attachLeafDetail(m,organ)
  if(underground)attachStorageDetail(m,organ)
  if(name==='hollyhock'){
    const throat=centroid(vec2(t,kind.equal(3).and(green.w.greaterThan(.7)).select(1,0)))
    const depth=float(1).sub(smoothstep(.07,.55,throat.x)).mul(throat.y)
    m.colorNode=m.colorNode.mul(mix(vec3(1),vec3(.46,.13,.24),depth))
  }
  const thin=green.w.mul(mix(.28,.99,crown)).mul(float(1).sub(stress.mul(.33)))
  const film=profile.floating?wet.mul(.62).add(.31):pick?kind.equal(4).select(mix(profile.fruitGloss,1,wet),wet):currant?kind.equal(4).select(wet.mul(.18).add(.81),wet):
    name==='bramble'?kind.equal(4).select(wet.mul(.4).add(.56),wet):wet
  const light=animal?mix(.76,1,crown):shoulder?bulb.select(.96,access):underground?kind.greaterThan(9.5).select(.998,access):access
  const finish=shoulder?bulb.select(wet.mul(.52).add(.156),film):underground?kind.greaterThan(9.5).select(wet.mul(.52).add(.156),film):film
  const glossFade=grainFilter?max(far.mul(.68),grainFilter.mul(.81)):far.mul(.68)
  let tissue=kind.equal(1).or(kind.equal(2)).or(kind.equal(3)).or(kind.equal(9))
  if(maize)tissue=tissue.or(kind.equal(6))
  m.surface(animal?0:tissue.select(thin,0),mix(light,.86,ear),far.mul(.36),finish.mul(float(1).sub(glossFade)),
    {u,species:name,skin,petal:kind.equal(3),evergreen:profile.evergreen,vein:rib.mul(filter).mul(uv.z)})
  m.fieldNode=maps(u,gust.mul(wind),vigor,push,wet,stress,age)
  return m
}

function rowCover(profile,u,xz,spacing){
  const age=u.ripe.add(u.stress.mul(.53))
  const pattern=sin(xz.y.mul(1.22).add(sin(xz.x.mul(.73)))).mul(.18).add(.81)
  const slope=cos(xz.y.mul(.54).add(xz.x.mul(1.10))).mul(.08).add(.93)
  const far=smoothstep(3,14,length(xz.sub(u.eye.xz)))
  const late=profile.spread!=null&&!profile.cereal||profile===tallGrassProfiles.reeds||profile===cropProfiles.maize||profile===cropProfiles.rapeseed||profile===cropProfiles.sunflower
  let tint=mix(pigment(profile.green),pigment(profile.gold),
    smoothstep(late?.58:.19,late?1.03:.86,age.add(pattern.sub(.81).mul(.42))))
  if(profile.bloomColor||profile===cropProfiles.rapeseed||profile===cropProfiles.sunflower||profile===cropProfiles.flax||profile===cropProfiles.buckwheat){
    const flower=smoothstep(.15,.43,u.ripe).mul(float(1).sub(smoothstep(.72,.93,u.ripe)))
    const color=profile.bloomColor??(profile===cropProfiles.flax?0x7797f2:profile===cropProfiles.buckwheat?0xffefdf:0xe4c229)
    tint=mix(tint,pigment(color),flower.mul(far).mul(profile===cropProfiles.rapeseed?.42:.17))
  }
  const cover=smoothstep(0,.84,u.growth).mul(far.mul(.43).add(profile.blooms?.372:.51))
  const low=profile===cropProfiles.potato||profile===cropProfiles.beet
  const crop=mix(pigment(profile.earth),tint,cover)
  const rows=cos(xz.x.mul(2*Math.PI/spacing)).mul(-.095).add(.90)
  const lift=far.mul(.50).add(.48).mul(float(1).sub(u.wet.mul(.32)))
  if(low){
    // Raised beds read as soil between the crowns. The receiving
    // surface takes on the canopy colour only at a distance.
    const earth=mix(pigment(0x826145),pigment(0x3f301d),smoothstep(.83,.986,rows))
    const color=mix(earth,tint,far.mul(cover).mul(.64))
    return centroid(color.mul(pattern).mul(slope).mul(float(1).sub(u.wet.mul(.42))))
  }
  return centroid(crop.mul(pattern).mul(slope).mul(spacing>.55?rows:1).mul(lift))
}

// The row and plant number own all random traits. A tile is just a streaming
// unit. Moving the camera or hiding rows never changes a surviving stalk.
export function createCrop(options={}){
  const species=options.species??'wheat'
  if(wildPlantProfiles[species]?.harvest)return createWildPlant(options)
  if(!Object.hasOwn(cropProfiles,species))throw new RangeError('Unknown crop')
  return createStand(species,cropProfiles[species],options)
}

// An option that is passed as undefined keeps the default, like one that is left out.
function preset(defaults,options){
  const all={...defaults,...options}
  for(const key in defaults)if(all[key]===undefined)all[key]=defaults[key]
  return all
}

// Windrows use the same streaming and weather contract as the stalks.
export function createWindrows(options={}){
  return createStand('windrow',windrowProfile,{...options,jitter:0,heightVariation:.092,density:1})
}

const wildProfile={height:.72,rowSpacing:.191,spacing:.197,flex:.37,detail:4,mid:8,
  earth:0x493622,green:0x507539,gold:0xb79a4d}
export function createWildflowers(options={}){
  return createStand('wildflowers',wildProfile,preset({heightVariation:.23,jitter:1,maturity:.5},options))
}

export function createTallGrass(options={}){
  const species=options.species??'hay'
  if(!Object.hasOwn(tallGrassProfiles,species))throw new RangeError('Unknown tall grass')
  return createStand(species,tallGrassProfiles[species],preset({heightVariation:.24,jitter:1,maturity:.5},options))
}

export function createUnderstory(options={}){
  const species=options.species??'bramble'
  if(!Object.hasOwn(understoryProfiles,species))throw new RangeError('Unknown understory plant')
  return createStand(species,understoryProfiles[species],preset({heightVariation:.21,jitter:1,maturity:.49},options))
}

export function createWildPlant(options={}){
  const species=options.species??'dandelion'
  if(!Object.hasOwn(wildPlantProfiles,species))throw new RangeError('Unknown wild plant')
  const profile=wildPlantProfiles[species]
  const reduced=profile.harvest||profile.submerged||['pond','shallows','hayfield','bulbs','window','dried','spring','floating','bank','border','scrub','primeval'].includes(profile.habitat)
  const standAt=reduced?standDistance(profile,options.quality):false
  return createStand(species,profile,preset({heightVariation:profile.basal?.125:.18,jitter:1,
    maturity:profile.harvest?.79:.46,standAt,distance:profile.basal&&profile.habitat==='pasture'?7.5:profile.habitat==='wall'?9:17},options))
}

function createStand(species,profile,options){
  const understory=Object.hasOwn(understoryProfiles,species)||Object.hasOwn(wildPlantProfiles,species)
  const flowers=species==='wildflowers'
  const reeds=species==='reeds',hay=species==='hay',natural=flowers||reeds||hay||understory
  const mixAt=flowers?options.mixAt:null
  const cattailAt=reeds?options.cattailAt:null
  const surface=surfaceReader(options.surfaceAt)
  const underground=undergroundEnabled(profile,options.underground)
  const lift=profile.harvest==='lift'
  const vigorAt=options.vigorAt
  const {
    seed=713,extent=18,distance=22,quality=1,density=1,
    heightAt,densityAt,heightScaleAt,windExposureAt,windDirection=[.93,.36],
    heightVariation=.16,jitter=.6,receiveShadow=true,castShadow=false,growth=1
  }=options
  const windrow=species==='windrow'
  const tied=species==='hops'&&options.trainingLines
  const pattern=patternFor(options.cultivation,seed,extent,tied)
  if(pattern&&(options.roots!=null||understory))throw new RangeError('Cultivation requires a sown field')
  const stride=pattern?16:12
  const sample={}
  const row=positive(options.rowSpacing??profile.rowSpacing,'rowSpacing')
  const pitch=positive(options.spacing??profile.spacing,'spacing')/positive(density,'density')
  const height=positive(options.height??profile.height,'height')
  const space=finite(options.clearance??profile.clearance??profile.rootGap??rootGap[species],'clearance')
  if(space<0)throw new RangeError('clearance must be nonnegative')
  // Adjacent cells each reserve half of the same gap. The per-axis
  // constants are computed once. No hash grid or extra lookup per stalk.
  const clearance=Math.min(space,Math.min(row,pitch)*.94)
  const broadcast=pattern?.sowing==='broadcast'
  const scatterAmount=broadcast?(options.jitter??1):jitter
  const swayX=tied?0:Math.min(row*(natural||broadcast?.97:.49),row-clearance)*scatterAmount
  const swayZ=(pitch-clearance)*scatterAmount
  // Shift each line of lily sites as a whole. Its internal spacing and
  // the clearance across lines survive, even when a tile is replanted.
  const rowEnd=tied?Math.floor(extent/pitch):0
  const shift=profile.lily?clearance*.87*jitter:0
  const rootX=(i,h,j)=>Math.fround((i+.5)*row+swayX*((h&1023)/1023-.5)+
    (windrow?.294*Math.sin(j*pitch*.412+i*.67)+.087*Math.sin(j*pitch*1.43):0)+
    (shift?shift*((cellSeed(seed^0x21a70a51,0,j)>>>16)/65536-.5):0))
  const rootZ=(j,h)=>Math.fround((j+.5)*pitch+swayZ*(((h>>>10)&1023)/1023-.5))
  finite(seed,'seed')
  positive(extent,'extent')
  positive(distance,'distance')
  unit(jitter,'jitter')
  unit(heightVariation,'heightVariation')
  unit(growth,'growth')
  for(const [key,fn] of Object.entries({heightAt,densityAt,heightScaleAt,windExposureAt,mixAt,cattailAt,vigorAt})){
    if(fn!=null&&typeof fn!=='function')throw new TypeError(key+' must be a function')
  }
  const maize=species==='maize',rape=species==='rapeseed',sunflower=species==='sunflower'
  const group=new T.Group()
  if(!flowers&&!windrow&&!reeds)identifyPlant(group,species)
  group.name=profile.kingdom==='Animalia'?'Reef animal · '+species:understory?'Understory · '+species:flowers?'Wildflowers':reeds?'Reed bed':hay?'Hay meadow':'Crop · '+species
  const state=fieldState(group,windDirection,height,{...options,maturity:options.maturity??.60})
  const {u,setConditions}=state
  u.growth.value=growth
  function cutHeight(value){
    if(finite(value,'cutHeight')<0)throw new RangeError('cutHeight must be nonnegative')
    return value
  }
  if(profile.basal)u.cut=uniform(cutHeight(options.cutHeight??profile.cutHeight??.022))
  const ultra=quality===2
  const detail=profile.detail*(ultra?1.42:quality?1:.66),mid=profile.mid*(ultra?1.23:quality?1:.76)
  // Reef close-ups are opt-in. The radius is in metres at nominal size,
  // and a large colony can fill the lens from a little farther away.
  const inspect=profile.kingdom==='Animalia'&&options.macroAt!=null&&options.macroAt!==false&&options.macroAt!==0
  const close=inspect?positive(options.macroAt,'macroAt'):
    maize?(ultra?2.95:quality?1.82:1.16):species==='bramble'?(ultra?3.1:quality?1.94:1.46):0
  const focusHeight=inspect?.54:maize?.49:.78
  const wide=distance>22
  const fixed=options.roots==null?null:placedRoots(options.roots,options,3,distance,profile.submerged)
  const underwater=fixed&&profile.submerged
  const onSlope=!profile.floating&&(fixed?fixed.sloped:!!surface)
  if(underwater)fitCanopy(options.roots,fixed.array,height)
  const amounts=fixed&&profile.harvest?fruitAmounts(options.roots):null
  const standAt=options.standAt==null||options.standAt===false?0:positive(options.standAt,'standAt')
  if(standAt&&!understory)throw new RangeError('standAt requires a wild or understory species')
  const band=Math.min(1.45,standAt*.2)
  const reduced=standAt&&standAt-band<distance
  const outer=(standAt+band)**2,inner=(standAt-band)**2
  const stagger=profile.habitat==='primeval'||profile.harvest||profile.submerged?band*blendJitter:0
  const overlap=stagger?band*blendWidth+.001:band
  const shapeSeed=(understory||fixed)&&profile.harvest?options.seed??0:0
  const templates=Array.from({length:3},(_,i)=>plantShape(species,i,shapeSeed,false,underground,tied))
  const silhouettes=reduced?templates.map((t,i)=>standShape(species,profile,t,i,shapeSeed,underground)):[]
  const side=tileSize,limit=Math.ceil(extent/side)
  const cols=Math.ceil(side/row)+1,rows=Math.ceil(side/pitch)+1
  const area=fixed?0:cols*rows
  const retention=quality?1:profile.retention??(maize||sunflower?.87:.65)
  const floor=profile.floor??(maize||sunflower?.43:reeds?.36:flowers?.44:hay?.21:rape?.27:.185)
  const thin=profile.thin??(maize||sunflower?.060:reeds?.084:flowers?.046:hay?.13:rape?.146:.173)
  const scatter=new Float32Array(area*stride),order=[]
  const colors=species==='hollyhock'
  const families=mixAt||reeds||colors?new Uint8Array(area):null
  const active=new Map(),free=[],pages=[]
  const tileKey=tileKeyFor(limit)
  const frustum=new T.Frustum(),clip=new T.Matrix4(),previous=new T.Matrix4()
  const probe=new T.Vector3(),box=new T.Box3(),activePlanes=frustum.planes.slice()
  let ax,az,groundMap,valid=false,disposed=false

  // Each plant fits inside a vertical cylinder. Bound the combination of
  // model width and full deflection at each vertex, including the hinge.
  // The maximum of v/(1+.55*v²) is 1/(2*sqrt(.55)), independent of gusts.
  let radius=0,top=0,bottom=0
  for(const {attributes:{position,hinge}} of [...templates,...silhouettes]){
    for(const a of [position,hinge])for(let i=0;i<a.count;i++){
      const y=a.getY(i),r=Math.hypot(a.getX(i),a.getZ(i))
      const w=(wide?1.64:1)*1.175*(profile.spread!=null?1+profile.spread:maize||sunflower?1.20:reeds?1.37:flowers?1.52:hay?1.79:rape?1.82:2.3)
      radius=Math.max(radius,w*r+.675*Math.max(0,y)*T.MathUtils.clamp(y/profile.height,0,1))
      top=Math.max(top,y)
      bottom=Math.min(bottom,y)
    }
  }
  if(pattern?.lodging){
    radius+=top
    top+=profile.height*.24
  }else if(profile.cereal)radius+=profile.height*.05
  top+=profile.height*.034
  bottom-=profile.height*.14
  if(onSlope){top+=radius*1.415;bottom-=radius*1.415}
  if(profile.drift)radius+=profile.drift
  const contactBounds=u.contacts&&profile.kingdom!=='Animalia'&&!profile.floating&&!profile.pole&&!profile.stake&&!tied&&!windrow&&!underground?
    {radius,top,bottom,reach:Math.hypot(radius,Math.max(top,-bottom))}:null
  const separate=options.leafSeparation===true&&profile.kingdom!=='Animalia'&&!profile.cereal&&!profile.floating&&!windrow&&!tied&&!reeds&&!hay&&!flowers
  const shade=pairs=>cropMaterial(species,profile,u,detail,mid,close,wide,options.prefilter!==false,
    onSlope,reduced?standAt:0,band,underground,amounts&&!lift?distance:0,pattern,contactBounds,pairs)
  const material=shade(false),closeMaterial=separate?shade(true):null

  // Gather visible stalks in fixed pages per silhouette and detail tier.
  // Wind, contact, light and growth never re-upload the instance stream.
  let macro=false,inspectionPass=1
  const batches=templates.map(template=>template.ranges.map((range,level)=>({template,level,range,pool:[],pageIndex:0})))
  if(inspect)batches.forEach((levels,id)=>levels.push({id,level:3,pool:[],pageIndex:0}))
  const distant=silhouettes.map(template=>({template,level:-1,range:template.ranges[0],pool:[],pageIndex:0}))
  // A fixed layout cannot fill more slots in one draw than there are
  // roots of that variant, including during a detail transition.
  let pageSize
  if(fixed){
    const sizes=[0,0,0]
    fixed.bounds=new T.Box3()
    fixed.reach=0
    for(let i=0;i<fixed.count*12;i+=12){
      sizes[fixed.families[i/12]]++
      fixed.bounds.expandByPoint(probe.fromArray(fixed.array,i))
      fixed.reach=Math.max(fixed.reach,underwater?(options.roots[i/12].scale??1):fixed.array[i+3])
    }
    pageSize=Math.min(2048,Math.max(1,...sizes))
    if(separate)pairLeaves([fixed],stride,1.05)
    active.set('placed',fixed)
  }else pageSize=T.MathUtils.clamp(2**Math.ceil(Math.log2(area*3)),128,2048)
  function setRange(geometry,batch){
    const start=batch.level>=2?batch.template.nearOffset:0
    geometry.setDrawRange(start,batch.level===3&&!inspect&&!macro?batch.template.ranges[2]:batch.range)
  }
  function showMacro(){
    // Before the earliest husk can open, omit the microgeometry entirely.
    // Site and stalk variation add at most .075 maturity and .099 growth.
    const enabled=maize?u.ripe.value>.60&&u.growth.value>.58:
      u.ripe.value>.17&&u.growth.value>.40
    if(enabled===macro)return
    macro=enabled
    for(const variant of batches)for(const page of variant[3].pool)setRange(page.geometry,variant[3])
  }
  function allocate(batch){
    if(!batch.template){
      // Material and instance layout stay shared. A variant only gets
      // its large shell when a visible root first enters this band.
      batch.template=plantShape(species,batch.id,shapeSeed,false,false,false,true)
      batch.range=batch.template.ranges[2]
    }
    const geometry=new T.InstancedBufferGeometry()
    const {attributes,index}=batch.template
    for(const [name,attr] of Object.entries(attributes))geometry.setAttribute(name,attr)
    geometry.setIndex(index)
    setRange(geometry,batch)
    const paired=separate&&batch.level>=2
    const width=paired?stride+4:stride
    const data=new T.InstancedInterleavedBuffer(new Float32Array(pageSize*width),width)
    data.setUsage(T.DynamicDrawUsage)
    for(const [i,name] of ['root','habit','zone'].entries()){
      geometry.setAttribute(name,new T.InterleavedBufferAttribute(data,4,i*4))
    }
    if(pattern)geometry.setAttribute('cultivation',new T.InterleavedBufferAttribute(data,4,12))
    if(paired)geometry.setAttribute('leafPair',new T.InterleavedBufferAttribute(data,4,stride))
    geometry.boundingBox=new T.Box3()
    geometry.boundingSphere=new T.Sphere()
    const mesh=new T.Mesh(geometry,paired?closeMaterial:material)
    // Each flower or reed batch has its own identity within a mixed stand.
    const variant=batch.id??templates.indexOf(batch.template)
    const id=flowers?['poppy','cornflower','chamomile'][variant]:
      reeds&&variant===2?'cattail':windrow?'hay':species
    identifyPlant(mesh,id)
    mesh.raycast=()=>{}
    mesh.receiveShadow=receiveShadow
    mesh.castShadow=castShadow
    if(batch.level<0)mesh.name=species+' stand '+silhouettes.indexOf(batch.template)
    else if(understory)mesh.name=species+' '+variant
    else if(natural){
      const names=flowers?['Poppy','Cornflower','Chamomile']:reeds?['Reed','Reed','Cattail']:['Foxtail','Plume','Oat']
      mesh.name=names[variant]
    }
    group.add(mesh)
    const page={mesh,geometry,data,count:0,scale:0,range:{start:0,count:0}}
    pages.push(page)
    batch.pool.push(page)
    return page
  }
  function include(batch,slot,k,scale){
    const array=slot.array
    const page=batch.pool[batch.pageIndex]??allocate(batch)
    const dst=page.data.array,j=page.data.stride*page.count++
    for(let i=0;i<stride;i++)dst[j+i]=array[k+i]
    if(page.data.stride>stride){
      const offset=k/stride*4
      for(let i=0;i<4;i++)dst[j+stride+i]=slot.pairs?.[offset+i]??0
    }
    if(amounts&&!lift)dst[j+9]=amounts[k/12]
    page.geometry.boundingBox.expandByPoint(probe.set(array[k],array[k+1],array[k+2]))
    page.scale=Math.max(scale,page.scale)
    if(page.count===pageSize)batch.pageIndex++
  }
  function expand(b,scale){
    const pad=radius*scale
    b.min.x-=pad;b.min.z-=pad;b.max.x+=pad;b.max.z+=pad
    b.min.y+=bottom*scale
    b.max.y+=top*scale
    return b
  }

  // Probe the same lattice before a smaller species takes root. Evaluate
  // only cells within reach, including across chunk boundaries. Reservations
  // describe the full planting, independent of camera, quality and season.
  function hasRootNear(x,z,radius){
    finite(x,'x');finite(z,'z')
    positive(radius,'radius')
    if(fixed){
      for(let i=0;i<fixed.count*12;i+=12){
        if((fixed.array[i]-x)**2+(fixed.array[i+2]-z)**2<radius*radius)return true
      }
      return false
    }
    const left=Math.floor(Math.max(x-radius,-extent)/row)
    const right=Math.floor(Math.min(x+radius,extent)/row)
    const front=Math.floor(Math.max(z-radius,-extent)/pitch)
    const back=Math.floor(Math.min(z+radius,extent)/pitch)
    for(let i=left;i<=right;i++)for(let j=front;j<=back;j++){
      if(tied&&(j< -rowEnd||j>=rowEnd))continue
      const h=cellSeed(seed,i,j)
      const a=rootX(i,h,j),b=rootZ(j,h)
      if((x-a)**2+(z-b)**2>=radius*radius||Math.max(Math.abs(a),Math.abs(b))>extent)continue
      if((densityAt||pattern)&&!admit(a,b,(cellSeed(seed^0x73c36a81,i,j)>>>16)/65536))continue
      if(heightScaleAt&&finite(heightScaleAt(a,b),'heightScaleAt result')<=0)continue
      if(mixAt){
        const weights=mixAt(a,b)
        if(!weights||!(weights.poppy||weights.cornflower||weights.chamomile))continue
      }
      return true
    }
    return false
  }
  function admit(x,z,chance){
    const cover=densityAt?finite(densityAt(x,z),'densityAt result'):1
    if(cover<=0)return false
    return chance<Math.min(1,cover)*(pattern?pattern.sample(x,z,sample).density:1)
  }
  function plant(slot,x,z,ring,extend){
    const first=extend?slot.count:0
    const oldRank=extend?slot.rank:0
    if(!extend){
      slot.bounds.makeEmpty()
      slot.reach=0
      slot.lastMacro?.fill(0)
    }
    slot.x=x;slot.z=z;slot.ring=ring
    // Invert the two extinction curves once per tile. Reject seeds
    // before visiting terrain and habitat functions, including on an
    // inward crossing where nearer members of this tile become visible.
    const delta=Math.max(0,ring-2.3)
    let limit=floor+(1-floor)/(1+delta*delta*thin)
    if(wide&&ring>14)limit=Math.min(limit,81*floor/((ring-14)**2))
    const keepRank=retention*limit
    slot.rank=keepRank
    const box=slot.bounds
    order.length=0
    const firstRow=Math.ceil(x*side/row-.5),lastRow=Math.ceil((x+1)*side/row-.5)
    const firstIndex=Math.ceil(z*side/pitch-.5),lastIndex=Math.ceil((z+1)*side/pitch-.5)
    for(let i=firstRow-1;i<=lastRow;i++)for(let j=firstIndex-1;j<=lastIndex;j++){
      if(tied&&(j< -rowEnd||j>=rowEnd))continue
      const bits=cellSeed(seed^0x73c36a81,i,j)
      const rank=((bits&65535)+.5)/65536
      if(rank>=keepRank||rank<oldRank)continue
      const h=cellSeed(seed,i,j)
      const a=rootX(i,h,j),b=rootZ(j,h)
      if(Math.floor(a/side)!==x||Math.floor(b/side)!==z)continue
      if(Math.max(Math.abs(a),Math.abs(b))>extent)continue
      const chance=(bits>>>16)/65536
      if((densityAt||pattern)&&!admit(a,b,chance))continue
      if(mixAt){
        const weights=mixAt(a,b)
        if(!weights)continue
        const {poppy=0,cornflower=0,chamomile=0}=weights
        const total=poppy+cornflower+chamomile
        if(!Number.isFinite(total)||Math.min(poppy,cornflower,chamomile)<0)throw new RangeError('Invalid flower weights')
        if(!total)continue
        const pick=(cellSeed(seed^0x19526d7f,i,j)>>>0)/4294967296*total
        families[order.length]=pick<poppy?0:pick<poppy+cornflower?1:2
      }
      if(reeds){
        const cattail=cattailAt?unit(cattailAt(a,b),'cattailAt result'):.18
        const pick=cellSeed(seed^0x19526d7f,i,j)>>>0
        families[order.length]=pick/4294967296<cattail?2:pick&1
      }
      if(colors){
        // Neighbours often share a colour, with occasional outliers at
        // the edge of a drift. The same choice survives every detail tier.
        const patch=.62*Math.sin(a*1.14+b*.53+1.32*Math.cos(b*.84+seed))+
          .38*Math.cos(b*1.41-a*.68+seed*.23)
        const pick=(cellSeed(seed^0x19526d7f,i,j)>>>0)/4294967296
        const paint=patch+(pick-.5)*.81
        families[order.length]=paint>.36?1:paint<-.43?2:0
      }
      const heightScale=heightScaleAt?finite(heightScaleAt(a,b),'heightScaleAt result'):1
      if(heightScale<0)throw new RangeError('heightScaleAt must be nonnegative')
      if(heightScale===0)continue
      const ground=surface?.(a,b)
      const y=ground?ground.height:heightAt?finite(heightAt(a,b),'heightAt result'):0
      const w=windExposureAt?T.MathUtils.clamp(finite(windExposureAt(a,b),'windExposureAt result'),0,1):1
      const grain=cellSeed(seed^0x6465df31,i,j)
      const variation=((grain&65535)+.5)/65536
      const heading=(h>>>20)*(Math.PI/2048)
      const broad=Math.sin(a*1.19+Math.sin(b*1.6)+seed*.034)
      const drift=Math.cos(b*1.33+a*.77+seed*.007)
      // Long ears share a loose lay in a stand. Rare cross-stems and the
      // slower field direction keep neighboring rows from marching in lockstep.
      const angle=windrow?0:sunflower?.13*broad+.14*drift+(heading-Math.PI)*.16:species==='barley'&&variation>.105?
        -.73+.62*broad-.39*drift+(heading-Math.PI)*.34:heading
      const vitality=.5+.24*broad+.17*drift+.09*Math.sin(3.2*a-4.1*b)
      const vigor=vigorAt?unit(vigorAt(a,b,vitality),'vigorAt result'):vitality
      const scale=heightScale*(pattern?sample.height:1)*Math.max(.32,1+heightVariation*((variation-.5)*1.27+(vigor-.5)*.89))
      const bias=windrow?0:maize||sunflower?.043:.079
      const tx=(.61*drift+((grain>>>16)&255)/255-.5)*bias
      const tz=(.61*broad+(grain>>>24)/255-.5)*bias
      // An ordered prefix survives at long range. The last members taper
      // to zero on the GPU before we shorten the draw on the CPU.
      const q=rank/retention
      let end=q<=floor?distance:Math.min(distance,2.3+Math.sqrt((1-q)/((q-floor)*thin)))
      if(wide)end=Math.min(end,14+9*Math.sqrt(floor/q))
      const k=order.length*stride
      scatter[k]=a;scatter[k+1]=y;scatter[k+2]=b;scatter[k+3]=scale
      scatter[k+4]=Math.cos(angle);scatter[k+5]=Math.sin(angle)
      scatter[k+6]=vigor;scatter[k+7]=variation;scatter[k+8]=w;scatter[k+9]=end
      scatter[k+10]=ground?ground.sx:tx;scatter[k+11]=ground?ground.sz:tz
      if(pattern){
        const angle=sample.lodging*(1.14+.24*variation)
        const yaw=sample.bearing+.32*(variation-.5)
        const strength=Math.sin(angle)
        scatter[k+12]=strength*Math.cos(yaw)
        scatter[k+13]=strength*Math.sin(yaw)
        scatter[k+14]=Math.cos(angle)
        scatter[k+15]=sample.maturityOffset
      }
      order.push(k)
      box.expandByPoint(probe.set(a,y,b))
      slot.reach=Math.max(slot.reach,scale)
    }
    // The newly admitted ranks always expire before the retained prefix.
    // Append them without resampling any existing plant or sorting it again.
    slot.count=first+order.length
    if(!slot.count)return
    order.sort((i,j)=>scatter[j+9]-scatter[i+9])
    const capacity=Math.min(area,2**Math.ceil(Math.log2(Math.max(4,slot.count))))
    if(!slot.array||capacity*stride>slot.array.length||!extend&&capacity*stride*4<slot.array.length){
      const array=new Float32Array(stride*capacity)
      if(first)array.set(slot.array.subarray(0,stride*first))
      slot.array=array
    }
    for(let i=0;i<order.length;){
      const k=order[i]
      let end=i+1
      while(end<order.length&&order[end]===order[end-1]+stride)end++
      const length=end-i,destination=(first+i)*stride
      if(length>1)slot.array.set(scatter.subarray(k,k+length*stride),destination)
      else for(let j=0;j<stride;j++)slot.array[destination+j]=scatter[k+j]
      if(families)for(let n=i;n<end;n++)slot.families[first+n]=families[order[n]/stride]
      i=end
    }
  }

  const margin=side*Math.SQRT2+.002
  const reach=distance+margin
  function move(x,z){
    ax=x;az=z
    const windowRadius=reach/side
    for(const [key,slot] of active){
      if(Math.hypot(slot.x-x,slot.z-z)<=windowRadius)continue
      free.push(slot)
      active.delete(key)
    }
    const cells=Math.ceil(windowRadius)
    for(let i=Math.max(-limit,x-cells);i<=Math.min(limit-1,x+cells);i++){
      for(let j=Math.max(-limit,z-cells);j<=Math.min(limit-1,z+cells);j++){
        const key=tileKey(i,j)
        const radius=Math.hypot(i-x,j-z)
        if(radius>windowRadius)continue
        // Both the camera and the plant can approach a tile corner.
        // Reserve a full diagonal before rounding down to a five-meter band.
        const ring=Math.max(0,Math.floor((radius-Math.SQRT2-.01)*.5))*2*side
        const current=active.get(key)
        if(current&&current.ring<=ring)continue
        const slot=current??free.pop()??{bounds:new T.Box3(),families:families?new Uint8Array(area):null}
        plant(slot,i,j,ring,!!current)
        if(!current)active.set(key,slot)
      }
    }
    if(separate){
      // A one-tile border covers the 1.4 m fade and 1.05 m neighbour search.
      const close=[]
      for(const slot of active.values()){
        if(Math.abs(slot.x-x)<=1&&Math.abs(slot.z-z)<=1)close.push(slot)
        else slot.pairs=null
      }
      pairLeaves(close,stride,Math.min(1.05,2*Math.sqrt(row*pitch)),(x+.5)*side,(z+.5)*side,side*.5)
    }
  }
  // For a large slot, keep only planes that can cut through a plant.
  // Float32 rounding preserves order, so rounding the extrema encloses
  // every stored root, including heights sampled in double precision.
  function selectPlanes(slot,planes,heightScale){
    if(slot.count<32)return 6
    const b=slot.bounds,maxSize=Math.fround(slot.reach)*heightScale
    let count=0
    for(let i=0;i<6;i++){
      const plane=planes[i],n=plane.normal
      const x=n.x<0?Math.fround(b.max.x):Math.fround(b.min.x)
      const y=n.y<0?Math.fround(b.max.y):Math.fround(b.min.y)
      const z=n.z<0?Math.fround(b.max.z):Math.fround(b.min.z)
      const padding=plane.pad<0?plane.pad*maxSize:0
      const lower=n.x*x+n.y*y+n.z*z+plane.constant+padding
      const error=64*Number.EPSILON*(Math.abs(n.x*x)+Math.abs(n.y*y)+Math.abs(n.z*z)+
        Math.abs(plane.constant)+Math.abs(padding)+1)
      if(!(lower>=-.002+error))activePlanes[count++]=plane
    }
    return count
  }
  let remaining
  function update(camera,time,wind=.65,contact=null,debug=false){
    if(disposed)return
    const eye=state.update(camera,time,wind,contact,debug)
    if(lift&&remaining!==u.fruit.value){remaining=u.fruit.value;valid=false}
    if(!inSeason(profile,state.season)||(u.growth.value===0&&!profile.basal&&!profile.stake)||lift&&remaining===0){
      for(const page of pages)page.mesh.visible=false
      valid=false
      return
    }
    if(close&&!inspect)showMacro()
    clip.multiplyMatrices(camera.projectionMatrix,camera.matrixWorldInverse).multiply(group.matrixWorld)
    if(valid&&clip.equals(previous))return
    if(inspect)inspectionPass++
    const x=Math.floor(eye.x/side),z=Math.floor(eye.z/side)
    if(!fixed&&(ax!==x||az!==z))move(x,z)
    frustum.setFromProjectionMatrix(clip,camera.coordinateSystem,camera.reversedDepth)
    for(const p of pages){
      p.count=p.scale=0
      p.geometry.boundingBox.makeEmpty()
    }
    for(const variant of batches)for(const batch of variant)batch.pageIndex=0
    for(const batch of distant)batch.pageIndex=0
    const scale=u.height.value/profile.height
    const planes=frustum.planes
    for(const a of planes){
      a.pad=radius*Math.hypot(a.normal.x,a.normal.z)+a.normal.y*(a.normal.y>0?top:bottom)
    }
    for(const slot of active.values()){
      if(!slot.count||!frustum.intersectsBox(expand(box.copy(slot.bounds),scale*slot.reach)))continue
      const planeCount=selectPlanes(slot,planes,scale)
      const candidates=planeCount===6?planes:activePlanes
      const tile=fixed?0:Math.max(0,Math.hypot((slot.x+.5)*side-eye.x,(slot.z+.5)*side-eye.z)-side*Math.SQRT1_2-.002)
      const array=slot.array
      stalk:for(let k=0;k<stride*slot.count;k+=stride){
        const end=array[k+9]
        if(end<=tile)break
        if(lift&&array[k+7]>=remaining*(amounts?amounts[k/12]:1))continue
        const a=array[k],h=array[k+1],b=array[k+2],size=array[k+3]*scale
        const dx=eye.x-a,dz=eye.z-b,d2=dx*dx+dz*dz
        if(d2>(end+.002)**2)continue
        for(let i=0;i<planeCount;i++){
          const plane=candidates[i],n=plane.normal
          if(n.x*a+n.y*h+n.z*b+plane.constant+plane.pad*size<-.002)continue stalk
        }
        // Use the low bits of the plant's immutable 16-bit variation seed.
        // Mixing shapes inside each tile avoids a visible landscape grid.
        const id=slot.families?slot.families[k/stride]:Math.floor(array[k+7]*65536)%batches.length
        const variant=batches[id]
        const above=Math.max(0,eye.y-h-u.height.value)
        const range2=d2+above*above
        if(reduced&&range2>=inner){
          if(range2>=outer){include(distant[id],slot,k,size);continue}
          // Skip the hidden half of a woodland pair once the fronds
          // have folded into their stems. Both draws still overlap.
          const center=standAt-(array[k+7]-.5)*stagger
          if(range2>=(center-overlap)**2)include(distant[id],slot,k,size)
          if(range2>=(center+overlap)**2)continue
        }
        let level=range2<(detail+.002)**2?2:range2<(mid+.002)**2?1:0
        if(close&&level===2){
          const dy=eye.y-h-size*profile.height*focusHeight
          // Keep the inspected mesh through small camera oscillations.
          // Only a root visible in the preceding pass gets the wider exit.
          const hold=inspect&&slot.lastMacro?.[k/stride]===inspectionPass-1
          const limit=inspect?close*size*(hold?1.08:1):close
          if(d2+dy*dy<(limit+.002)**2){
            level=3
            if(inspect){
              slot.lastMacro??=new Uint32Array(fixed?slot.count:area)
              slot.lastMacro[k/stride]=inspectionPass
            }
          }
        }
        include(variant[level],slot,k,size)
      }
    }
    for(const p of pages){
      const {geometry:g,data,count}=p
      p.mesh.visible=count>0
      g.instanceCount=count
      if(!count)continue
      expand(g.boundingBox,p.scale).getBoundingSphere(g.boundingSphere)
      uploadPrefix(data,p.range,count*data.stride)
    }
    previous.copy(clip)
    valid=true
  }
  function setFruitAt(index,value){
    if(!amounts)throw new RangeError('setFruitAt requires fixed produce roots')
    if(!Number.isInteger(index)||index<0||index>=amounts.length)throw new RangeError('Invalid root index')
    const next=Math.fround(unit(value,'fruit'))
    if(next===amounts[index])return
    amounts[index]=next
    valid=false
  }
  function setHeight(meters){
    positive(meters,'height')
    if(u.height.value===meters)return
    u.height.value=meters
    if(underwater)fitCanopy(options.roots,fixed.array,meters)
    if(tied&&(heightAt||surface)){
      // The clearance from each crown to a sloping wire changed.
      for(const slot of active.values())free.push(slot)
      active.clear()
      ax=az=undefined
    }
    valid=false
  }
  function setGrowth(stage,cut){
    unit(stage,'growth')
    if(profile.basal&&cut!==undefined)u.cut.value=cutHeight(cut)
    u.growth.value=stage
  }
  function dispose(){
    if(disposed)return
    disposed=true
    group.removeFromParent()
    for(const page of pages){
      page.mesh.removeFromParent()
      page.geometry.dispose()
    }
    material.dispose()
    closeMaterial?.dispose()
    if(groundMap)releaseGroundDetail()
    groundMap=null
    active.clear()
    pages.length=free.length=0
    for(const variant of batches)for(const b of variant)b.pool.length=0
    for(const b of distant)b.pool.length=0
  }
  return {group,update,setHeight,setGrowth,setConditions,setFruitAt,dispose,clearance,hasRootNear,
    pattern,
    groundColorNode(xz){
      let cover=rowCover(profile,u,xz,row)
      if(pattern?.tramlines){
        const x=xz.x,step=pattern.tramlines
        const across=abs(x.sub(x.div(step).round().mul(step)))
        const mark=float(1).sub(smoothstep(.142,.257,abs(across.sub(.86))))
        cover=mix(cover,pigment(profile.earth).mul(.61),mark.mul(.88))
      }
      if(pattern?.headland){
        const border=extent-pattern.headland
        cover=mix(cover,pigment(profile.earth),smoothstep(border-.14,border+.37,max(abs(xz.x),abs(xz.y))))
      }
      if(species!=='potato'&&species!=='beet'&&species!=='stubble'&&species!=='hops'&&!profile.blooms)return cover
      groundMap??=groundDetail()
      const litter=texture(groundMap,centroid(xz.mul(.52))).r
      return cover.mul(litter.mul(1.35).add(.24))
    }
  }
}
