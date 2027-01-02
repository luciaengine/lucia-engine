import type { Box3, BufferGeometry, Color, ColorRepresentation, Group, Material, Matrix4, Object3D, Vector3 } from 'three'

/** Local plan coordinates in metres. Y is elevation. */
export interface Point { x: number; z: number }
export interface Position extends Point { y: number }
export type HeightAt = (x: number, z: number) => number
/** Absolute water elevation in local metres. Return null for dry ground. */
export type WaterAt = number | ((x:number, z:number) => number | null)
export interface CollisionMesh { readonly positions:Float32Array; readonly indices:Uint32Array }
export interface SurfaceHit { y:number; normal:Position; triangle:number; inside:boolean }
export interface Clearance { below?:number; above?:number }
export interface TerrainMesh extends CollisionMesh {
  hitsAt(x:number,z:number):SurfaceHit[]
  heightAt(x:number,z:number,ceiling?:number):number|null
  intersects(points:readonly Position[],options?:Clearance):boolean
  lift(points:readonly Position[],options?:Clearance):number
}
export interface Terrain {
  heightAt:HeightAt
  waterAt?:WaterAt
  meshes?:readonly TerrainMesh[]
  /** Highest rock surface eligible as ground. All layers are still tested for clearance. */
  ceiling?:number
}
/** Optional fixed rigid transform from a Y-up plot in metres into the host scene. */
export interface SurveyFrame { localToWorld?:Matrix4 }
export interface RadialSite extends Terrain {
  localToWorld: Matrix4
  waterAt?: (x:number,z:number)=>number|null
  toWorld(point:Position):Vector3
  toLocal(point:Position):Vector3
}
/** Radial callbacks take a world-space unit direction and return metres above the reference sphere. */
export function createRadialSite(options:{
  radius:number; center?:Position; up:Position; forward:Position
  heightAt:(direction:Position)=>number
  waterAt?:number|((direction:Position)=>number|null)
  waterMask?:(direction:Position)=>boolean
}):RadialSite
export function createTerrainMesh(source:BufferGeometry|Object3D,options?:SurveyFrame):TerrainMesh
export interface FloorSample {
  id:string|null; partId:string|null; role:string; source:'terrain'|'mesh'|'structure'
  floorY:number; groundY:number; waterY:number|null; depth:number; headroom:number
  blocked:boolean; mode:'walk'|'wade'|'swim'
}
export interface WalkSurface {
  add(id:string,plan:Plan|SiteData|{surfaces:readonly Surface[];arch?:StoneArch;culvert?:CulvertProfile}):CollisionMesh
  /** Replace one registered survey atomically, retaining its priority at shared seams. */
  replace(id:string,plan:Plan|SiteData|{surfaces:readonly Surface[];arch?:StoneArch;culvert?:CulvertProfile}):CollisionMesh
  remove(id:string):boolean
  clear():void
  sample(x:number,z:number,feetY?:number):FloorSample
}
export function createWalkSurface(terrain?:HeightAt|Terrain, options?:{
  stepHeight?:number; bodyHeight?:number; swimDepth?:number
}):WalkSurface
export interface Wetness {
  update(waterAt?:WaterAt):Wetness
  dispose():void
}
export function createWetness(root:Object3D,waterAt:WaterAt,options?:SurveyFrame & {band?:number;strength?:number}):Wetness
export type Side = 'left' | 'right' | 'both' | 'none'
interface Seed { seed?: number }
export type Detail = 'low'|'full'
export type FragmentKind = 'fallenCapital'|'columnDrum'|'entablature'|'archSpringer'
export type MachineKind = 'treadwheelCrane'|'lineShaft'|'houseHoist'
export type DetailFor<K extends Kind> = K extends FragmentKind|MachineKind ? Detail|'medium' : Detail
interface MachineOptions extends Seed { detail?:DetailFor<MachineKind>; brake?:boolean }
export type StoneReuse = 'none'|'sockets'|'platform'|'leanTo'
interface FragmentOptions extends Seed { detail?:DetailFor<FragmentKind>; reuse?:StoneReuse }
interface Seeded extends Seed { detail?: Detail }
interface Size extends Seeded { width?: number; height?: number }
interface Rods extends Seeded { diameter?: number; height?: number; spacing?: number }
interface Masonry extends Size { coping?: boolean }
interface Bridge extends Seeded {
  width?: number; startY?: number; endY?: number; deckRise?: number
  freeboard?:number; headroom?:number
  plankWidth?: number; gap?: number; railingHeight?: number; bay?: number
}
interface Access extends Size { endY?: number }
interface Bed extends Size { finish?: 'cedar'|'green'|'charcoal'; soil?: boolean
  trellis?: 'none'|'grid'|'diamond'; trellisHeight?:number; lattice?:number }
interface Wires extends Seeded {
  height?: number; bay?: number; rows?: number; sag?: number; postWidth?: number; wireDiameter?: number
}
type Fabric='sand'|'sage'|'rust'
type Roof='verdigris'|'clay'|'slate'
export type PortName='start'|'end'|'left'|'right'
interface Lattice extends Seed {
  bay?: number; trellisHeight?: number; lattice?: number; plinthHeight?: number
}
interface Railings extends Seed {
  width?: number; bay?: number; railing?: Side; railingHeight?: number
  railStyle?: 'rail' | 'cross' | 'rope' | 'picket' | 'horizontal'; railCount?: number
}
interface SplitRail extends Seed {
  gate?: boolean; gateWidth?: number; height?: number; section?: 'split' | 'round' | 'half' | 'square'
  bay?: number
}
export interface FenceSectionOptions extends Seeded {
  layout?:'bay'|'gate'; posts?:'both'|'start'|'end'|'none'
  height?:number; rows?:2|3|4; section?:SplitRail['section']
}
export interface FenceFitting { id:string; support:string; position:Position; mountPoint:Position }
export interface FenceJoinery {
  layout:'bay'|'gate'; span:number; clearWidth:number; tangent:Position; normal:Position
  bearings:{id:string; end:'start'|'end'; external:boolean; position:Position; width:number; depth:number; bottomY:number; topY:number}[]
  mortises:{member:string;support:string;external:boolean;position:Position;width:number;height:number;depth:number}[]
  contacts:{member:string;support:string;external:boolean;position:Position;gap:number}[]
  hinges:FenceFitting[]; latch?:FenceFitting
  swing?:{hinge:Position;direction:Position;maxAngle:number;span:number;depth:number;strapDepth:number}
  infill?:{from:Position;to:Position;height:number;normal:Position}
  diagnostics:{valid:boolean;contactCount:number;maxGap:number;minimumGroundGapM:number;triangles:number}
}
export function planFenceSection(points:readonly Point[],options?:FenceSectionOptions,terrain?:HeightAt|Terrain):FenceJoinery
interface Panels extends Seed {
  height?: number; bay?: number; rows?: number; postWidth?: number
  picketWidth?: number; gap?: number
  gate?: boolean; gateWidth?: number; gateAngle?: number
  openings?: readonly { atM?: number; widthM?: number; leafMode?: 'open' | 'closed' | 'none'; swingDeg?: number }[]
}
interface Slabs extends Seed { width?: number; rows?: number; slabLength?: number }
export interface PoolOptions extends Seeded {
  width?: number
  floor?: 'flat'|'slope'
  depth?: number
  shallowDepth?: number
  entry?: 'wide'|'ledge'|'corner'|'none'
  finish?: 'mosaic'|'sand'|'basalt'|'terracotta'
  stone?: 'limestone'|'slate'|'sandstone'
  copingWidth?: number
  cover?: 'none'|'slatted'
  /** Fraction closed, from 0 to 1. */
  progress?: number
}
export interface PoolPlan {
  length:number; width:number; rimY:number; waterY:number; copingWidth:number; wallWidth:number
  foundationY:number; entryLength:number; stepCount:number
  floor:'flat'|'slope'; depth:number; shallowDepth:number; slopeStart:number
  entry:NonNullable<PoolOptions['entry']>; finish:NonNullable<PoolOptions['finish']>
  stone:NonNullable<PoolOptions['stone']>; area:number; volume:number
}
export interface PoolCover {
  type:'slatted'; progress:number; radius:number; coreRadius:number; pitch:number; count:number
  width:number; tip:Position; drum:Position; direction:Position
}
export interface EstateFenceOptions extends Seeded {
  style?:'scroll'|'plain'|'timber'
  masonry?:'stone'|'brick'|'none'
  finial?:'flat'|'ball'|'pyramid'
  height?:number; plinth?:number; bay?:number; spacing?:number
  gate?:'none'|'single'|'double'; gateWidth?:number; gateAt?:number; gateAngle?:number; secondAngle?:number
}
export type RailStyle = 'iron' | 'pipe' | 'cross' | 'lattice' | 'rails' | 'picket'
export interface MasonryEnd {
  flushCut?:boolean
  copingInset?:number
  support?:'terminal'|'shared'|'none'
}
interface Jointed extends Size { ends?:{start?:MasonryEnd; end?:MasonryEnd} }
export interface VineyardWallOptions extends Jointed {
  finish?: 'sandstone'|'rubble'; niches?: 'none'|'single'|'each'
  side?: 'left'|'right'; buttresses?:boolean; courseHeight?:number; bay?:number
  passage?:boolean; openingAt?:number; openingWidth?:number; openingHeight?:number
  parapet?: 'none'|RailStyle|'turned'|'panel'|'battlement'; railingHeight?:number; railBay?:number
  /** Clear gap between two merlons of a battlement, 0.25–1.2 m. */
  gapWidth?:number
  /** Top of each merlon: a projecting coping (default) or plain wall stones. */
  merlonCap?:'coping'|'none'
  /** Host palettes of 1–32 colors. Trim covers copings, caps, jambs, sills and arch stones. */
  stoneColors?:readonly (number|Color)[]; trimColors?:readonly (number|Color)[]
}
export interface OptionsByKind {
  stonePath:Seeded & {profile?:'flags'|'coursed'|'cobbles'|'earth'|'rill'; walls?:'left'|'right'|'both'|'none'
    width?:number; wallWidth?:number; wallHeight?:number; gap?:number; stoneSize?:number; waterDepth?:number; headroom?:number}
  vault:Seeded & {mode?:'passage'|'sluice'; width?:number; springHeight?:number; rise?:number; wallThickness?:number
    pierWidth?:number; centerPierWidth?:number; wingLength?:number; parapetHeight?:number
    gateLift?:number; gateLifts?:readonly [number,number]; gateHeight?:number; stone?:'limestone'|'sandstone'|'brick'}
  labyrinth:Size & {circuits?:number; laneWidth?:number; blockLength?:number; hand?:'left'|'right'}
  bondedWall:Size & {shape?:'run'|'corner'|'bed'|'backed'; cells?:number; returnEnd?:'start'|'end'; finish?:'brick'|'rubble'
    depth?:number; bedHeight?:number; courseHeight?:number; blockLength?:number; soil?:boolean; coping?:boolean; render?:number}
  gazebo:Seeded & {shape?:'octagon'|'square'|'hexagon'; radius?:number; steps?:number; baseRise?:number; stairWidth?:number
    height?:number; roofRise?:number; roof?:'slate'|'shingle'|'clay'; stone?:'limestone'|'sandstone'
    infill?:'lattice'|'baluster'|'none'; freeboard?:number}
  plaza:Seeded & {shape?:'rectangle'|'corner'|'triangle'|'island'|'grate'|'parterre'; sectors?:number; pedestal?:boolean; pattern?:'diamonds'|'chevron'|'bond'|'medallion'
    width?:number; settSize?:number; openingRatio?:number; clearance?:number; levelY?:number; headroom?:number}
  playFrame:Seeded & {mode?:'swing'|'net'|'arch'; width?:number; topHeight?:number; frameDepth?:number; seatCount?:1|2
    seatWidth?:number; seatDepth?:number; ropeLength?:number; angle?:number; seatSpacing?:number; braceHeight?:number
    deckHeight?:number; railHeight?:number; ropeSpacing?:number; sag?:number; frameBay?:number
    rise?:number; rungSpacing?:number; railRadius?:number}
  shelter:Size & {profile?:'cycle'|'stop'|'shed'|'market'; bay?:number; eaveHeight?:number; roofShape?:'gabled'|'hipped'
    roof?:'timber'|'clay'|'slate'; stoneBases?:boolean; plinthHeight?:number; weatherboard?:boolean
    sideWalls?:boolean; paving?:boolean; racks?:boolean; rackSpacing?:number}
  radialSteps:Seeded & {mode?:'fan'|'amphitheater'; radius?:number; rise?:number; steps?:number
    tread?:number; openingAngle?:number; landingDepth?:number; stone?:'limestone'|'sandstone'}
  arborGate:Seeded & {gate?:'single'|'double'|'none'; style?:'board'|'stake'|'picket'; depth?:number
    gateAngle?:number; secondAngle?:number; gateHeight?:number; height?:number; spacing?:number; gap?:number; braces?:boolean}
  greenhouse:Seeded & {profile?:'gable'|'arched'|'tunnel'; skin?:'film'|'glass'; width?:number; height?:number
    eaveHeight?:number; plinthHeight?:number; bay?:number; door?:'open'|'leaf'|'none'; doorAt?:'start'|'end'
    doorWidth?:number; doorHeight?:number; doorAngle?:number; roofVents?:boolean; ventAngle?:number}
  ruinBridge:Seeded & {foundation?:'ruins'|'sound'; waterLevel?:number}
  quay:Seeded & {width?:number; height?:number; waterLevel?:number; stairs?:boolean|number[]}
  landingStage:Seeded & {width?:number; freeboard?:number; waterLevel?:number}
  weir:Seeded & {bay?:number; rise?:number; waterLevel?:number}
  fishWeir:Seeded & {height?:number; spacing?:number; throat?:number; waterLevel?:number}
  /** The survey length gives the exposed height on level ground, 5–7 m. */
  fallenCapital:FragmentOptions & {tilt?:number}
  /** The survey length gives the diameter, 4–7 m. */
  columnDrum:FragmentOptions & {pose?:'standing'|'fallen'}
  entablature:FragmentOptions
  archSpringer:FragmentOptions
  treadwheelCrane:MachineOptions & {lift?:number}
  lineShaft:MachineOptions & {wheelAngle?:number; waterLevel?:number}
  houseHoist:MachineOptions & {lift?:number}
  shipMill:Seeded & {
    /** Kilograms borne by each hull, including its share of the wheel and load. */
    houseMass?:number; outriggerMass?:number
    /** Absolute river surface and bank hinge elevations in metres. */
    waterLevel?:number; bankY?:number; wheelAngle?:number
  }
  waterMill:Seeded & {
    /** Bank to river front, 3.6–10 m. */
    width?:number
    /** Floor to eaves, 2.3–4.5 m. */
    height?:number
    /** Side of the path that lies over the river. */
    waterSide?:'right'|'left'
    /** Absolute water level. Overrides `terrain.waterAt`. */
    waterLevel?:number
    /** Least height from the water to the floor beams. The wheel sets the minimum. */
    clearance?:number
    wheelRadius?:number; wheelWidth?:number; wheelDip?:number; paddles?:number
    /** Built pose in degrees, 0–360. */
    wheelAngle?:number
    bay?:number; roof?:'gabled'|'hipped'; roofPitch?:number; walls?:'framed'|'boarded'}
  timberBridge:Seeded & {style?:'covered'|'truss'|'deck'; roof?:boolean; stairs?:boolean; supportBents?:number
    railing?:'both'|'left'|'right'|'none'; width?:number; deckRise?:number; plankWidth?:number; gap?:number
    bay?:number; railingHeight?:number; trussHeight?:number; deckThickness?:number; stringerDepth?:number
    clearHeight?:number; roofRise?:number; freeboard?:number; maxGrade?:number; camber?:number; headroom?:number
    startY?:number; endY?:number}
  basin: Seeded & {shape?:BasinShape; source?:BasinSource; width?:number; depth?:number; rimWidth?:number
    stone?:'limestone'|'sandstone'|'slate'; fill?:number; entry?:boolean; courseHeight?:number
    tapAt?:'side'|'start'|'end'; slotDrain?:boolean; timberCoping?:boolean; bowlHeight?:number; bowlRatio?:number}
  driveway: Seeded & {trackWidth?:number; trackSpacing?:number; slabLength?:number; jointGap?:number
    thickness?:number; clearance?:number; maxGrade?:number; maxCrossSlope?:number; startY?:number; endY?:number}
  roundabout: Seeded & {arms?:3|4; island?:'open'|'gravel'|'paved'; markings?:'zebra'|'none'
    width?:number; islandRadius?:number; laneWidth?:number; cornerRadius?:number; levelY?:number
    shoulderWidth?:number; gutterWidth?:number; kerbHeight?:number; crossfall?:number
    blockLength?:number; headroom?:number}
  roadJunction: Seeded & {width?:number; arms?:3|4; side?:'left'|'right'; branchProfile?:'path'|'country'
    branchWidth?:number; branchLength?:number; cornerRadius?:number; levelY?:number
    grade?:number; maxGrade?:number; branchAngle?:number; startY?:number; endY?:number
    shoulderWidth?:number; gutterWidth?:number; kerbHeight?:number; crossfall?:number
    branchCrossfall?:number; branchShoulderWidth?:number; blockLength?:number; headroom?:number}
  culvert: Seeded & {width?:number; clearSpan?:number; clearHeight?:number
    wingLength?:number; skew?:number; inlet?:'left'|'right'; startY?:number; endY?:number; paving?:boolean}
    & ({inletY:number; outletY:number; fall?:never}|{fall?:number; inletY?:number; outletY?:never}|{fall?:number; inletY?:never; outletY?:number})
  revetment: Seeded & {bay?:number; waterSide?:'left'|'right'; pileShape?:'round'|'square'
    freeboard?:number; embedDepth?:number} & ({height?:number; topY?:never}|{topY:number; height?:never})
  drain: Seeded & {width?:number; depth?:number; blockLength?:number; minFall?:number
    cover?:'grate'|'open'|'slot'|'gravel'; outlet?:'auto'|'start'|'end'
    sections?:readonly {center:Position; across:Position}[]}
  road: Seeded & ({
    width?:number; startY?:number; endY?:number
    crossfall?:number; maxGrade?:number; shoulderWidth?:number; gutterWidth?:number
    kerbHeight?:number; blockLength?:number; headroom?:number
  } & (({profile?:'street'; inlets?:readonly StreetInlet[]; crossings?:readonly StreetCrossing[]} & SidewalkOptions)
    | {profile:'country'|'path'; inlets?:never; crossings?:never; sidewalk?:never; sidewalkPattern?:never; sidewalkWidth?:never})
    | { profile:'bridge'; width:number; sections:readonly (readonly [Position,Position])[] })
  gardenPortal: Omit<VineyardWallOptions,'passage'> & {
    wingProfile?:'level'|'stepped'; wingDrop?:number
    roof?:'none'|'clay'
    gate?: 'none'|'single'|'double'; door?: 'iron'|'oak'|'green'; gateAngle?: number; secondAngle?: number
  }
  terraceStairs: Size & { layout?:'single'|'double'; courtWidth?:number; rise?: number; wings?:number; targetRiser?:number; railingHeight?:number; railing?: 'none'|'iron'|'pipe'|'cross'; stone?:'limestone'|'sandstone' }
  rotunda: Seeded & { radius?:number; height?:number; columns?:6|8|10; steps?:1|2|3; stone?:'limestone'|'sandstone'; roof?:'none'|'verdigris'|'slate' }
  arcade: Jointed & { bay?:number; shape?:'round'|'pointed'; condition?:'intact'|'ruin'; finish?:'sandstone'|'rubble'; sill?:number }
  vineyardWall: VineyardWallOptions
  balustrade: Jointed & { style?:'turned'|'panel'; bay?:number; spacing?:number; stone?:'limestone'|'sandstone'|'travertine'; spheres?:boolean }
  terraceRail: Seeded & { style?: RailStyle; bay?: number; height?: number; spacing?: number }
  deadHedge: Size & { style?: 'brush'|'prunings'; stakes?: 'wood'|'metal'; spacing?: number; density?: number }
  wattle: Rods
  hurdle: Omit<Rods,'spacing'> & { bay?: number }
  livingWillow: Rods & { sprouts?: boolean }
  fascine: Omit<Rods,'height'> & { layers?: number }
  dryStone: Size & { blockLength?: number; courseHeight?: number; batter?: number
    coping?: boolean | 'flat'; capThickness?: number; capOverhang?: number
    /** Interior flat coping joints in metres, measured along the path. */
    capStations?: readonly number[]
    /** Target flat slab length in metres, as an alternative to capStations. */
    capLength?: number }
  gabion: Size & { bay?: number; stoneSize?: number; meshSize?: number }
  boulders: Size & { spacing?: number; sizeVariation?: number; geology?: 'granite'|'limestone'|'sandstone' }
  polygonal: Masonry & { stoneSize?: number; gap?: number }
  courtWall: Masonry & { field?: 'plaster'|'brick'; capStyle?: 'stone'|'tile'; bay?: number; plinthHeight?: number; capOverhang?: number }
  archBridge: Bridge & { rise?: number; railing?: Side; profile?:'timber'|'masonry'
    springYStart?:number; springYEnd?:number; paving?:boolean
    clearSpan?:number; clearRise?:number; parapet?:'none'|'stone'|'balusters'; parapetHeight?:number }
  suspensionBridge: Bridge & { sag?: number; towerHeight?: number }
  steppingLogs: Rods & { scatter?: number; sizeVariation?: number; heightVariation?: number }
  ropeRail: Omit<Rods,'spacing'> & { bay?: number; ropeDiameter?: number; sag?: number; rows?: number; infill?: 'net'|'rails' }
  roseArch: Size & { finish?: 'green'|'black'|'ivory'; frame?:'timber'|'metal'
    trellis?:'none'|'grid'|'diamond'; tieSpacing?:number; lattice?:number }
  pavilion: Size & { deckRise?: number; freeboard?:number; rise?: number; railing?: Side; roof?: Roof }
  shadeSail: Size & { sag?: number; rise?: number; fabric?: Fabric; mount?:'masts'|'wall' }
  raisedBed: Bed
  planter: Bed
  pool: PoolOptions
  poolCoping: Size & { depth?: number; radius?: number; slabLength?: number; stone?: 'limestone'|'slate'|'sandstone' }
  bench: Size & { frame?: 'wood'|'iron'; arms?: boolean; back?: boolean }
  table: Size & { frame?: 'wood'|'iron' }
  lounge: Size & { frame?: 'charcoal'|'wood'; back?: boolean; fabric?: Fabric }
  parasol: Seeded & { height?: number; rise?: number; ribs?: number; fabric?: Fabric; stripes?: boolean; valance?: boolean }
  playTower: Access & { roof?: Roof|'none'; headroom?: number; railingHeight?: number; openings?: readonly PortName[] }
  ladder: Access & { spacing?: number; rungs?: 'flat'|'round'; handles?: boolean }
  climbingNet: Access & { spacing?: number; sag?: number }
  slide: Access & { color?: 'rust'|'honey'|'teal' }
  balanceBeam: Size & { section?: 'flat'|'round' }
  sandbox: Size & { shape?:'box'|'round'|'boat'; shade?:boolean; shadeHeight?:number; fabric?:Fabric }
  rainBarrel: Seeded & { height?: number; fill?: number; pipe?: boolean; style?: 'oak'|'steel' }
  compostBin: Size & { fill?: number; open?: boolean; bays?: number }
  clothesline: Size & { rows?: number; sag?: number }
  bedEdge: Seeded & { height?: number; spacing?: number; finish?: 'corten'|'black'|'zinc' }
  wireTrellis: Wires & { mount?: 'posts'|'wall'; standOff?: number; side?: 'left'|'right'
    rowHeights?:readonly number[]; rowSags?:readonly number[] }
  vineArbor: Wires & { width?: number; sideRows?:number; overhang?:number; supportWidth?:number
    mount?:'posts'|'wall'; projection?:number; mountHeight?:number; bracketStations?:readonly number[]; side?:'left'|'right' }
  estateFence: EstateFenceOptions
  yardFence: Seeded & { style?: 'picket'|'stake'|'board'|'lattice'|'paddock'; rows?: 2|3|4; lathSpacing?: number; height?: number; bay?: number; gap?: number; gate?: 'none'|'single'|'double'; gateWidth?: number; gateAt?: number; gateAngle?: number; secondAngle?: number }
  pergola: Lattice & { canopy?:'cloth'|'none'; fabricColor?:'terracotta'|'sand'|'ivory'|'sage'; clothSagM?:number; stonePiers?:boolean; width?: number; supportWidth?: number; postWidth?:number; height?: number; spacing?: number; trellis?: Side; plinth?: Side; braces?: 'all' | 'alternate' | 'ends' | 'none' }
  trellis: Lattice & { plinth?: 'left' | 'none' }
  boardwalk: Railings & { deckRise?: number; freeboard?: number; maxGrade?: number; headroom?:number; plankWidth?: number; plankGap?: number; pattern?: 'across' | 'along' }
  shoreRamp: Seeded & { width?:number; startY?:number; endY?:number; maxGrade?:number; headroom?:number; railing?:Side; railingHeight?:number }
  stairs: Railings & { rise?: number; targetRiser?: number }
  wall: Masonry & { courseHeight?: number; blockLength?: number; openingWidth?: number
    profile?:'coursed'|'parapet'; bay?:number; pierCapWidth?:number; pierHeight?:number; endPierHeight?:number }
  paving: Slabs & {gap?:number; startY?:number; endY?:number; crossSlope?:number}
  stoneStairs: Seed & { width?: number; steps?: number } & ({rise?:number;endY?:never}|{rise?:never;endY:number})
  platform: Slabs & { height?: number }
  ramp: Slabs & { rise?: number }
  hillside: Slabs & { targetRiser?: number }
  stepping: Seed & { width?: number; spacing?: number; height?: number; scatter?: number; sizeVariation?: number }
  edging: Seed & { width?: number; blockLength?: number; height?: number; gap?: number }
  worm: SplitRail & { layers?: number; spread?: number }
  stake: SplitRail & { layers?: number; spread?: number }
  'post-rail': (SplitRail & { rows?: number; layout?:never; posts?:never }) |
    (FenceSectionOptions & {layout:'bay'|'gate'; gate?:never; gateWidth?:never; bay?:never})
  skigard: SplitRail & { spacing?: number; height?: number; density?: number; direction?: 1 | -1 }
  hybrid: SplitRail & { layers?: number; height?: number; transition?: number }
  picket: Panels
  pointed: Panels
  ranch: Panels
  privacy: Panels
  horizontal: Panels
  cross: Panels
  rope: Panels
  palisade: Seed & { style?: 'border' | 'retaining' | 'pointed' | 'roll' | 'split'; height?: number; diameter?: number; foundation?: boolean }
  chestnut: Seed & { height?: number; bay?: number; rows?: number; gap?: number; binding?: 'rope' | 'wood' | 'wire' }
  hedge: Seed & { species?: 'hornbeam' | 'yew' | 'boxwood' | 'cherry-laurel'; width?: number; height?: number; growth?: number; trim?: number }
}
export type Kind = keyof OptionsByKind
export const kinds: readonly Kind[]
export interface Part {
  id: string
  role: string
  material: string
  bounds: {min: Position; max: Position}
  /** Shared envelope when collision must stay stable across detail levels. */
  colliderBounds?: {min: Position; max: Position}
  triangleStart?: number
  triangleCount?: number
  /** Optional second range in the endgrain batch, in triangles. */
  cutStart?: number
  cutCount?: number
  /** Clear aperture across the flats of an open spout, in metres. */
  boreDiameter?: number
  from?: Position
  to?: Position
  stationStart?: number
  stationEnd?: number
  bottomY?: number
  topY?: number
  jointEnd?: 'start'|'end'
  jointEnds?: ('start'|'end')[]
  terminalSupport?: boolean
  [key: string]: unknown
}
export interface Connector {
  id:string; position:Position; direction:Position; width:number; boreDiameter?:number
  track?:'left'|'right'; side?:number
  driveway?:Pick<DrivewayProfile,'trackWidth'|'trackSpacing'|'slabLength'|'jointGap'>
  paving?:{crossSlope:number}
  timberBridge?:{style:TimberBridgeProfile['style']; width:number; deckThickness:number}
  road?:SidewalkOptions & {profile:'street'|'country'|'path'; crossfall:number; shoulderWidth:number; gutterWidth?:number; kerbHeight?:number}
}
export interface Footing { id?:string; position:Position; embed:number; waterY?:number|null }
export interface Surface { id?:string; role:string; cell?:number; points:Position[]; joint?:boolean; below?:number }
export interface Guide { id:string; points:Position[]; radius:number; rowHeight?:number; sag?:number; location?:string; row?:number }
export interface SupportAxis {station:number; left:Position; right:Position}
/** Pole positions are at grade, wall and roof positions on the mount face,
 * socket positions at the existing wire seat. Optional across fixes strand order. */
export type WireAnchor = { id:string; position:Position; across?:Position } & (
  {mount:'pole'; height?:number} |
  {mount:'roof'; normal:Position; height?:number} |
  {mount:'wall'|'socket'; normal:Position}
)
export interface WireOptions {
  up?:Position; detail?:Detail; strands?:number; spacing?:number; wireDiameter?:number
  /** Maximum departure below each straight chord, in metres. */
  sag?:number|readonly number[]
}
export interface WireAttachment {
  id:string; supportId:string; strand:number; position:Position; mountPoint:Position; direction:Position
}
export interface WireGuide extends Guide {
  spanId:string; strand:number; startId:string; endId:string; sag:number; lowest:Position; bounds:Part['bounds']
}
export interface WireSupport {
  id:string; mount:WireAnchor['mount']; position:Position; normal:Position; across:Position
  center:Position; attachments:WireAttachment[]; bounds:Part['bounds']
}
export interface WireSpan {
  id:string; startId:string; endId:string; guides:WireGuide[]; bounds:Part['bounds']; lowest:Position
}
export interface WireSurvey {
  up:Position; supports:WireSupport[]; attachments:WireAttachment[]; spans:WireSpan[]; guides:WireGuide[]
}
export interface WireRun extends Omit<Structure,'plan'> {
  plan:WireSurvey & {kind:'wireRun';closed:false;anchors:Position[];parts:(Part & {instanceIndex?:number})[]}
  /** Translate a mount, keeping its orientation. Returns the changed span IDs. */
  moveAnchor(id:string,position:Position):string[]
}
export function planWireRun(anchors:readonly WireAnchor[],options?:WireOptions):WireSurvey
export function buildWireRun(anchors:readonly WireAnchor[],options?:WireOptions):WireRun
export interface WillowGuide extends Guide {
  origin:[number,number,number]; normal:[number,number,number]; path:[number,number][]; depth:number[]
}
export interface Fastener extends Omit<Connector,'width'> {
  partId:string; guideId:string; sampleIndex:number; mountPoint:Position; hostId:string; stemId:string
}
export interface WallAnchor extends Omit<Connector,'width'> { plate:string; bracket?:number }
export interface VineBracket {
  id:string; station:number; plateId:string; braceId:string; wallLedgerId:string; eavesLedgerId:string; anchorIds:string[]
}
export interface Passage { id:string; station:number; width:number; height:number; points:Position[]; direction:Position }
export interface Hinge extends Omit<Connector,'width'> {
  member:string; support:string; bracket:string; barrel:string; neck:string; strap:string
}
export interface WallFace {
  groundY:number; groundMin:number; groundMax:number; exposedHeight:number
  samples:(Point & {station:number; groundY:number; exposedHeight:number})[]
}
export interface WallSection<F extends WallFace=WallFace & {plinthTopY:number; brickCourses?:number; brickHeight?:number}> {
  index:number; fromStation:number; toStation:number; topY:number; left:F; right:F
}
export interface CrownSpan { from:Position; to:Position; width:number; stationStart?:number; stationEnd?:number }
export interface ParapetPier {
  id:string; end:'start'|'end'|null; station:number; position:Position; width:number; height:number
  capWidth:number; topY:number
}
export interface EndPlane {
  axisPoint:Position; outwardTangent:Position; leftFaceDistance:number; rightFaceDistance:number
  bearingY:number; decorativeOverhang:number; supportOwner:'piece'|'assembly'|'none'
  flushCut:boolean; support:'terminal'|'shared'|'none'; copingInset:number
}
export interface StoneArch {
  profile:'masonry'; clearSpan:number; clearRise:number; paving:boolean; springY:number; crownY:number; springStart:Position; springEnd:Position
  /** Finished road centreline for a host supplying its own paving. */
  deckLine?:Position[]
  /** Finished road sections on an unpaved arch. Only walkable when supplied as surfaces. */
  deckPanels?:(Surface & {a:number;b:number})[]
  clearOutline:Position[]; soffit:Position[][]; keystoneId:string; fitLift:number; clearanceLift:number; deckCrownY:number
  startStation:number;endStation:number;springYStart:number;springYEnd:number;footingStations:{start:number;end:number}
}
export interface SidewalkOptions {
  sidewalk?:'left'|'right'|'both'|'none'
  sidewalkWidth?:number
  sidewalkPattern?:'bond'|'slabs'
}
export interface SidewalkOffsets {
  innerOffset:number; outerOffset:number; minOffset:number; maxOffset:number
}
export interface Sidewalk extends SidewalkOffsets {
  side:'left'|'right'; width:number; pattern:'bond'|'slabs'; tileLength:number; tileWidth:number
  thickness:number; jointWidth:number; partId:string; beddingId:string; tileCount:number
  jointPartId:string; jointCount:number
}
export interface RoadProfile extends Required<SidewalkOptions> {
  up?:Position
  leftSideWidth:number; rightSideWidth:number; leftExtent:number; rightExtent:number; safetyWidth:number
  sidewalkSides:Record<'left'|'right',boolean>
  sidewalkBounds:Record<'left'|'right',SidewalkOffsets & {enabled:boolean; width:number}>
  profile:'street'|'country'|'path'|'bridge'
  width:number; overallWidth:number; shoulderWidth:number; gutterWidth:number
  kerbHeight:number; kerbWidth:number; crossfall:number; maxGrade:number; blockLength:number; headroom:number
  sections:{station:number; center:Position; across:Position}[]
}
export interface StreetInlet { at:number; side:'left'|'right'; length?:number }
export interface StreetCrossing { at:number; side:'left'|'right'; width?:number }
export interface StreetDetails {
  inlets:(Required<StreetInlet> & {id:string; bottom:Position[][]})[]
  crossings:(Required<StreetCrossing> & {id:string; ramp:number; tactileLength:number})[]
}
export type BasinShape = 'round'|'octagon'|'rectangle'|'capsule'|'apse'
export type BasinSource = 'none'|'jet'|'wall'|'tap'|'bowl'
export interface BasinProfile {
  courses:number; tapAt?:'side'|'start'|'end'; timberCoping:boolean
  bowl?:{center:Position; levelY:number; radius:number; waterline:Position[]}
  drain?:{from:Position; to:Position; width:number; slots:number; slotWidth:number
    depth:number; invertId:string; barIds:string[]}
  shape:BasinShape; source:BasinSource; stone:'limestone'|'sandstone'|'slate'
  center:Position; depth:number; fill:number; rimWidth:number; outline:Position[]; holes:Position[][]
  area:number; volume:number
}
export interface BasinWater {
  waterline:Position[]; holes:Position[][]; area:number; depth:number; levelY:number; volume:number
  waterAt:(x:number,z:number)=>number|null
}
export interface HingeSocket {
  id:string; pivot:Position; axis:Position; fixedPartId:string; movingPartId:string; seatPartId?:string; pinPartId?:string
}
interface LeafBounds {bounds:Part['bounds']; colliderBounds:Part['bounds']}
export interface GlazedLeaf {
  pivot:Position; axis:Position; sockets:HingeSocket[]; partIds:string[]; angle:number
  corners:Position[]; restCorners:Position[]; glazingCorners:Position[]; restGlazingCorners:Position[]
  obstruction:LeafBounds & {id:string}
}
export type GreenhouseDoor = {
  end:'start'|'end'; width:number; height:number; threshold:Position; clearOpening:Position[]
  leftJamb:Position; rightJamb:Position; topLeft:Position; topRight:Position
} & ({mode:'open'; angle:0; partIds:string[]; pivot:null; axis:null; corners:null; sockets:[]; obstruction:null}
  | GlazedLeaf & {mode:'leaf'; leafId:string; leafWidth:number; hingePinId:string
    clearance:LeafBounds & {angle:number; openingWidth:number; leafProjection:number; clearWidth:number
      sweptBounds:Part['bounds']; swingPath:Position[]}})
export interface GreenhouseVent extends GlazedLeaf {
  id:string; hingeId:string; from:Position; to:Position; fixedPartIds:string[]
  clearance:LeafBounds & {angle:number; height:number; horizontalInset:number
    aperture:{stationStart:number; stationEnd:number; acrossStart:number; acrossEnd:number}}
}
export interface GreenhouseProfile {
  doorAngle:number; ventAngle:number
  profile:'gable'|'arched'|'tunnel'; skin:'glass'|'film'; length:number; width:number; bay:number
  bayCount:number; eaveY:number; crownY:number; floorY:number; floor:Position[]; floorSections:Surface[]
  sections:{station:number; leftGround:Position; rightGround:Position; eaveLeft:Position; eaveRight:Position
    crown:Position; profile:{across:number; name?:string; point:Position}[]}[]
  door:GreenhouseDoor|null
  vents:GreenhouseVent[]
}
export interface StonePath {
  up?:Position
  profile:NonNullable<OptionsByKind['stonePath']['profile']>; walls:NonNullable<OptionsByKind['stonePath']['walls']>
  width:number; wallWidth:number; wallHeight:number; waterDepth:number
  sections:{station:number; left:Position; right:Position; center:Position; across:Position}[]
}
export interface RillWater {
  depth:number; positions:Float64Array; indices:Uint32Array
  waterAt(x:number,z:number):number|null
}
export interface DrapedCanopy {
  mode:'draped'; color:'terracotta'|'ivory'|'sand'|'sage'; sagM:number
  panels:{id:string; stationStart:number; stationEnd:number; supportIds:string[]; folds:number; sagM:number
    from:{left:Position; right:Position}; to:{left:Position; right:Position}}[]
  attachments:{id:string; role:'cloth-loop'; station:number; side:'left'|'right'; position:Position
    direction:Position; mountPoint:Position; supportId:string}[]
}
export interface TwinTerrace {
  layout:'double'; courtWidth:number; courtLength:number; flightWidth:number; axis:{start:Position; end:Position}
  flights:{id:string; centerOffset:number; innerSide:1|-1; entry:Position; exit:Position}[]
  lowerCourt:{from:number; to:number; floorStartY:number; floorEndY:number; corners:Position[]}
  upperLanding:{from:number; to:number; y:number; corners:Position[]}
  backwall:{station:number; depth:number; topY:number; bottomY:number; corners:Position[]}
}
export interface Gazebo {
  shape:NonNullable<OptionsByKind['gazebo']['shape']>; sides:number; radius:number; center:Position
  orientation:number; deckY:number; deckRadius:number; baseRise:number; datum:number
  eaveY:number; ridgeY:number; height:number; waterY:number|null
  roof:NonNullable<OptionsByKind['gazebo']['roof']>; stone:NonNullable<OptionsByKind['gazebo']['stone']>
  infill:NonNullable<OptionsByKind['gazebo']['infill']>; deck:Position[]
  sections:{index:number; angle:number; footing:Position; deckBearing:Position; eave:Position; ridge:Position}[]
  steps:{id:string; step:number; topY:number; bottom:Position[]; points:Position[]; width:number; inner:number; outer:number}[]
  entrance:{side:number; direction:Position; threshold:Position; clearWidth:number; clearHeight:number; stairWidth:number
    stairStartRadius:number; stepDepth:number; landingDepth:number; stepCount:number; riser:number
    leftJamb:Position; rightJamb:Position; corners:Position[]; openingPostIds:string[]
    landing:{id:string; width:number; depth:number; elevation:number; threshold:Position; points:Position[]}}
  roofSections:{index:number; eave:Position; ridge:Position}[]
  accessClearance:{width:number; height:number; points:Position[]}
}
export interface PortalSection {
  section:number; from:number; to:number; topY:number; corners:Position[]
}
export interface PortalWings {
  profile:'stepped'; requestedDrop:number; effectiveDrop:number; nominalWallHeight:number; wingWallHeight:number
  central:PortalSection; wings:(PortalSection & {side:'left'|'right'})[]
}
export interface Vault {
  mode:'passage'|'sluice'; span:number; width:number; center:Position; xAxis:Position; zAxis:Position
  floorY:number; springY:number; crownY:number; clearHeight:number; springHeight:number; rise:number; wallThickness:number
  gateLift:number; gateHeight?:number; soffit:Position[][]; cover:{points:Position[]}[]
  passages:{id:string; center:Position; clearSpan:number; floorY:number; springY:number; crownY:number
    clearHeight:number; depth:number; portals:Position[]; portalStations:number[]; shellPart:string}[]
  gates:{id:string; openingId:string; lift:number; maxLift:number; clearWidth:number; partIds:string[]; soffitIndex:number; bottomY:number; topY:number; height:number; width:number
    z:number; planks:string[]; blockingPlane:Position[]}[]
}
export interface Labyrinth {
  center:Position; direction:Position; hand:'left'|'right'; laneWidth:number; width:number; height:number
  circuits:number; innerRadius:number; outerRadius:number; route:Position[]; turns:Position[]; length:number
}
export interface BondedWall {
  cells:{index:number; outline:Position[]; soilY:number|null; floor:Position[]|null}[]
  shape:NonNullable<OptionsByKind['bondedWall']['shape']>; finish:'rubble'|'brick'; width:number; depth:number
  topY:number; rimY:number; origin:Position; axis:Position; inside:Position[]
  courses:{bottomY:number; topY:number; through:'length'|'return'}[]
}
export interface Plaza {
  sectors?:number; pedestal?:boolean; radius?:number; connectorRadius?:number; pathWidth?:number
  diskRadius?:number; centerRadius?:number; bedOuterRadius?:number
  beds?:{sector:number; outline:Position[]}[]
  shape:NonNullable<OptionsByKind['plaza']['shape']>
  pattern:NonNullable<OptionsByKind['plaza']['pattern']>|null
  center:Position; outline:Position[]; hole:Position[]
}
export interface SwingSeat {
  id:string; station:number; pivot:Position; axis:Position; partIds:string[]; angle:number
  ropeLength:number; ropeSegmentLength:number; seatWidth:number; seatDepth:number
}
export interface PlayFrame {
  mode:'swing'|'net'|'arch'; axisLength:number; detail:Detail; seed:number; seats:SwingSeat[]
  seatCount?:number; seatWidth?:number; ropeLength?:number; angle?:number; topY?:number; frameDepth?:number
  width?:number; deckHeight?:number; railHeight?:number; ropeSpacing?:number; sag?:number
  frames?:{station:number; deck:Position; rail:Position}[]
  rise?:number; rungSpacing?:number; railRadius?:number; crown?:Position
}
interface AccessPoint {
  id:string; threshold:Position; direction:Position; obstructionIds:string[]
}
export interface Shelter {
  profile:'shed'|'cycle'|'market'|'stop'; width:number; length:number; bay:number; bayCount:number
  floorY:number; eaveY:number; crownY:number; stoneBases:boolean; plinthHeight:number; weatherboard:boolean
  sideWalls:boolean; frontSide:1; padRaise:number; postSize:number; embed:number
  roof:{shape:'hipped'|'gabled'; finish:'clay'|'slate'|'timber'; overhang:number}
  sections:{station:number; leftFoot:Position; rightFoot:Position; leftEave:Position; rightEave:Position; crown:Position}[]
  entrances:(AccessPoint & {bay:number; side:'front'|'back'|'start'|'end'; clearWidth:number; clearHeight:number; corners:Position[]})[]
  accessClearance:(AccessPoint & {width:number; height:number})[]
  racks:{id:string; bay:number; station:number; feet:Position[]; anchorIds:string[]; clearHeight:number; usableWidth:number}[]
  floorSections:Surface[]; pad?:{length:number; width:number; overhang:number; raise:number}
}
export interface MillWheel {
  pivot:Position; axis:Position; partIds:string[]; angle:number
  radius:number; width:number; paddles:number; dip:number
  /** Gaps to the floor beams, the piles on either side and the river bed. */
  clearance:{floor:number; posts:number; bed:number}
}
export interface RuinBridge {
  foundation:'ruins'|'sound'; waterY:number; clearWidth:number; deckPath:Position[]
  pier:{center:Position; width:number; footWidth:number; foundationY:number; bedY:number; waterline:Position[]}
  lanterns:{id:string; position:Position; center:Position; direction:Position}[]
  seams:{kind:'joint'|'ledge'|'fracture'; from:Position; to:Position; normal:Position}[]
  arches:{type:'complete'|'stump'; radius:number; start:Position; end:Position; partIds:string[]}[]
  bearings:{id:string; position:Position; kind:'pocket'|'corbel'|'frame'; station:number}[]
  shoulders:{id:string; position:Position; struts:{id:string; from:Position; to:Position}[]}[]
  fallen:{id:string; position:Position; span:number}[]; soffit:Position[][]
  stairs:{top:Position; foot:Position; count:number; rise:number; going:number}
  tollHouse?:{door:Position; counter:Position; ridge:Position; chimney:Position}
  hoist?:Hoist & {basket:Position; axis:Position; drum:Position; heel:Position; fall:Position
    drumRadius:number; sheaveRadius:number; minHeight:number; maxHeight:number}
}
export interface Quay {
  width:number; waterY:number; topY:number
  sections:{front:Position[]; back:Position[]; foundationY:number}[]
  stairs:{segment:number; count:number; rise:number; going:number; width:number; top:Position; foot:Position}[]
  rings:{id:string; position:Position; direction:Position}[]
  fenders:{id:string; from:Position; to:Position}[]
  wetBand:{bottomY:number; topY:number; faces:{normal:Position; points:Position[]}[]}
}
export interface DrivenPile {
  id:string; foot:Position; head:Position; width:number; bedY:number; waterline?:Position
}
export interface LandingStage {
  waterY:number; deckY:number; width:number; approachWidth:number; berth:Position[]
  piles:DrivenPile[]
  braces:{piles:string[]; center:Position; struts:{partIds:string[]; from:Position; to:Position}[]}[]
  moorings:{id:string; position:Position; top:Position; waterline:Position}[]
}
export interface Weir {
  waterY:number; crestY:number; downstream:Position
  posts:{upright:DrivenPile; rear:DrivenPile; brace:{id:string; from:Position; to:Position}}[]
  bays:{sill:Position[]; crest:Position[]; count:number; boardHeight:number; partIds:string[]
    liftingEyes:{id:string; position:Position; direction:Position}[]}[]
}
export interface FishWeir {
  waterY:number; highY:number; downstream:Position; clearWidth:number; throat:Position[]; chamber:Position
  panels:{name:string; bottomY:number; rows:string[]; stakes:string[]; waterline:Position[]}[]
  stakes:{id:string; radius:number; foot:Position; head:Position; waterline:Position; bedY:number}[]
}
export interface MillHull {
  id:'house'|'outrigger'; mass:number; length:number; beam:number; depth:number
  deckY:number; keelY:number; draught:number; freeboard:number; displacement:number; waterplaneArea:number
  /** Separate closed wetted contour, deck outline and flat bottom in metres. */
  waterline:Position[]; outline:Position[]; bottom:Position[]
}
export interface Hoist { base:Position; sheave:Position; hook:Position }
export interface MillPinion {
  pivot:Position; axis:Position; teeth:number; staves:number; ratio:number; partIds:string[]
}
export interface ShipMill {
  waterY:number; minWaterY:number; maxWaterY:number; downstream:Position; bedClearance:number
  hulls:[MillHull,MillHull]; hoist:Hoist
  chains:{anchor:Position; fairlead:Position; hull:MillHull['id']; stem:string; partIds:string[]}[]
  gangway:{hinge:Position; axis:Position; tip:Position; length:number; width:number; rise:number; partIds:string[]}
  wheel:Omit<MillWheel,'clearance'> & {
    shaft:{from:Position; to:Position; diameter:number; length:number}
    bearings:{id:string; support:string; center:Position}[]
    gear:MillPinion & {spur:MillPinion; runnerRatio:number}
  }
}
export interface WaterMill {
  length:number; width:number; bayCount:number; waterSide:'right'|'left'; walls:'framed'|'boarded'
  waterY:number; clearance:number; underY:number; floorY:number; eaveY:number; crownY:number
  roof:{shape:'gabled'|'hipped'; pitch:number; overhang:number; courses:number; tiles:number}
  piles:{id:string; row:number; station:number; ground:Position; topY:number}[]
  door:{threshold:Position; direction:Position; width:number; height:number; steps:number; riser:number; foot:Position}
  wheel:MillWheel
}
export interface RadialSteps {
  mode:'fan'|'amphitheater'; center:Position; direction:Position; innerRadius:number; outerRadius:number
  entryRadius:number; openingAngle:number; steps:number; rise:number; riser:number; going:number
  landingDepth:number; baseY:number; topY:number; openingWidth:number; floorPartId?:string
  entrySteps?:number; entryRise?:number; entryRiser?:number; entryY?:number; entryStart?:number; entryEnd?:number; rankAngle?:number
}
export interface TimberBridgeProfile {
  style:'covered'|'truss'|'deck'; roof:boolean; stairs:boolean; railing:'both'|'left'|'right'|'none'
  supportBents:number; deckThickness:number; plankWidth:number; gap:number; bayCount:number; deckLine:Position[]
  sections:(SupportAxis & {center:Position; across:Position; forward:Position; deckY:number})[]
  stairApproaches:{end:'start'|'end'; count:number; run:number; topY:number; groundY:number}[]
}
export interface DrainProfile {
  width:number; clearWidth:number; cover:'grate'|'open'|'slot'|'gravel'; depth:number; minFall:number
  bedThickness:number; outlet:'start'|'end'; fall:number
  sections:{station:number; center:Position; across:Position; invert:Position}[]
}
export interface RoadJunction {
  arms:3|4
  branches:{id:'branch'|'opposite'; side:'left'|'right'; branchAngle:number
    origin:Position; crown:Position; transition:Position}[]
  grade:number; branchAngle:number; branchTransition:Position
  sections:{station:number; center:Position; across:Position}[]
  center:Position; branchOrigin:Position; branchCrown:Position; side:'left'|'right'
  branchLength:number; cornerRadius:number; streetWidth:number; branchWidth:number
}
export interface DrivewayProfile {
  trackWidth:number; trackSpacing:number; slabLength:number; jointGap:number
  thickness:number; clearance:number; maxGrade:number; maxCrossSlope:number; sections:SupportAxis[]
}
export interface Roundabout {
  arms:3|4; island:'open'|'gravel'|'paved'; markings:'zebra'|'none'; islandRadius:number
  outerRadius:number; overallWidth:number; cornerRadius:number; center:Position
  ring:Position[]; approaches:Position[][]
}
export interface CulvertProfile {
  width:number; clearSpan:number; clearHeight:number; skew:number; wingLength:number
  paving:boolean; deckLine:Position[]; deckPanels:Surface[]; soffit:Position[][]; cover:{points:Position[]}[]
  inlet:'left'|'right'; grade:number; fall:number; bedThickness:number
  sections:{station:number; center:Position; across:Position; invert:Position; width:number}[]
}
export interface Merlon { from:Position; to:Position; width:number; topY:number }
export interface RailRun {
  style:RailStyle; height:number; bays:{from:Position;to:Position}[]
  posts:{position:Position;base:number;top:number}[]
}
export interface Balustrade {
  style:'turned'|'panel'; stone:'limestone'|'sandstone'|'travertine'
  height:number; width:number; bay:number; spacing:number; spheres:boolean
  bays:(CrownSpan & {count:number})[]
}
export interface Arch {
  position:Position; direction:Position; width:number; center:number; springY:number; crownY:number
}
export interface Portal extends Arch {
  section:number; from:Position; to:Position; depth:number; sillY:number; radius:number; centerY:number
}
export interface ArcadeOpening extends Portal { shape:'round'|'pointed'; centerOffset:number }
export interface Column { id:string; position:Position; radius:number; height:number }
export interface Rotunda {
  center:Position; entrance:Position; radius:number; deckRadius:number; outerRadius:number
  stepRadii:number[]; height:number; roof:'none'|'verdigris'|'slate'; stone:'limestone'|'sandstone'
}
export interface FencePost extends Point {
  id:string; groundY:number; station:number; topY:number; footY:number; size:number; jamb:boolean
}
export interface FenceBay {
  id:string; from:string; to:string; length:number; slope:number; rails:string[]; members:string[]
  plinthTop?:number; courses?:number
}
export interface Leaf { id:string; partIds:string[]; hinge:Position; angle:number; tip:Position; width:number }
export interface YardGate { id:string; mode:'single'|'double'; position:Position; direction:Position; clearWidth:number; lift:number; width:number; at:number; leaves:Leaf[]; clearance:number; maxAngle?:number }
export interface ScrewBrake {
  pivot:Position; axis:Position; face:Position
  /** Shoe travel, closed position and screw pitch, in metres. */
  travel:number; stop:number; pitch:number; partIds:string[]; screwIds:string[]
}
export interface Journal {
  id:string; supportId:string; position:Position; center:Position; radius:number
}
export interface TurningShaft {
  pivot:Position; axis:Position; angle:number; bearings:Journal[]; partIds:string[]
}
export interface HoistPulley {
  pivot:Position; radius:number; angle:number; partIds:string[]
  bearings:{id:string;position:Position}[]
}
export interface HoistRope {
  diameter:number; pitch:number; purchase:1|2
  /** Metres along the centreline. Wrap includes the moving sheave when fitted. */
  length:number; wound:number; fleet:number; run:number; wrap:number; fall:number; standing:number
  tangent:Position; ends:[Position,Position]; path:Position[]
}
export interface HoistingGear {
  lift:number; maxLift:number; lowY:number; lowerRadius:number
  drum:TurningShaft & {radius:number}; heel:HoistPulley; head:HoistPulley
  hook:Position; hookIds:string[]; block:Position; brake:ScrewBrake; rope:HoistRope
  line:{id:string; diameter:number; pitch:number; sides:number; coilSteps:number; quarterSteps:number}
}
export interface TreadwheelCrane extends HoistingGear {
  lower:HoistPulley; tie:Position
  wheel:{pivot:Position; radius:number; width:number; treads:number; ratio:1}
}
export interface HouseHoist extends HoistingGear { landing:Position }
export interface LineShaft {
  waterY:number; brake:ScrewBrake
  wheel:TurningShaft & {radius:number;width:number;paddles:number;dip:number}
  shaft:TurningShaft
  gear:{teeth:number;pins:number;ratio:number;pitchRadius:number;pinionRadius:number;pinRadius:number;
    center:Position;pinion:Position}
  hammer:TurningShaft & {anvil:Position;dogs:Position[];heel:Position;strike:Position;
    dogRadius:number;heelRadius:number;phase:'rest'|'lifting'|'falling'}
  saw:{pivot:Position;axis:Position;radius:number;rod:number;pinRadius:number;crank:Position;pin:Position;
    angle:number;eyes:string[];sashIds:string[];rodIds:string[];guides:{id:string;from:Position;to:Position}[]}
}
export interface StoneHole {
  kind:'dowel'|'clamp'|'socket'
  mouth:Position[]
  bed:Position[]
}
export interface Bearing {
  id:string
  supportId:string
  position:Position
}
export interface Fragment {
  pose?:'standing'|'fallen'
  reuse:StoneReuse
  blocks:{
    id:string
    origin:Position
    axis:Position
    /** Degrees from vertical towards the second survey point. */
    tilt:number
    contacts:{id:string; role?:string; position:Position; toe:Position; embed:number}[]
  }[]
  breaks:{id:string; age:'fresh'|'old'; position:Position}[]
  holes:StoneHole[]
  sockets:(StoneHole & {kind:'socket'; id:string; position:Position; direction:Position; depth:number})[]
  bearings:Bearing[]
}
export interface Plan<K extends Kind = Kind> {
  kind: K
  detail?: DetailFor<K>
  anchors: Point[]
  closed: boolean
  parts: Part[]
  connectors?: Connector[]
  footings?: Footing[]
  guides?: K extends 'livingWillow' ? WillowGuide[] : Guide[]
  fasteners?: K extends 'yardFence'|'estateFence'|'gardenPortal'|'arborGate' ? Hinge[] : Fastener[]
  wallAnchors?: WallAnchor[]
  surfaces?: Surface[]
  clearance?:{lift:number;headroom:number;freeboard:number}
  profile?: K extends 'revetment' ?
    {topMode:'relative'|'absolute';height?:number;topY?:number;bay:number;waterSide:'left'|'right';pileShape:'round'|'square';freeboard:number;embedDepth:number} :
    {startY:number;endY:number;rise?:number;sag?:number;grade?:number;type?:'masonry';clearSpan?:number;clearRise?:number;maxGrade?:number;deckRise?:number;fitLift?:number}
  shoreSill?:string
  startY?:number
  endY?:number
  deckRise?:number
  planting?: Surface
  waterline?: Position[]
  barrel?: RainBarrelPlan
  pool?: PoolPlan
  cover?: PoolCover
  passages?: Passage[]
  gates?: K extends 'yardFence'|'estateFence'|'gardenPortal'|'arborGate'|'post-rail' ? YardGate[] : {atM:number; widthM:number; leafMode:string; swingDeg:number; position:Position; direction:Position}[]
  deckY?: number
  rotunda?:Rotunda
  columns?:Column[]
  stepHeights?:number[]
  stair?:{steps:number; riser:number; going:number; landing:number; rise:number; wings:number; run:number}
  crowns?:CrownSpan[]
  merlons?:Merlon[]
  endPlanes?:{start:EndPlane|null;end:EndPlane|null}
  arch?:StoneArch
  sidewalks?:Sidewalk[]
  road?:RoadProfile
  streetDetails?:StreetDetails
  basin?:BasinProfile
  stonePath?:StonePath
  cloth?:DrapedCanopy
  terrace?:TwinTerrace
  gazebo?:Gazebo
  portalWings?:PortalWings
  vault?:Vault
  bond?:BondedWall
  labyrinth?:Labyrinth
  plaza?:Plaza
  shelter?:Shelter
  playFrame?:PlayFrame
  greenhouse?:GreenhouseProfile
  waterMill?:WaterMill
  ruinBridge?:RuinBridge
  quay?:Quay
  landingStage?:LandingStage
  weir?:Weir
  fishWeir?:FishWeir
  shipMill?:ShipMill
  fragment?:Fragment
  treadwheelCrane?:TreadwheelCrane
  houseHoist?:HouseHoist
  lineShaft?:LineShaft
  radialSteps?:RadialSteps
  arborGate?:{clearWidth:number; depth:number; height:number; rafters:number; header:Position}
  canopy?:{style:'clay'; span:number; depth:number; rows:number; columns:number; ridge:Position}
  timberBridge?:TimberBridgeProfile
  drain?:DrainProfile
  junction?:RoadJunction
  roundabout?:Roundabout
  driveway?:DrivewayProfile
  culvert?:CulvertProfile
  supportWidth?:number
  supportAxes?:SupportAxis[]
  clearWidth?:number
  projection?:number
  mountHeight?:number
  bracketStations?:number[]
  brackets?:VineBracket[]
  joinery?:FenceJoinery
  balustrade?:Balustrade
  rail?:RailRun
  rails?:K extends 'terraceStairs' ? (RailRun & {side:1|-1})[] : unknown
  portal?:Portal
  niches?:Portal[]
  arches?:ArcadeOpening[]
  buttresses?:{station:number; width:number; projection:number; baseY:number; topY:number}[]
  posts?:K extends 'yardFence'|'estateFence' ? FencePost[] : unknown
  bays?:K extends 'yardFence'|'estateFence' ? FenceBay[] : unknown
  courseHeight?:number
  copingStyle?:'flat'
  capThickness?:number
  capOverhang?:number
  capStations?:number[]
  capLength?:number
  copingWidth?:number
  field?:'plaster'|'brick'
  capStyle?:'stone'|'tile'
  piers?: K extends 'wall' ? ParapetPier[] : (WallSection<WallFace> & {end:'start'|'end'|null})[]
  sections?: K extends 'courtWall' ? WallSection[] :
    K extends 'vineyardWall'|'gardenPortal'|'arcade' ? (WallSection<WallFace> & {baseY:number; fieldTopY:number})[] :
    K extends 'dryStone'|'polygonal' ?
    {from:number; to:number; low:number; high:number; value:number; topY:number; baseY?:number}[] : { profileId: 'stairs' | 'ramp' | 'platform'; fromStation: number; toStation: number; startY: number; endY: number; steps?: number; riser?: number; going?: number }[]
  opening?: Arch
  [key: string]: unknown
}
export interface Structure<K extends Kind = Kind> {
  group: Group
  plan: Plan<K>
  stats: { triangles: number; vertices: number; batches: number; members: number; pathLength: number }
  bounds: Box3
  dispose(): void
}
export function buildStructure<K extends Kind>(kind: K, points: readonly Point[], options?: OptionsByKind[K], terrain?: HeightAt|Terrain): Structure<K>
export function axisLimits(kind:'playFrame',options?:OptionsByKind['playFrame']): [number,number]
export function axisLimits(kind:Kind): [number,number] | undefined
export interface AssemblyStep {
  /** Normalised time. The part is seated at start + duration. */
  readonly start: number
  readonly duration: number
  /** Initial offset along local Y, in metres. */
  readonly lift: number
}
export interface AssemblyOptions {
  progress?: number
  lift?: number
  /** Override selected steps once when the rig is created. */
  timing?: (part: Readonly<Part>, proposed: AssemblyStep) => Partial<AssemblyStep> | void
}
export interface AssemblyRig {
  group: Group
  readonly progress: number
  readonly placed: number
  readonly total: number
  /** One entry per member, in plan.parts order. */
  readonly steps: readonly AssemblyStep[]
  setProgress(progress: number): void
  dispose(): void
}
export function createAssemblyRig(model: Structure|WireRun, options?: AssemblyOptions): AssemblyRig
export interface CoverRig {
  group:Group
  readonly progress:number
  readonly radius:number
  readonly tip:Position
  setProgress(progress:number):void
  dispose():void
}
export function createCoverRig(model:Structure<'pool'>):CoverRig
export interface RainBarrelPlan {
  base:Position; axis:Position; height:number; fill:number; waterCenter:Position|null
  sides:number; innerRadii:number[]
}
export interface RainBarrelRig {
  group:Group
  readonly fill:number
  readonly waterCenter:Position|null
  readonly waterline:readonly Position[]
  setFill(fill:number):void
  dispose():void
}
export function createRainBarrelRig(model:Structure<'rainBarrel'>):RainBarrelRig
export interface GateRig {
  group: Group
  readonly clearWidth: number
  readonly leaves: readonly {
    id:string; group: Group; readonly angle:number; hinge:Position; tip:Position
  }[]
  setAngles(first:number,second?:number):void
  /** Current leaf and collider positions in the supplied survey frame. */
  describe(matrix?:Matrix4,include?:Filter):SiteData
  dispose():void
}
export function createGateRig(model:Structure<'yardFence'|'estateFence'|'gardenPortal'|'arborGate'|'post-rail'>):GateRig
export interface MotionChannel {
  readonly id:string
  readonly unit:'deg'|'m'
  readonly min:number
  readonly max:number
  readonly initial:number
  readonly value:number
  readonly partIds:readonly string[]
}
export interface MotionRig {
  group:Group
  readonly channels:readonly MotionChannel[]
  /** Only the named channels change. Invalid commands leave every channel untouched. */
  set(values:Readonly<Record<string,number>>):void
  reset():void
  describe(matrix?:Matrix4,include?:Filter):SiteData
  dispose():void
}
export interface ShipMillRig extends MotionRig {
  /** Elapsed seconds, signed downstream current in m/s and optional absolute gauge elevation. */
  advance(seconds:number, flowSpeed:number, waterLevel?:number):void
}
export function createMotionRig(model:Structure<'shipMill'>):ShipMillRig
export function createMotionRig(model:Structure<'playFrame'|'vault'|'greenhouse'|'waterMill'|'shipMill'|'ruinBridge'|MachineKind>):MotionRig
export interface Placement { id:string; matrix:Matrix4 }
export interface Collider {
  id:string; role:string; material:string
  /** Maps a centred unit cube to the member's conservative bounds. */
  matrix:Matrix4; center:Position; size:Position
}
export interface SiteData {
  barrel?:RainBarrelPlan & {up:Position}
  matrix:Matrix4; colliders:Collider[]; waterline:Position[]; cover?:PoolCover
  connectors:Connector[]; guides:Guide[]; footings:Footing[]; surfaces:Surface[]
  passages:Passage[]; fasteners:(Fastener|Hinge)[]; wallAnchors:WallAnchor[]; planting?:Surface
  rotunda?:Rotunda & {up:Position; steps:Position[]}
  columns?:Column[]
  crowns?:CrownSpan[]
  merlons?:Merlon[]
  endPlanes?:{start:EndPlane|null;end:EndPlane|null}
  arch?:StoneArch
  sidewalks?:Sidewalk[]
  road?:RoadProfile
  streetDetails?:StreetDetails & {up:Position}
  basin?:BasinProfile & {up:Position}
  stonePath?:StonePath
  cloth?:DrapedCanopy
  terrace?:TwinTerrace
  gazebo?:Gazebo
  portalWings?:PortalWings
  vault?:Vault
  bond?:BondedWall
  labyrinth?:Labyrinth
  plaza?:Plaza
  shelter?:Shelter
  playFrame?:PlayFrame
  greenhouse?:GreenhouseProfile
  waterMill?:WaterMill
  ruinBridge?:RuinBridge
  quay?:Quay
  landingStage?:LandingStage
  weir?:Weir
  fishWeir?:FishWeir
  shipMill?:ShipMill
  fragment?:Fragment
  treadwheelCrane?:TreadwheelCrane
  houseHoist?:HouseHoist
  lineShaft?:LineShaft
  radialSteps?:RadialSteps
  arborGate?:Plan<'arborGate'>['arborGate']
  canopy?:Plan<'gardenPortal'>['canopy']
  timberBridge?:TimberBridgeProfile
  drain?:DrainProfile & {up:Position}
  junction?:RoadJunction
  roundabout?:Roundabout
  driveway?:DrivewayProfile
  culvert?:CulvertProfile & {up:Position}
  piers?:ParapetPier[]
  supportWidth?:number
  clearWidth?:number
  supportAxes?:SupportAxis[]
  joinery?:FenceJoinery & {up:Position}
  openings:(YardGate | ((Arch|Portal|ArcadeOpening) & {spring:Position; crown:Position}) | {atM:number; widthM:number; leafMode:string; swingDeg:number; position:Position; direction:Position})[]
}
type Filter=(part:Part)=>boolean
export function describePlacement(plan:Plan, matrix?:Matrix4, include?:Filter):SiteData
export type SnapHit = { id:string; position:Position; distance:number } & (
  {type:'connector'; connector:Connector} |
  {type:'endpoint'; end:'start'|'end'} |
  {type:'segment'; segment:number; t:number} |
  {type:'crossing'; otherId:string; segment:number; otherSegment:number}
)
export interface SnapIndex {
  add(id:string,source:Plan|SiteData|readonly Position[]):void
  nearest(target:Point & {y?:number}, options?:{
    radius?:number; heightTolerance?:number; exclude?:string; types?:readonly SnapHit['type'][]
  }):SnapHit|null
  remove(id:string):boolean
  clear():void
}
export function createSnapIndex(options?:{crossingTolerance?:number}):SnapIndex
export interface Batch<K extends Kind=Kind> {
  group:Group; plan:Plan<K>; detail:DetailFor<K>; ids:string[]; bounds:Box3
  stats:{instances:number; batches:number; triangles:number}
  describe(index:number, include?:Filter):SiteData & {id:string}
  dispose():void
}
export interface Prototype<K extends Kind=Kind> {
  plan:Plan<K>; bounds:Box3; stats:Structure<K>['stats']
  instantiate(placements:readonly Placement[], detail?:DetailFor<K>):Batch<K>
  resources(detail?:DetailFor<K>):{name:string; geometry:BufferGeometry; material:Material; matrix:Matrix4}[]
  dispose():void
}
export function prepareStructure<K extends Kind>(kind:K, points:readonly Point[], options?:OptionsByKind[K], terrain?:HeightAt|Terrain):Prototype<K>
export interface Recipe<K extends Kind> { kind:K; points:Point[]; options:OptionsByKind[K] }
export function roadOnBridge(plan:Plan<'archBridge'|'culvert'>|SiteData, options?:Seeded):Recipe<'road'>
export function createDrainCut(source:Plan<'drain'|'culvert'|'road'>|SiteData, heightAt:HeightAt):HeightAt
export function createRillWater(source:Plan<'stonePath'>|SiteData, depth?:number):RillWater
export function createBasinWater(source:Plan<'basin'>|SiteData, fill?:number):BasinWater
export function drainAlongRoad(source:Plan<'road'>|SiteData, side:'left'|'right', options?:Omit<OptionsByKind['drain'],'sections'>):Recipe<'drain'>
export function spanBetween<K extends 'archBridge'|'suspensionBridge'|'timberBridge'>(kind:K,start:Connector,end:Connector,options?:Omit<OptionsByKind[K],'startY'|'endY'>):Recipe<K>
export function approachTo<K extends 'ladder'|'climbingNet'|'slide'|'shoreRamp'>(kind:K,slot:Connector,run:number,options?:Omit<OptionsByKind[K],'endY'>):Recipe<K>
export function approachTo(kind:'road',slot:Connector,run:number,options?:Omit<Exclude<OptionsByKind['road'],{profile:'bridge'}>,'endY'|'crossfall'>):Recipe<'road'>
export function approachTo(kind:'paving',slot:Connector,run:number,options?:Omit<OptionsByKind['paving'],'endY'|'crossSlope'>):Recipe<'paving'>
export interface Finishes {
  apply(group: Group, options?: {wood?: ColorRepresentation; stone?: ColorRepresentation; relief?: number}): Group
  dispose(): void
}
export function createFinishes(options?: {size?: 128 | 256 | 512 | 1024; seed?: number}): Finishes
