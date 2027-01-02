import { Box3, Group, Matrix4, Vector3 } from 'three'
import { placeMachine } from './machines/motion.js'
import { placeShip } from './river/motion.js'
import { apertures } from './apertures.js'
import { axisLimits } from './workshop/index.js'
import { buildStructure, detailLevels } from './structure.js'
import { checkMatrix } from './rigid.js'
import { disposeBatches, placeBatches } from './repeated.js'

const point = p => ({x:p.x,y:p.y,z:p.z})
const vector = p => new Vector3(p.x,p.y,p.z)

// Boxes deliberately follow the local member bounds. A game can cheaply discard
// trim and fasteners by role, or use its own exact collision below this broad phase.
export function describePlacement(plan, matrix, include) {
  return describePose(plan, matrix, include)
}

// Apply each fitted part's absolute displacement in model space, before
// the plot transform. Its original box stays oriented with the member.
export function describePose(plan, matrix=new Matrix4(), include=()=>true, displacements) {
  const m=checkMatrix(matrix)
  const at=p=>point(vector(p).applyMatrix4(m))
  const direction=p=>point(vector(p).transformDirection(m))
  const slot=s=>({...s,position:at(s.position),direction:direction(s.direction),...(s.road?{road:{...s.road}}:{}),
    ...(s.paving?{paving:{...s.paving}}:{}),
    ...(s.driveway?{driveway:{...s.driveway}}:{}),...(s.timberBridge?{timberBridge:{...s.timberBridge}}:{})})
  const poly=s=>({...s,points:s.points.map(at)})
  const mapped=(source,keys)=>Object.fromEntries(keys.map(k=>[k,at(source[k])]))
  const level=(p,y)=>at({...p,y}).y
  const fragment=f=>{
    const located=s=>({...s,position:at(s.position)})
    const hole=h=>({...h,mouth:h.mouth.map(at),bed:h.bed.map(at)})
    return {...f,blocks:f.blocks.map(b=>({...b,origin:at(b.origin),axis:direction(b.axis),
      contacts:b.contacts.map(c=>({...located(c),toe:at(c.toe)}))})),
      breaks:f.breaks.map(located),holes:f.holes.map(hole),bearings:f.bearings.map(located),
      sockets:f.sockets.map(s=>({...hole(s),position:at(s.position),direction:direction(s.direction)}))}
  }
  const cloth=c=>({...c,panels:c.panels.map(p=>({...p,supportIds:[...p.supportIds],
    from:mapped(p.from,['left','right']),to:mapped(p.to,['left','right'])})),
    attachments:c.attachments.map(a=>({...a,position:at(a.position),direction:direction(a.direction),mountPoint:at(a.mountPoint)}))})
  const terrace=t=>{
    const {lowerCourt:l,upperLanding:u,backwall:b}=t
    const base=vector(t.axis.start).lerp(vector(t.axis.end),b.station/u.to)
    return {...t,axis:mapped(t.axis,['start','end']),
      flights:t.flights.map(f=>({...f,entry:at(f.entry),exit:at(f.exit)})),
      lowerCourt:{...l,corners:l.corners.map(at),floorStartY:at(l.corners[0]).y,floorEndY:at(l.corners[1]).y},
      upperLanding:{...u,corners:u.corners.map(at),y:at(u.corners[0]).y},
      backwall:{...b,corners:b.corners.map(at),topY:level(base,b.topY),bottomY:level(base,b.bottomY)}}
  }
  const portalWings=w=>{
    const cap=c=>({...c,topY:level(c.corners[0],c.topY),corners:c.corners.map(at)})
    return {...w,central:cap(w.central),wings:w.wings.map(cap)}
  }
  const gazebo=g=>{
    const e=g.entrance, l=e.landing
    const heading=angle=>{
      const v=direction({x:Math.cos(angle),y:0,z:Math.sin(angle)})
      return Math.atan2(v.z,v.x)
    }
    const sections=g.sections.map(s=>({...s,angle:heading(s.angle),...mapped(s,['footing','deckBearing','eave','ridge'])}))
    return {...g,center:at(g.center),orientation:heading(g.orientation),sections,deck:g.deck.map(at),
      deckY:level(g.center,g.deckY),datum:level(g.center,g.datum),eaveY:level(g.center,g.eaveY),
      ridgeY:level(g.center,g.ridgeY),waterY:g.waterY==null?null:level(g.center,g.waterY),
      steps:g.steps.map(t=>({...poly(t),bottom:t.bottom.map(at),topY:level(t.points[0],t.topY)})),
      roofSections:g.roofSections.map(s=>({...s,...mapped(s,['eave','ridge'])})),accessClearance:poly(g.accessClearance),
      entrance:{...e,...mapped(e,['threshold','leftJamb','rightJamb']),direction:direction(e.direction),
        openingPostIds:[...e.openingPostIds],corners:e.corners.map(at),
        landing:{...poly(l),threshold:at(l.threshold),elevation:level(l.threshold,l.elevation)}}}
  }
  const vault=v=>{
    const levels=s=>({center:at(s.center),floorY:level(s.center,s.floorY),springY:level(s.center,s.springY),
      crownY:level(s.center,s.crownY)})
    return {...v,...levels(v),xAxis:direction(v.xAxis),zAxis:direction(v.zAxis),
      cover:v.cover.map(poly),soffit:v.soffit.map(face=>face.map(at)),
      passages:v.passages.map(p=>({...p,...levels(p),portals:p.portals.map(at),portalStations:[...p.portalStations]})),
      gates:v.gates.map(g=>({...g,planks:[...g.planks],partIds:[...g.partIds],blockingPlane:g.blockingPlane.map(at),
        bottomY:level(g.blockingPlane[0],g.bottomY),topY:level(g.blockingPlane[0],g.topY)}))}
  }
  const shelter=s=>{
    const sections=s.sections.map(p=>({...p,...mapped(p,['leftFoot','rightFoot','leftEave','rightEave','crown'])}))
    const entrance=e=>({...e,threshold:at(e.threshold),direction:direction(e.direction),obstructionIds:[...e.obstructionIds]})
    return {...s,sections,roof:{...s.roof},eaveY:sections[0].leftEave.y,crownY:sections[0].crown.y,
      floorY:at({...s.sections[0].leftFoot,y:s.floorY}).y,
      entrances:s.entrances.map(e=>({...entrance(e),corners:e.corners.map(at)})),
      accessClearance:s.accessClearance.map(entrance),floorSections:s.floorSections.map(poly),
      racks:s.racks.map(r=>({...r,feet:r.feet.map(at),anchorIds:[...r.anchorIds]}))}
  }
  const playFrame=p=>({...p,
    ...(p.frames?{frames:p.frames.map(f=>({...f,deck:at(f.deck),rail:at(f.rail)}))}:{}),
    ...(p.crown?{crown:at(p.crown)}:{}),
    ...(p.seats.length?{topY:at({...p.seats[0].pivot,y:p.topY}).y}:{}),
    seats:p.seats.map(s=>({...s,partIds:[...s.partIds],pivot:at(s.pivot),axis:direction(s.axis)}))})
  const greenhouse=g=>{
    const sections=g.sections.map(s=>({...s,...mapped(s,['leftGround','rightGround','eaveLeft','eaveRight','crown']),
      profile:s.profile.map(p=>({...p,point:at(p.point)}))}))
    const bounds=b=>{
      const box=new Box3(vector(b.min),vector(b.max)).applyMatrix4(m)
      return {min:point(box.min),max:point(box.max)}
    }
    const boxes=b=>({...b,bounds:bounds(b.bounds),colliderBounds:bounds(b.colliderBounds)})
    const hinge=h=>{
      const sockets=h.sockets.map(s=>({...s,pivot:at(s.pivot),axis:direction(s.axis)}))
      const common={partIds:[...h.partIds],sockets}
      if(!h.pivot)return common
      const c=h.clearance
      return {...common,pivot:at(h.pivot),axis:direction(h.axis),
        corners:h.corners.map(at),restCorners:h.restCorners.map(at),
        glazingCorners:h.glazingCorners.map(at),restGlazingCorners:h.restGlazingCorners.map(at),
        obstruction:h.obstruction&&boxes(h.obstruction),
        clearance:{...boxes(c),
          ...(c.aperture?{aperture:{...c.aperture}}:{}),
          ...(c.swingPath?{sweptBounds:bounds(c.sweptBounds),swingPath:c.swingPath.map(at)}:{})}}
    }
    const d=g.door
    const door=d&&{...d,...mapped(d,['threshold','leftJamb','rightJamb','topLeft','topRight']),
      clearOpening:d.clearOpening.map(at),...hinge(d)}
    return {...g,sections,door,floor:g.floor.map(at),floorSections:g.floorSections.map(poly),
      floorY:at({...g.floor[0],y:g.floorY}).y,eaveY:sections[0].eaveLeft.y,crownY:sections[0].crown.y,
      vents:g.vents.map(v=>({...v,from:at(v.from),to:at(v.to),fixedPartIds:[...v.fixedPartIds],...hinge(v)}))}
  }
  const waterMill=w=>{
    const {door,wheel}=w, y=value=>level(door.threshold,value)
    return {...w,floorY:y(w.floorY),underY:y(w.underY),eaveY:y(w.eaveY),crownY:y(w.crownY),waterY:y(w.waterY),roof:{...w.roof},
      piles:w.piles.map(p=>({...p,ground:at(p.ground),topY:level(p.ground,p.topY)})),
      door:{...door,...mapped(door,['threshold','foot']),direction:direction(door.direction)},
      wheel:{...wheel,pivot:at(wheel.pivot),axis:direction(wheel.axis),partIds:[...wheel.partIds],clearance:{...wheel.clearance}}}
  }
  const quay=q=>{
    const band=q.wetBand, y=h=>level(q.sections[0].front[0],h)
    return {...q,waterY:y(q.waterY),topY:y(q.topY),
      sections:q.sections.map(s=>({front:s.front.map(at),back:s.back.map(at),foundationY:level(s.front[0],s.foundationY)})),
      stairs:q.stairs.map(s=>({...s,...mapped(s,['top','foot'])})),rings:q.rings.map(slot),
      fenders:q.fenders.map(f=>({...f,...mapped(f,['from','to'])})),
      wetBand:{bottomY:y(band.bottomY),topY:y(band.topY),faces:band.faces.map(f=>({...poly(f),normal:direction(f.normal)}))}}
  }
  const drivenPile=p=>({...p,...mapped(p,['foot','head']),bedY:level(p.foot,p.bedY),
    ...(p.waterline?{waterline:at(p.waterline)}:{})})
  const landingStage=s=>({...s,waterY:level(s.berth[0],s.waterY),deckY:at(s.berth[0]).y,berth:s.berth.map(at),
    piles:s.piles.map(drivenPile),braces:s.braces.map(b=>({...b,piles:[...b.piles],center:at(b.center),
      struts:b.struts.map(p=>({...p,...mapped(p,['from','to']),partIds:[...p.partIds]}))})),
    moorings:s.moorings.map(p=>({...p,...mapped(p,['position','top','waterline'])}))})
  const weir=w=>({...w,waterY:level(w.bays[0].crest[0],w.waterY),crestY:at(w.bays[0].crest[0]).y,
    downstream:direction(w.downstream),posts:w.posts.map(p=>({upright:drivenPile(p.upright),rear:drivenPile(p.rear),
      brace:{...p.brace,...mapped(p.brace,['from','to'])}})),
    bays:w.bays.map(b=>({...b,sill:b.sill.map(at),crest:b.crest.map(at),partIds:[...b.partIds],
      liftingEyes:b.liftingEyes.map(slot)}))})
  const fishWeir=w=>({...w,waterY:at(w.chamber).y,highY:level(w.chamber,w.highY),
    downstream:direction(w.downstream),chamber:at(w.chamber),throat:w.throat.map(at),
    panels:w.panels.map(p=>({...p,rows:[...p.rows],stakes:[...p.stakes],waterline:p.waterline.map(at),
      bottomY:level(p.waterline[0],p.bottomY)})),
    stakes:w.stakes.map(p=>({...p,...mapped(p,['foot','head','waterline']),bedY:level(p.foot,p.bedY)}))})
  const ruinBridge=r=>{
    const p=r.pier, house=r.tollHouse, hoist=r.hoist, stair=r.stairs
    return {...r,waterY:level(p.center,r.waterY),deckPath:r.deckPath.map(at),
      pier:{...p,center:at(p.center),foundationY:level(p.center,p.foundationY),bedY:level(p.center,p.bedY),waterline:p.waterline.map(at)},
      lanterns:r.lanterns.map(l=>({...slot(l),center:at(l.center)})),
      seams:r.seams.map(s=>({...s,...mapped(s,['from','to']),normal:direction(s.normal)})),
      fallen:r.fallen.map(s=>({...s,position:at(s.position)})),
      bearings:r.bearings.map(s=>({...s,position:at(s.position)})),
      shoulders:r.shoulders.map(s=>({...s,position:at(s.position),struts:s.struts.map(t=>({...t,...mapped(t,['from','to'])}))})),
      arches:r.arches.map(s=>({...s,...mapped(s,['start','end']),partIds:[...s.partIds]})),soffit:r.soffit.map(face=>face.map(at)),
      stairs:{...stair,...mapped(stair,['top','foot'])},
      ...(house?{tollHouse:mapped(house,['door','counter','ridge','chimney'])}:{}),
      ...(hoist?{hoist:{...hoist,axis:direction(hoist.axis),
        ...mapped(hoist,['base','sheave','hook','basket','heel','drum','fall'])}}:{})}
  }
  const bridge=t=>{
    const sections=t.sections.map(s=>({...s,...mapped(s,['center','left','right']),across:direction(s.across),
      forward:direction(s.forward),deckY:at(s.center).y}))
    const stairApproaches=t.stairApproaches.map(s=>{
      const end=t.sections.at(s.end==='start'?0:-1)
      const foot=vector(end.center).addScaledVector(vector(end.forward),s.end==='start'?-s.run:s.run)
      return {...s,topY:at(end.center).y,groundY:at(foot.setY(s.groundY)).y}
    })
    return {...t,sections,stairApproaches,deckLine:t.deckLine.map(at)}
  }
  const channel=d=>({...d,up:direction({x:0,y:1,z:0}),sections:d.sections.map(s=>({
    ...s,center:at(s.center),across:direction(s.across),invert:at(s.invert)
  }))})
  const endPlane=e=>{
    if(!e)return null
    const axisPoint=at(e.axisPoint)
    return {...e,axisPoint,outwardTangent:direction(e.outwardTangent),bearingY:axisPoint.y}
  }
  const fitting=f=>({...f,position:at(f.position),mountPoint:at(f.mountPoint)})
  const arch=a=>{
    const springStart=at(a.springStart),springEnd=at(a.springEnd)
    const middle=a.clearOutline[(a.clearOutline.length-1)>>1]
    return {...a,clearOutline:a.clearOutline.map(at),springStart,springEnd,
      ...(a.deckLine?{deckLine:a.deckLine.map(at)}:{}),
      ...(a.deckPanels?{deckPanels:a.deckPanels.map(poly)}:{}),
      soffit:a.soffit?.map(face=>face.map(at)),springYStart:springStart.y,springYEnd:springEnd.y,
      springY:(springStart.y+springEnd.y)/2,crownY:at({...middle,y:a.crownY}).y,
      deckCrownY:at({...middle,y:a.deckCrownY}).y}
  }
  const joinery=j=>({
    ...j,tangent:direction(j.tangent),normal:direction(j.normal),up:direction({x:0,y:1,z:0}),
    bearings:j.bearings.map(b=>({...b,position:at(b.position),
      bottomY:at({...b.position,y:b.bottomY}).y,topY:at({...b.position,y:b.topY}).y})),
    mortises:j.mortises.map(s=>({...s,position:at(s.position)})),
    contacts:j.contacts.map(c=>({...c,position:at(c.position)})),hinges:j.hinges.map(fitting),
    ...(j.latch?{latch:fitting(j.latch)}:{}),
    ...(j.swing?{swing:{...j.swing,hinge:at(j.swing.hinge),direction:direction(j.swing.direction)}}:{}),
    ...(j.infill?{infill:{...j.infill,from:at(j.infill.from),to:at(j.infill.to),normal:direction(j.infill.normal)}}:{})
  })
  const colliders=[]
  for(const p of plan.parts) {
    if(!include(p))continue
    const bounds=p.colliderBounds??p.bounds
    const box=new Box3(vector(bounds.min),vector(bounds.max))
    const center=box.getCenter(new Vector3()),size=box.getSize(new Vector3())
    // Flat end-grain decals and guide membranes do not enclose a volume.
    if(Math.min(size.x,size.y,size.z)<1e-6)continue
    const local=displacements?.get(p.id), transform=m.clone()
    if(local)transform.multiply(local)
    transform.multiply(new Matrix4().makeTranslation(center)).scale(size)
    // The fall changes length along its local Y axis when the drum turns.
    if(local && p.role==='hoist-fall') size.y*=local.elements[5]
    colliders.push({id:p.id,role:p.role,material:p.material,matrix:transform,
      center:point(center.setFromMatrixPosition(transform)),size:point(size)})
  }
  const openings=apertures(plan,m)
  for(const gate of plan.gates??[]){
    if(!gate.leaves)continue
    const g={...gate}
    if(g.leaves)g.leaves=g.leaves.map(l=>({...l,hinge:at(l.hinge),tip:at(l.tip)}))
    if(g.position)g.position=at(g.position)
    if(g.direction)g.direction=direction(g.direction)
    if(plan.portal && openings.length) openings[0]={...openings[0],...g,position:openings[0].position,direction:openings[0].direction}
    else openings.push(g)
  }
  return {
    ...(plan.barrel ? {barrel:{...plan.barrel,base:at(plan.barrel.base),axis:direction(plan.barrel.axis),
      up:direction({x:0,y:1,z:0}),innerRadii:[...plan.barrel.innerRadii],
      waterCenter:plan.barrel.waterCenter?at(plan.barrel.waterCenter):null}} : {}),
    ...(plan.cover ? {cover:{...plan.cover,drum:at(plan.cover.drum),tip:at(plan.cover.tip),direction:direction(plan.cover.direction)}} : {}),
    ...(plan.rotunda ? {
      rotunda:{...plan.rotunda,center:at(plan.rotunda.center),entrance:direction(plan.rotunda.entrance),
        stepRadii:[...plan.rotunda.stepRadii],up:direction({x:0,y:1,z:0}),steps:plan.stepHeights.map(y=>at({...plan.rotunda.center,y}))},
      columns:plan.columns.map(c=>({...c,position:at(c.position)}))
    } : {}),
    ...(plan.crowns ? {crowns:plan.crowns.map(c=>({...c,from:at(c.from),to:at(c.to)}))} : {}),
    ...(plan.merlons ? {merlons:plan.merlons.map(m=>({...m,from:at(m.from),to:at(m.to),topY:at({...m.from,y:m.topY}).y}))} : {}),
    ...(plan.endPlanes ? {endPlanes:{start:endPlane(plan.endPlanes.start),end:endPlane(plan.endPlanes.end)}} : {}),
    ...(plan.joinery ? {joinery:joinery(plan.joinery)} : {}),
    ...(plan.supportAxes ? {supportWidth:plan.supportWidth,clearWidth:plan.clearWidth,
      supportAxes:plan.supportAxes.map(f=>({...f,left:at(f.left),right:at(f.right)}))} : {}),
    ...(plan.kind==='wall' && plan.piers ? {piers:plan.piers.map(p=>({...p,position:at(p.position),
      topY:at({...p.position,y:p.topY}).y}))} : {}),
    ...(plan.arch ? {arch:arch(plan.arch)} : {}),
    ...(plan.junction ? {junction:{...plan.junction,center:at(plan.junction.center),
      branchTransition:at(plan.junction.branchTransition),
      ...(plan.junction.branches?{branches:plan.junction.branches.map(b=>({...b,
        ...mapped(b,['origin','crown','transition'])}))}:{}),
      sections:plan.junction.sections.map(s=>({...s,center:at(s.center),across:direction(s.across)})),
      branchOrigin:at(plan.junction.branchOrigin),branchCrown:at(plan.junction.branchCrown)}} : {}),
    ...(plan.drain ? {drain:channel(plan.drain)} : {}),
    ...(plan.radialSteps ? {radialSteps:{...plan.radialSteps,center:at(plan.radialSteps.center),
      direction:direction(plan.radialSteps.direction),baseY:at(plan.radialSteps.center).y,
      ...(plan.radialSteps.entryY===undefined?{}:{entryY:at({...plan.radialSteps.center,y:plan.radialSteps.entryY}).y}),
      topY:at({...plan.radialSteps.center,y:plan.radialSteps.topY}).y}} : {}),
    ...(plan.arborGate ? {arborGate:{...plan.arborGate,header:at(plan.arborGate.header)}} : {}),
    ...(plan.canopy ? {canopy:{...plan.canopy,ridge:at(plan.canopy.ridge)}} : {}),
    ...(plan.stonePath ? {stonePath:{...plan.stonePath,up:direction({x:0,y:1,z:0}),
      sections:plan.stonePath.sections.map(s=>({...s,...mapped(s,['center','left','right']),across:direction(s.across)}))}} : {}),
    ...(plan.gazebo ? {gazebo:gazebo(plan.gazebo)} : {}),
    ...(plan.portalWings ? {portalWings:portalWings(plan.portalWings)} : {}),
    ...(plan.vault ? {vault:vault(plan.vault)} : {}),
    ...(plan.terrace ? {terrace:terrace(plan.terrace)} : {}),
    ...(plan.cloth ? {cloth:cloth(plan.cloth)} : {}),
    ...(plan.labyrinth ? {labyrinth:{...plan.labyrinth,center:at(plan.labyrinth.center),
      direction:direction(plan.labyrinth.direction),turns:plan.labyrinth.turns.map(at),route:plan.labyrinth.route.map(at)}} : {}),
    ...(plan.bond ? {bond:{...plan.bond,origin:at(plan.bond.origin),axis:direction(plan.bond.axis),
      cells:(plan.bond.cells??[]).map(c=>({...c,outline:c.outline.map(at),floor:c.floor?.map(at)??null,
        soilY:c.soilY==null?null:level(c.outline[0],c.soilY)})),
      inside:plan.bond.inside.map(at),topY:level(plan.bond.origin,plan.bond.topY),rimY:level(plan.bond.origin,plan.bond.rimY),
      courses:plan.bond.courses.map(c=>({...c,bottomY:level(plan.bond.origin,c.bottomY),topY:level(plan.bond.origin,c.topY)}))}} : {}),
    ...(plan.plaza ? {plaza:{...plan.plaza,center:at(plan.plaza.center),outline:plan.plaza.outline.map(at),hole:plan.plaza.hole.map(at),
      ...(plan.plaza.beds?{beds:plan.plaza.beds.map(b=>({...b,outline:b.outline.map(at)}))}:{})}} : {}),
    ...(plan.playFrame ? {playFrame:playFrame(plan.playFrame)} : {}),
    ...(plan.shelter ? {shelter:shelter(plan.shelter)} : {}),
    ...(plan.greenhouse ? {greenhouse:greenhouse(plan.greenhouse)} : {}),
    ...(plan.quay ? {quay:quay(plan.quay)} : {}),
    ...(plan.landingStage ? {landingStage:landingStage(plan.landingStage)} : {}),
    ...(plan.weir ? {weir:weir(plan.weir)} : {}),
    ...(plan.fishWeir ? {fishWeir:fishWeir(plan.fishWeir)} : {}),
    ...(plan.ruinBridge ? {ruinBridge:ruinBridge(plan.ruinBridge)} : {}),
    ...(plan.houseHoist ? {houseHoist:placeMachine(plan.houseHoist,at,direction)} : {}),
    ...(plan.lineShaft ? {lineShaft:placeMachine(plan.lineShaft,at,direction)} : {}),
    ...(plan.treadwheelCrane ? {treadwheelCrane:placeMachine(plan.treadwheelCrane,at,direction)} : {}),
    ...(plan.fragment ? {fragment:fragment(plan.fragment)} : {}),
    ...(plan.shipMill ? {shipMill:placeShip(plan.shipMill,at,direction)} : {}),
    ...(plan.waterMill ? {waterMill:waterMill(plan.waterMill)} : {}),
    ...(plan.timberBridge ? {timberBridge:bridge(plan.timberBridge)} : {}),
    ...(plan.basin ? {basin:{...plan.basin,center:at(plan.basin.center),up:direction({x:0,y:1,z:0}),
      outline:plan.basin.outline.map(at),holes:plan.basin.holes.map(h=>h.map(at)),
      ...(plan.basin.bowl?{bowl:{...plan.basin.bowl,center:at(plan.basin.bowl.center),
        levelY:at(plan.basin.bowl.center).y,waterline:plan.basin.bowl.waterline.map(at)}}:{}),
      ...(plan.basin.drain?{drain:{...plan.basin.drain,...mapped(plan.basin.drain,['from','to']),
        barIds:[...plan.basin.drain.barIds]}}:{})}} : {}),
    ...(plan.streetDetails ? {streetDetails:{up:direction({x:0,y:1,z:0}),
      inlets:plan.streetDetails.inlets.map(s=>({...s,bottom:s.bottom.map(q=>q.map(at))})),
      crossings:plan.streetDetails.crossings.map(s=>({...s}))}} : {}),
    ...(plan.driveway ? {driveway:{...plan.driveway,sections:plan.driveway.sections.map(s=>({
      station:s.station,left:at(s.left),right:at(s.right)}))}} : {}),
    ...(plan.roundabout ? {roundabout:{...plan.roundabout,center:at(plan.roundabout.center),
      ring:plan.roundabout.ring.map(at),approaches:plan.roundabout.approaches.map(path=>path.map(at))}} : {}),
    ...(plan.culvert ? {culvert:{...channel(plan.culvert),deckLine:plan.culvert.deckLine.map(at),
      deckPanels:plan.culvert.deckPanels.map(poly),soffit:plan.culvert.soffit.map(face=>face.map(at)),
      cover:plan.culvert.cover.map(poly)}} : {}),
    ...(plan.sidewalks ? {sidewalks:plan.sidewalks.map(s=>({...s}))} : {}),
    ...(plan.road ? {road:{...plan.road,up:direction({x:0,y:1,z:0}),
      ...(plan.road.sidewalkBounds?{sidewalkSides:{...plan.road.sidewalkSides},sidewalkBounds:{
        left:{...plan.road.sidewalkBounds.left},right:{...plan.road.sidewalkBounds.right}}}:{}),
      sections:plan.road.sections.map(s=>({
      station:s.station,center:at(s.center),across:direction(s.across)
    }))}} : {}),
    matrix:m,colliders,openings,waterline:(plan.waterline??[]).map(at),
    connectors:(plan.connectors??[]).map(slot),
    fasteners:(plan.fasteners??[]).map(s=>s.mountPoint?{...slot(s),mountPoint:at(s.mountPoint)}:slot(s)),
    wallAnchors:(plan.wallAnchors??[]).map(slot),
    ...(plan.planting?{planting:poly(plan.planting)}:{}),
    footings:(plan.footings??[]).filter(s=>s.position).map(s=>({...s,position:at(s.position),
      ...(Number.isFinite(s.waterY)?{waterY:at({...s.position,y:s.waterY}).y}:{})})),
    surfaces:(plan.surfaces??[]).map(poly),
    guides:(plan.guides??[]).map(g=>({id:g.id,radius:g.radius,points:g.points.map(at),
      ...(g.location!==undefined?{location:g.location,row:g.row,sag:g.sag}:{}),
      ...(g.rowHeight!==undefined?{rowHeight:g.rowHeight}:{})})),
    passages:(plan.passages??[]).map(p=>({...poly(p),direction:direction(p.direction)}))
  }
}

// Compilation and placement are independent of any renderer or scene. Keep one
// template per terrain profile. No transformed copy of the vertex data is made.
export function prepareStructure(kind, points, options={}, sampleGround) {
  const path=structuredClone(points), opts=structuredClone(options), cache=new Map(), live=new Set()
  const sections=new Map()
  let released=false
  const get=detail=>{
    if(released)throw new Error('This prototype has been disposed.')
    if(!detailLevels(kind).includes(detail))throw new RangeError('Choose '+[...detailLevels(kind)].reverse().join(' or ')+' detail.')
    if(!cache.has(detail))cache.set(detail,buildStructure(kind,path,{...opts,detail},sampleGround))
    return cache.get(detail)
  }
  const defaultDetail=opts.detail??'full'
  const first=get(defaultDetail)
  // An environment can reference a live water gauge or streamed terrain.
  // Freeze all detail levels during the same synchronous placement transaction.
  // Legacy height-only prototypes keep their lazy cache.
  if (sampleGround && typeof sampleGround==='object') {
    try { for(const detail of detailLevels(kind))get(detail) }
    catch(error) { for(const model of cache.values())model.dispose();throw error }
  }
  function instantiate(placements,detail=defaultDetail) {
    if(!Array.isArray(placements)||!placements.length)throw new RangeError('Supply at least one placement.')
    const {group:source,plan,stats}=get(detail), ids=new Set()
    const rows=placements.map(({id,matrix})=>{
      if(typeof id!=='string'||!id||ids.has(id))throw new TypeError('Provide a unique non-empty string id per placement.')
      ids.add(id)
      return {id,matrix:checkMatrix(matrix)}
    })
    const group=new Group()
    group.name=kind+'-'+detail
    source.updateMatrixWorld(true)
    placeBatches(source,plan,rows,group,sections)
    const owned=group.children.slice()
    const result={group,plan,detail,ids:rows.map(r=>r.id),
      bounds:new Box3().setFromObject(group),
      stats:{instances:rows.length,batches:owned.length,triangles:rows.length*stats.triangles},
      describe(index,include) {
        if(!live.has(result))throw new Error('This batch has been disposed.')
        const row=rows[index]
        if(!row)throw new RangeError('Unknown instance index.')
        return {id:row.id,...describePlacement(plan,row.matrix,include)}
      },
      dispose() {
        if(!live.delete(result))return
        group.removeFromParent()
        for(const mesh of owned){mesh.removeFromParent();mesh.dispose()}
      }}
    live.add(result)
    return result
  }
  return {plan:first.plan,bounds:first.bounds,stats:first.stats,instantiate,
    resources(detail=defaultDetail) {
      const root=get(detail).group
      root.updateMatrixWorld(true)
      return root.children.map(({name,geometry,material,matrixWorld})=>({name,geometry,material,matrix:matrixWorld.clone()}))
    },
    dispose(){
      if(released)return
      released=true
      for(const batch of live)batch.dispose()
      disposeBatches(sections)
      for(const model of cache.values())model.dispose()
      cache.clear()
    }}
}

function socket(s) {
  if(!s || ![s.width,s.position?.x,s.position?.y,s.position?.z,s.direction?.x,s.direction?.y,s.direction?.z].every(Number.isFinite)
    ||s.width<=0||Math.abs(s.direction.y)>.0001||Math.abs(vector(s.direction).length()-1)>.0001)
    throw new TypeError('Use a horizontal connector in the same local frame.')
  return {x:s.position.x,z:s.position.z}
}

export function spanBetween(kind, start, end, options={}) {
  if(!['archBridge','suspensionBridge','timberBridge'].includes(kind))throw new RangeError('Choose a bridge span.')
  const a=socket(start), b=socket(end)
  const delta=new Vector3(b.x-a.x,0,b.z-a.z)
  const timber=kind==='timberBridge'
  if(timber&&(delta.length()<1.8-1e-8||delta.length()>80+1e-8))
    throw new RangeError('Choose timber bridge sockets between 1.8 and 80 m apart.')
  if(timber&&options.stairs)throw new RangeError('A span between two decks has no free landing for stairs.')
  if(delta.length()<.5-1e-8||delta.length()>100.000001)throw new RangeError('Use connectors between 0.5 and 100 m apart.')
  delta.normalize()
  if(delta.dot(vector(start.direction))<.99999||delta.dot(vector(end.direction))>-.99999)
    throw new RangeError('The two sockets must face each other along the span.')
  // Portal posts (including the cap) sit outside the plank edges of a suspension bridge.
  const masonry=kind==='archBridge'&&options.profile==='masonry'
  const style=options.style??'covered'
  const trim=(options.roof??(style==='covered'))?.36:style==='truss'?.09:.05
  const margin=timber?trim:kind==='suspensionBridge'?.38:masonry?(options.paving===false?.46:.27):.05
  const limit=Math.min(start.width,end.width)-margin, width=options.width??Math.min(1.25,limit)
  if(!Number.isFinite(width)||width<.8||width>(masonry?6:3)||width>limit+1e-9)
    throw new RangeError('Choose a bridge width that fits both sockets.')
  return {kind,points:[a,b],options:{...options,width,startY:start.position.y,endY:end.position.y}}
}

export function approachTo(kind, slot, run, options={}) {
  const b=socket(slot)
  const ranges={ladder:[.37,.68,1.45],climbingNet:[.62,1.32,3.5],slide:[.46,.76,1.45],shoreRamp:[.8,3,3],road:[.8,8,8],paving:[.22,6,6]}
  if(!Object.hasOwn(ranges,kind))throw new RangeError('Choose a ladder, climbing net, slide, road, paving or shore ramp.')
  const [lo,hi]=kind==='road'||kind==='paving'?[.5,100]:axisLimits(kind)
  if(!Number.isFinite(run)||run<lo||run>hi)throw new RangeError('Choose a horizontal run from '+lo+' to '+hi+' m.')
  const [min,target,max]=ranges[kind],width=options.width??Math.max(min,Math.min(slot.width,target))
  if(!Number.isFinite(width)||width<min||width>max||width>slot.width+1e-9)throw new RangeError('The approach is wider than its socket or outside its working range.')
  const a={x:b.x+slot.direction.x*run,z:b.z+slot.direction.z*run}
  if(kind==='paving'){
    const crossSlope=-(slot.paving?.crossSlope??0)
    if(!Number.isFinite(crossSlope)||options.crossSlope!==undefined&&options.crossSlope!==crossSlope)
      throw new RangeError('Keep the paving cross slope of its socket.')
    return {kind,points:[a,b],options:{rows:Math.min(3,Math.max(1,Math.floor(width/.26))),
      ...options,width,endY:slot.position.y,crossSlope}}
  }
  if(kind==='road'){
    const crossfall=slot.road?.crossfall??0
    if(options.profile==='bridge'||(options.crossfall!==undefined&&options.crossfall!==crossfall))
      throw new RangeError('A road approach needs a ground profile with the same crossfall as its socket.')
    // An approach always ends at its socket. If it joins the far end of
    // an existing run, positive and negative cross-section offsets swap.
    const profile={...slot.road}
    if(slot.id==='end'&&['left','right'].includes(profile.sidewalk))
      profile.sidewalk=profile.sidewalk==='left'?'right':'left'
    if(options.profile&&options.profile!=='street'){
      delete profile.sidewalk
      delete profile.sidewalkWidth
      delete profile.sidewalkPattern
    }
    return {kind,points:[a,b],options:{...profile,...options,width,endY:slot.position.y,crossfall}}
  }
  return {kind,points:[a,b],options:{...options,width,endY:slot.position.y}}
}
