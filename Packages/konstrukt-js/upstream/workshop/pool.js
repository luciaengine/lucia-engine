import { DataTexture, LinearFilter, LinearMipmapLinearFilter, RepeatWrapping, Vector3 } from 'three'
import { clamp, signs, stations, xyz } from './frame.js'
import { poolCover } from './cover.js'

// The clear rectangular opening is the measured space. Dimensions are in metres.
// The wall, bearing ledge and overhanging coping all sit outside that rectangle.
const facing = .018, capHeight = .055, joint = .005
const finishes = {
  mosaic:     { field:0x9ccfc8, band:0x438692, repeat:.8,  roughness:.32 },
  sand:       { field:0xe4cfad, band:0xb9976c, repeat:.65, roughness:.83 },
  basalt:     { field:0x62747b, band:0xb4c5c6, repeat:1.2, roughness:.51 },
  terracotta: { field:0xc37953, band:0x84472d, repeat:.96, roughness:.69 }
}
const stones = { limestone:0xdfd5c1, slate:0x616d75, sandstone:0xcda676 }

// Build a convex solid between two parallel sections. Its end sections may
// have different lengths (mitres) or heights (a bed cut to grade).
function solid(f, role, start, end, color, material) {
  const [a,b,c] = start.map(p=>new Vector3(...p))
  const n = b.sub(a).cross(c.sub(a))
  if (n.dot(new Vector3(...end[0]).sub(a))<0) {
    start.reverse()
    end.reverse()
  }
  const faces = [[...start].reverse(),end]
  for(let i=0;i<start.length;i++) {
    const j=(i+1)%start.length
    faces.push([start[i],start[j],end[j],end[i]])
  }
  return f.sheet(role,faces,color,material,false)
}

function site(f, width, copingWidth, depth) {
  const {L}=f, wallWidth=copingWidth-.035
  const {base,bottom}=f.levels(L+2*copingWidth,width+2*copingWidth)
  const bearings=[]
  const a=L/2+wallWidth, b=width/2+wallWidth
  for (const side of signs) {
    for(const x of stations(-a,a,Math.ceil(2*a/1.1))) bearings.push([x,side*b])
    for(const z of stations(-b,b,Math.ceil(2*b/1.1)).slice(1,-1)) bearings.push([side*a,z])
  }
  const samples=bearings.map(([x,z])=>[x,f.ground(x,z),z])
  const heights=samples.map(p=>p[1])
  // A level shell clears a local high spot. At the downhill edge the base
  // extends below the lowest sample even if the fall exceeds the water depth.
  const rimY=Math.max(base,...heights)+.12
  const waterY=rimY-.125
  const foundationY=Math.min(Math.min(bottom,...heights)-.18,waterY-depth-.24)
  for(const p of samples) f.plan.footings.push({position:xyz(f.world(p)),embed:p[1]-foundationY})
  f.deck('foundation',0,foundationY,0,2*a,2*b)
  return {wallWidth,rimY,waterY,foundationY}
}

// Reserve a flat landing before breaking grade. The corner flight occupies
// only the +Z side, leaving a continuous lane at the actual shallow depth.
function stairs(L, width, entry, shallowDepth, waterY) {
  const steps=[]
  let length=0
  if (entry!=='none') {
    const ledge=entry==='ledge', first=ledge ? .23 : .155
    const n=Math.max(2,Math.ceil((shallowDepth-first)/.25))
    const rise=(shallowDepth-first)/n
    const shelf=ledge?clamp(.18*L,.73,1.56):0
    const run=Math.min(.325,(L*.66-shelf)/(ledge?n-1:n))
    const z0=entry==='corner'?width/2-Math.min(width*.48,1.4):-width/2
    for(let i=0;i<n;i++) {
      const isShelf=ledge && i===0, tread=isShelf?shelf:run
      const x0=-L/2+length
      length+=tread
      steps.push({x0,x1:-L/2+length,z0,z1:width/2,y:waterY-first-rise*i,role:isShelf?'ledge':'tread'})
    }
  }
  return {length,steps}
}

function survey(f,o) {
  for(const key of ['width','copingWidth','depth','shallowDepth']) {
    if(o[key]!==undefined&&!Number.isFinite(o[key])) throw new TypeError('Expected a number for '+key+'.')
  }
  const {L}=f, width=clamp(o.width??3.8,2,10), copingWidth=clamp(o.copingWidth??.34,.25,.65)
  const depth=clamp(o.depth??1.65,.9,2.6)
  const shallowDepth=o.floor==='flat'?depth:clamp(o.shallowDepth??1.05,.65,depth)
  const {rimY,waterY,foundationY,wallWidth}=site(f,width,copingWidth,depth)
  const entry=o.entry??'wide', floor=shallowDepth===depth?'flat':'slope'
  const {length:entryLength,steps}=stairs(L,width,entry,shallowDepth,waterY)
  const slopeStart=floor==='flat'?L:entryLength+(steps.length?Math.min(.42,L*.08):0)
  const a=L/2, b=width/2, shallow=waterY-shallowDepth, deep=waterY-depth
  const split=-a+slopeStart, last=-a+entryLength
  const bed=[]
  if (split>-a) bed.push({x0:-a,x1:split,y0:shallow,y1:shallow})
  if (split<a) bed.push({x0:split,x1:a,y0:shallow,y1:deep})

  f.plan.width=width+2*copingWidth
  f.plan.waterline=f.deck('waterline',0,waterY,0,L,width).points
  // Only exposed regions enter the survey. Their projections partition the
  // entire waterline, so trapezoidal integration is exact even on a slope.
  let volume=0
  function patch(role,x0,x1,z0,z1,y0,y1) {
    f.surface(role,[[x0,y0,z0],[x1,y1,z0],[x1,y1,z1],[x0,y0,z1]])
    volume+=(x1-x0)*(z1-z0)*(waterY-(y0+y1)/2)
  }
  for(const s of steps) patch(s.role,s.x0,s.x1,s.z0,s.z1,s.y,s.y)
  if (entry==='corner') patch('floor',-a,last,-b,steps[0].z0,shallow,shallow)
  for(const p of bed) patch('floor',Math.max(last,p.x0),p.x1,-b,b,p.y0,p.y1)
  const pool=f.plan.pool={
    length:L,width,rimY,waterY,foundationY,copingWidth,wallWidth,floor,depth,shallowDepth,
    slopeStart,entry,entryLength,stepCount:steps.length,finish:o.finish??'mosaic',stone:o.stone??'limestone',
    area:L*width,volume
  }
  return {pool,steps,bed}
}

function shell(f,pool,bed,steps) {
  const {length:L,width,foundationY,rimY,waterY,wallWidth:w}=pool
  const b=width/2, soffit=rimY-capHeight, base=foundationY+.145
  const {field,band}=finishes[pool.finish]
  const concrete=0xa79e8b
  f.box('foundation',[0,(base+foundationY)/2,0],[L+2*w,base-foundationY,width+2*w],concrete,'stone')

  // An unbroken perimeter supports the cap joints. Separate the lining from
  // the backing so a glancing view sees the correct material on either side.
  for(const side of signs) {
    function pair(role,inner,outer,lower,upper,color,material) {
      const d=(inner+outer)/2,h=upper-lower,y=(upper+lower)/2
      f.box(role,[0,y,side*(b+d)],[L+2*outer,h,outer-inner],color,material)
      f.box(role,[side*(L/2+d),y,0],[outer-inner,h,width+2*inner],color,material)
    }
    pair('shell-wall',facing,w,base,soffit,concrete,'stone')
    pair('lining',0,facing,base,waterY-.075,field,'tile')
    pair('waterline-band',0,facing,waterY-.075,waterY+.025,band,'tile')
    pair('lining',0,facing,waterY+.025,soffit,field,'tile')
  }

  for(const {x0,x1,y0,y1} of bed) {
    const backing=z=>[[x0,base,z],[x1,base,z],[x1,y1-facing,z],[x0,y0-facing,z]]
    const liner=z=>[[x0,y0-facing,z],[x1,y1-facing,z],[x1,y1,z],[x0,y0,z]]
    solid(f,'floor-bed',backing(-b),backing(b),concrete,'stone')
    solid(f,'floor',liner(-b),liner(b),field,'tile')
  }
  const floor=waterY-pool.shallowDepth
  for(const {x0,x1,z0,z1,y,role} of steps) {
    const x=(x0+x1)/2,z=(z0+z1)/2,edge=.035
    f.box('riser',[x,(floor+y-facing)/2,z],[x1-x0,y-floor-facing,z1-z0],field,'tile')
    f.box(role,[x-edge/2,y-facing/2,z],[x1-x0-edge,facing,z1-z0],field,'tile')
    f.box('nosing',[x1-edge/2,y-facing/2,z],[edge,facing,z1-z0],band,'tile')
  }
}

// All four runs meet on mitres. The cut retreats by half a joint measured
// normal to that diagonal, retaining the same open joint through the corner.
function coping(f,pool) {
  const {length:L,width,copingWidth:c,rimY:y}=pool
  const wet=.011, dry=.005
  const profile=[[0,-capHeight],[c,-capHeight],[c,-dry],[c-dry,0],[wet,0]]
  if(!f.low) profile.push([.0055,-.0015],[.0015,-.0055])
  profile.push([0,-wet])
  for(const parallel of [true,false]) for(const sign of signs) {
    const span=parallel?L:width
    const lengthwise=stations(-span/2,span/2,Math.max(3,Math.round(span/.63)))
    const at=(u,d,h)=>parallel?[u,y+h,sign*(width/2+d)]:[sign*(L/2+d),y+h,u]
    for(let i=1;i<lengthwise.length;i++) {
      const first=i===1,last=i===lengthwise.length-1
      const left=(d,h)=>at(lengthwise[i-1]+(first?joint/Math.SQRT2-d:joint/2),d,h)
      const right=(d,h)=>at(lengthwise[i]+(last?d-joint/Math.SQRT2:-joint/2),d,h)
      const part=solid(f,'coping',profile.map(p=>left(...p)),profile.map(p=>right(...p)),stones[pool.stone],'stone')
      // Walkers cross the open joints: these faces meet on the joint centre lines.
      const from=d=>at(lengthwise[i-1]-(first?d:0),d,0), to=d=>at(lengthwise[i]+(last?d:0),d,0)
      f.surface('coping',[from(wet),to(wet),to(c-dry),from(c-dry)]).id=part.id
    }
  }
}

function fittings(f,pool) {
  const {length:L,width,waterY,entryLength,depth,shallowDepth,slopeStart}=pool
  const b=width/2, end=L/2, bed=L-slopeStart
  const grade=bed?(depth-shallowDepth)/bed:0
  const setback=Math.min(.57,(bed||L-entryLength)*.34)
  const x=end-setback, y=waterY-depth+grade*setback
  const scale=1/Math.hypot(1,grade), nx=grade*scale, ny=scale
  const steel=0xa8b5b4, recess=0x304448
  // Follow the true bed normal, including on the shortest graded pool.
  const plate=(d,t=0,z=0)=>[x+nx*d+ny*t,y+ny*d-nx*t,z]
  f.tube('drain',[plate(0),plate(.005)],.105,steel,'metal',f.low?12:28)
  if(!f.low) {
    for(let i=-4;i<=4;i++) {
      const t=i*.018, span=Math.sqrt(.087**2-t*t)
      f.beam('drain-slot',plate(.0056,t,-span),plate(.0056,t,span),.0012,.008,recess,'metal',[nx,ny,0])
    }
  }
  for(const side of signs) {
    const lampCount=Math.max(2,Math.floor((L-entryLength)/3.2))
    for(let i=0;i<lampCount;i++) {
      const x=-end+entryLength+(i+.5)*(L-entryLength)/lampCount
      const wall=d=>[x,waterY-.39,side*(b-d)]
      f.tube('light-bezel',[wall(0),wall(.012)],.093,steel,'metal',f.low?10:24)
      f.tube('lens',[wall(.012),wall(.017)],.073,0xe3f6eb,'metal',f.low?10:24)
    }
    const wall=d=>[end-d,waterY-.31,side*width*.26]
    f.tube('return-ring',[wall(0),wall(.009)],.052,steel,'metal',f.low?8:20)
    f.tube('return-port',[wall(.009),wall(.014)],.026,recess,'metal',f.low?8:20)
  }
}

// A repeating linear RGBA map keeps individual tesserae, subtle glaze and
// recessed grout visible without allocating a mesh or a plan part per tile.
function liningMap(finish,low,seed) {
  const mosaic=finish==='mosaic', brick=finish==='terracotta', sand=finish==='sand'
  const size=low?128:256, columns=mosaic?16:4, rows=brick?8:columns
  const rgba=new Uint8Array(size*size*4)
  const random=()=>((seed=Math.imul(seed,1664525)+1013904223>>>0)/4294967296)
  const shades=Array.from({length:columns*rows},()=>.98-random()*(mosaic ? .28 : .12))
  const grout=mosaic ? .022 : brick ? .011 : .008
  for(let j=0;j<size;j++) for(let i=0;i<size;i++) {
    const v=(j+.5)*rows/size, row=Math.floor(v)
    const u=((i+.5)*columns/size+(brick && row%2 ? .5 : 0))%columns
    const col=Math.floor(u), x=u-col, y=v-row
    const edge=Math.min(x,1-x,Math.min(y,1-y)*columns/rows)
    // Fractional coverage keeps a narrow joint visible at either resolution.
    const coverage=clamp(.5+(grout-edge)*size/columns,0,1)
    const tint=shades[row*columns+col]
    const value=sand ? .84+.16*random() : .28*coverage+tint*(.965+.035*random())*(1-coverage)
    const k=4*(i+j*size)
    rgba[k]=255*value
    rgba[k+1]=255*value
    rgba[k+2]=255*value
    rgba[k+3]=255
  }
  const map=new DataTexture(rgba,size,size)
  map.name='Pool '+finish
  map.wrapS=map.wrapT=RepeatWrapping
  map.generateMipmaps=true
  map.magFilter=LinearFilter
  map.minFilter=LinearMipmapLinearFilter
  map.anisotropy=4
  map.repeat.setScalar(1/finishes[finish].repeat)
  map.needsUpdate=true
  return map
}

// Align UVs in the basin frame. Joints continue across separate floor pieces,
// nosings and changes in grade. Uniform scale on the ramp uses true distance.
export function poolFinish(group,f,o) {
  const {length:L,width,depth,shallowDepth,finish,slopeStart}=f.plan.pool
  const mesh=group.getObjectByName('tile'), material=mesh.material
  const {position,normal,uv}=mesh.geometry.attributes
  const origin=f.world([-L/2,f.plan.pool.waterY,-width/2]).sub(mesh.position)
  const X=f.rotate([1,0,0]), Z=f.rotate([0,0,1])
  const stretch=L===slopeStart?1:Math.hypot(1,(depth-shallowDepth)/(L-slopeStart))
  const p=new Vector3(), n=new Vector3()
  for(let i=0;i<position.count;i++) {
    p.fromBufferAttribute(position,i).sub(origin)
    n.fromBufferAttribute(normal,i)
    const x=p.dot(X),z=p.dot(Z)
    if(Math.abs(n.y)>.01) uv.setXY(i,x+Math.max(0,x-slopeStart)*(stretch-1),z)
    else uv.setXY(i,Math.abs(n.dot(X))>.5?z:x,p.y-.025)
  }
  const map=liningMap(finish,f.low,o.seed??13)
  material.map=map
  material.bumpMap=map
  material.bumpScale=finish==='sand' ? .001 : .004
  material.roughness=finishes[finish].roughness
  material.addEventListener('dispose',()=>map.dispose())
}

export function pool(f,o) {
  const {pool,steps,bed}=survey(f,o)
  shell(f,pool,bed,steps)
  coping(f,pool)
  fittings(f,pool)
  poolCover(f,o,{L:f.L,width:pool.width,rimY:pool.rimY,waterY:pool.waterY,
    copingWidth:pool.copingWidth,wallWidth:pool.wallWidth})
}
