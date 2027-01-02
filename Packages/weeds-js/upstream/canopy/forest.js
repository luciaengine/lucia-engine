import {Box3,BufferAttribute,Data3DTexture,DataArrayTexture,DataTexture,FloatType,Frustum,Group,InstancedBufferAttribute,InstancedBufferGeometry,
  LinearFilter,LinearMipmapLinearFilter,Matrix4,Mesh,NearestFilter,RGBAFormat,RGFormat,RepeatWrapping,Sphere,Vector2,Vector3,Vector4} from 'three/webgpu'
import {uniform,uniformArray} from 'three/tsl'
import {closeOutline,leafType,meanTissue,veinChart,leafWidth,leafHeight} from './lamina.js'
import {shootColour,twigRatio} from './buds.js'
import {placeSpray,socketSize,fitAmount} from './sprays.js'
import {twigBatch} from './twigs.js'
import {packetCount} from './tree.js'
import {slots,leafSlots,variantCount,spurBlades,spurLeaves,shootBounds,shootCentre} from './shoots.js'
import {foliage} from './habits.js'
import {cells} from './volume.js'
import {crownOf,atPlace,woodBounds,overlapMap,castsInto} from './visibility.js'
import {barkCharts,corkCharts} from './bark.js'
import {farSize,farTile} from './impostor.js'
import {hullShape,outlineAt,twigShape} from './blades.js'
import {shootPictures,columns,viewCount,cardEdge} from './pictures.js'
import {createSprung} from './sprung.js'
import {sharedNodes,leafMaterial,twigMaterial,farMaterial,shootMaterial,barkMaterial,tableWidth} from './nodes.js'

// Prefix sizes are relative to the table capacity, not the number of living
// shoots. A young tree with 390 shoots fits in 400 slots, down to 40 far away.
const bands=[1,.7,.5,.34,.25,.18,.125,.09,1/16,400/packetCount,1/32,1/48,1/64,1/128,1/256,16/packetCount].map(s=>Math.round(s*packetCount)/packetCount)

function outside(planes,ball,other){
  for(const plane of planes)if(plane.distanceToPoint(ball.center)<-ball.radius&&plane.distanceToPoint(other)<-ball.radius)return true
  return false
}

function bandIndex(share){
  let b=0
  while(b<bands.length-1&&share<=bands[b+1])b++
  return b
}

// Allow for both passes at 100 m, even at full leaf fall through a long
// lens. Use the actual batch lengths, since rounding up also costs vertices.
function distantShare(tree,casts,separate,shadowWood){
  const n=tree.count,wood=tree.wood[3].index.length/3
  const shade=bands[bandIndex(Math.max(n*.125,40)/packetCount)]*packetCount
  const sun=separate?shadowWood+2*shade:0
  const room=(casts&&!separate?6000:12000)-wood-sun-4 // picture overlap and an upload
  const per=bands.find(s=>2*s*packetCount<=room)??bands.at(-1)
  return Math.min(.25,per*packetCount/n)
}

// Only the ordered suffix of wood indices holds fallen leaves. Skip the
// invisible part before submission, also on trees from older bakes.
function showLitter(g,share){
  if(!g.index)return
  const {start,patches}=g.userData
  g.setDrawRange(0,start+6*Math.max(0,Math.min(patches,Math.ceil(patches*share-.5))))
}

function floats(width,height,data){
  const t=new DataTexture(data??new Float32Array(width*height*4),width,height,RGBAFormat,FloatType)
  t.minFilter=t.magFilter=NearestFilter;t.generateMipmaps=false;t.needsUpdate=true
  return t
}

// An array layer can itself be 16 MB. On WebGPU initialise its final
// storage once, then copy full rows through a small staging texture. The
// last copy builds the mip chain. Leave the source available for recovery.
async function uploadStrips(renderer,t,frame){
  const {data,width,height,depth=1}=t.image
  const rows=Math.max(1,Math.floor(4*1024*1024/(width*4)))
  const mip=t.mipmapsAutoUpdate
  t.source.dataReady=false;t.mipmapsAutoUpdate=false
  const offset=new Vector3()
  let strip
  try{
    renderer.initTexture(t)
    for(let z=0;z<depth;z++)for(let y=0;y<height;y+=rows){
      if(z||y)await frame()
      const h=Math.min(rows,height-y),start=4*width*(z*height+y)
      const part=data.subarray(start,start+4*width*h)
      if(!strip||strip.image.height!==h){
        strip?.dispose()
        strip=new DataTexture(part,width,h,RGBAFormat)
      }else strip.image.data=part
      strip.needsUpdate=true
      t.mipmapsAutoUpdate=mip&&z===depth-1&&y+h===height
      renderer.copyTextureToTexture(strip,t,null,offset.set(0,y,z))
    }
  }finally{
    strip?.dispose();t.source.dataReady=true;t.mipmapsAutoUpdate=mip
  }
}

// Shoot size for a share between two bands.
export function coverSize(cover,share){
  const x=Math.min(cover.length-1.001,Math.max(0,-Math.log2(share))),i=Math.floor(x)
  return cover[i]*(cover[i+1]/cover[i])**(x-i)
}

function packetGeometry(shape,leaves,twigs){
  const position=[],slot=[],index=[]
  const put=(s,k)=>{
    const o=position.length/3
    position.push(...s.p)
    for(let i=0;i<s.p.length/3;i++)slot.push(k)
    index.push(...s.index.map(i=>i+o))
  }
  for(let i=0;i<leaves;i++)put(shape,i)
  for(let i=0;i<twigs;i++)put(twigShape,leafSlots+i)
  const g=new InstancedBufferGeometry()
  g.setAttribute('position',new BufferAttribute(new Float32Array(position),3))
  g.setAttribute('slot',new BufferAttribute(new Float32Array(slot),1))
  g.setIndex(new BufferAttribute(new Uint16Array(index),1))
  g.instanceCount=0
  return g
}

/**
 * Trees at every distance, for WebGPURenderer and its WebGL 2 backend.
 * places: {at:[x,y,z], tree, turn, scale, tall, tone, warm}
 */
export function createCanopy(trees,places,options){
  const steps=canopySteps(trees,places,options)
  for(;;){const {done,value}=steps.next();if(done)return value}
}
/** The same in short steps, for callers that let the page draw in between. */
// What the season does to the leaves: how fresh and how turned they are, the
// share that is missing, and how much shade the rest still gives.
export function yearOf(season,to=new Vector4()){
  const s=Math.min(3,Math.max(0,season)),fresh=Math.max(0,1-s),turned=Math.min(1.45,Math.max(0,s-1)),fall=Math.min(1,Math.max(0,(s-1.55)/1.35))
  const missing=Math.max(.42*fresh,fall*fall*(3-2*fall))
  return to.set(fresh,turned,missing,1-.88*Math.min(1,missing))
}

// Advance warm crowns and delay cool ones around the first autumn frost.
// The lines meet again before winter. Spring and summer never change.
export function autumnShift(season,spread,to=new Vector2()){
  const gain=1.28*spread*Math.max(0,Math.min(season-1,(2.45-season)/.45))
  return to.set(gain,-.76*gain)
}

// Share of the ground under a tree that its fallen leaves cover.
const fallenOf=(season,litter)=>litter*Math.min(1,Math.max(0,(season-1.4)/1.2))*(season>2.6?1-.35*Math.min(1,(season-2.6)/.4):1)

export function* canopySteps(trees,places,{shootPixels=15,near:closest=0,moss=.8,grass=1,soil=1,litter=1,ground=null,season=1,autumnSpread=0,contacts=null,limbs=null,lens=0,castShadow=true,shadowLayer=0,far=true,farAt=1,budget=900000,bark:baked={},farSheet:sheetSize=farSize}={},opening=null){
  if(!trees.length||!places.length)throw new RangeError('Expected trees and placements')
  const kinds=[...new Set(trees.map(t=>t.kind))],group=new Group(),first=foliage[kinds[0]]
  const packets=new Float32Array(tableWidth*Math.ceil(trees.length*packetCount/512)*4)
  trees.forEach((t,i)=>packets.set(t.packets,i*packetCount*12))
  const elements=(variantCount+1)*slots,shootRows=Math.ceil(kinds.length*elements/512)
  const shoots=new Float32Array(tableWidth*shootRows*4)
  if(!opening)kinds.forEach((k,i)=>{
    shoots.set(trees.find(t=>t.kind===k).shoots.data,i*elements*12)
    for(let v=0;v<variantCount;v++){
      const ratio=twigRatio(k,v),first=i*elements+v*slots
      for(let j=leafSlots;j<slots;j++)shoots[12*(first+j)+9]*=ratio
    }
    shoots.set(spurBlades(foliage[k]),(i*elements+variantCount*slots)*12)
  })
  const envelopes=opening?[]:kinds.map(k=>shootBounds(trees.find(t=>t.kind===k).shoots.data))
  const boundsByTree=trees.map(t=>envelopes[kinds.indexOf(t.kind)]),centre=new Float32Array(3)
  const boxes=new Float32Array(2*4*trees.length),volume=opening?null:new Uint8Array(cells**3*2*trees.length)
  trees.forEach((t,i)=>{
    boxes.set([...t.volume.low,t.volume.size,t.volume.peak,i,kinds.indexOf(t.kind),leafType[t.kind]],8*i)
    volume?.set(t.volume.data,i*cells**3*2)
  })
  yield
  const pigments=new Float32Array(11*4*kinds.length)
  kinds.forEach((k,i)=>{
    const f=foliage[k]
    const {rib,stain}=opening?{rib:0,stain:.5}:meanTissue(f,k)
    pigments.set([...f.face,f.gloss,...f.back,rib,...f.through,stain,...f.young,1,...f.stem,1,...f.gold,1,...f.rust,1],44*i)
    shootColour[k].forEach((colour,j)=>pigments.set([...colour,k==='lime'?1:0],44*i+28+4*j))
  })
  const taken=kinds.map(k=>baked[k]?.pictures??shootPictures(trees.find(t=>t.kind===k).shoots,foliage[k])),{width,height}=taken[0]
  // A single species can use the worker buffer directly. Yield between
  // layers of larger stands, including mixtures more than 60 MB across.
  function* sheets(list,part,w,h,anisotropy){
    const stride=w*h*4
    let data=list.length===1&&list[0]?.[part]
    if(!data){
      data=new Uint8Array(stride*list.length)
      for(let i=0;i<list.length;i++)if(list[i]){
        data.set(list[i][part],stride*i)
        if(stride>=3e6)yield
      }
    }
    const t=new DataArrayTexture(data,w,h,list.length)
    t.magFilter=LinearFilter;t.minFilter=LinearMipmapLinearFilter;t.generateMipmaps=true;t.anisotropy=anisotropy
    // A tree that will be painted later needs storage, no upload of zeros.
    if(!list.some(Boolean)){t.source.dataReady=false;t.mipmapsAutoUpdate=false}
    t.needsUpdate=true
    return t
  }
  const frameCount=variantCount*viewCount,frames=new Float32Array(frameCount*8*kinds.length)
  taken.forEach((p,i)=>{
    const start=i*frameCount*8
    frames.set(p.frames,start)
    if(p.skew)frames.set(p.skew,start+frameCount*4)
    else for(let j=start+frameCount*4;j<start+frameCount*8;j+=4)frames[j]=frames[j+3]=1
  })
  yield
  const normals=opening?null:yield* sheets(taken,'normal',width,height,4)
  yield
  const masks=yield* sheets(taken,'cover',width,height,4)
  yield
  // Trees with pictures of themselves turn into one quad far away. The
  // pictures may also come later, through setFar.
  const distant=far!==false&&(far==='later'||trees.every(t=>t.far)),pictured=trees.map(t=>!!t.far)
  const light=opening?null:new Data3DTexture(volume,cells,cells,cells*trees.length)
  if(light){light.format=RGFormat;light.minFilter=light.magFilter=LinearFilter;light.unpackAlignment=1;light.needsUpdate=true}
  const curves=new Uint8Array(64*4*kinds.length)
  kinds.forEach((k,i)=>{
    for(let x=0;x<64;x++){
      const n=4*(64*i+x)
      curves[n]=Math.round(255*outlineAt(foliage[k].outline,x/63))
      curves[n+1]=Math.round(255*closeOutline(foliage[k],k,x/63))
    }
  })
  const outlines=new DataTexture(curves,64,kinds.length,RGBAFormat)
  outlines.minFilter=outlines.magFilter=LinearFilter;outlines.needsUpdate=true
  const separate=castShadow&&shadowLayer>0
  const spare=places.length*(separate?5:3),table=floats(3,spare+1)
  let veins=null
  if(!opening){
    const layers=[]
    for(const kind of kinds){yield;layers.push({chart:veinChart(kind)})}
    veins=yield* sheets(layers,'chart',leafWidth,leafHeight,4)
  }
  const tables={separate,veins,laterals:opening?null:floats(tableWidth,10,new Float32Array(tableWidth*40)),autumn:autumnSpread?uniform(autumnShift(season,autumnSpread)):null,packets:floats(tableWidth,packets.length/4/tableWidth,packets),shoots:floats(tableWidth,shootRows,shoots),
    boxes:floats(2,trees.length,boxes),species:floats(11,kinds.length,pigments),volume:light,layers:trees.length,places:table,
    air:new Vector4(),eye:new Vector3(),near:uniform(closest||6),arched:uniform(3),outlines,normals,masks,rows:uniform(height*columns/width),reach:uniform(taken[0].reach),
    frames:floats(frameCount*2,kinds.length,frames),pixel:uniform(.001),moss:uniform(moss),grass:uniform(grass),soil:uniform(soil),litter:uniform(fallenOf(season,litter)),ground:uniform(ground?new Vector4(...(ground.isColor?ground.toArray():ground),1):new Vector4()),year:uniform(yearOf(season)),glow:uniform(.45),
    projection:uniform(new Vector2(first.above,first.beside)),height:uniformArray(trees.map(t=>t.height),'float')}
  if(distant){
    const balls=new Float32Array(4*trees.length)
    trees.forEach((t,i)=>t.far&&balls.set([...t.far.centre,t.far.radius],4*i))
    yield
    const pictures=trees.map(t=>t.far)
    tables.farNormals=yield* sheets(pictures,'normal',sheetSize,sheetSize,2)
    yield
    tables.farMasks=yield* sheets(pictures,'cover',sheetSize,sheetSize,2)
    tables.balls=floats(trees.length,1,balls)
  }
  const sprung=contacts?createSprung({trees,contacts,rows:spare+1,packetCount,active:limbs?.trees,recovery:limbs?.recovery}):null
  if(sprung)tables.sprung=sprung.nodes
  // The offline draw counter can inspect the same rows the shader reads.
  yield table
  const shared={...sharedNodes(tables),lens},shapes=[]
  for(const tree of trees){shapes.push(crownOf(tree));if(trees.length>1)yield}
  const rows=[]
  for(const {at,tree=0,turn=0,scale=1,tall=1,tone=1,warm=0} of places){
    if(rows.length&&rows.length%128===0)yield
    const t=trees[tree],{low,size}=t.volume
    const diameter=(t.diameter??t.wood[3]?.bough[2]*1.55)||.9
    const root=new Vector3(...at),bounds=atPlace(shapes[tree],root,turn,scale,tall,diameter*scale,t.height)
    rows.push({tree,full:t.count/packetCount,floor:Math.min(1,Math.max(.125,40/t.count)),root,bounds,scale,diameter:diameter*scale,height:t.height,tall,cos:Math.cos(turn),sin:Math.sin(turn),
      record:[...at,scale,Math.cos(turn),Math.sin(turn),tall,tree,warm,tone,1,1],distance:0,share:1,slot:0,
      sphere:new Sphere(new Vector3(at[0],at[1]+(low[1]+size)*.5*scale*tall,at[2]),size*.72*scale*Math.max(1,tall))})
  }
  if(sprung)for(const row of rows)sprung.plant(row)
  function foliageMesh(geometry,material,shadow){
    const mesh=new Mesh(geometry,material)
    mesh.frustumCulled=false;mesh.castShadow=shadow;mesh.receiveShadow=true;group.add(mesh)
    return mesh
  }
  const quad=(e=1)=>{
    const g=new InstancedBufferGeometry()
    g.setAttribute('position',new BufferAttribute(new Float32Array([-e,-e,0,e,-e,0,-e,e,0,e,e,0]),3))
    g.setIndex(new BufferAttribute(new Uint16Array([0,1,2,1,3,2]),1));g.instanceCount=0
    return g
  }
  yield
  // Pictures cast the shadows of all shoots, also of those drawn as leaves.
  const cardMaterial=shootMaterial(tables,shared,opening?.leaves)
  const batches=shadow=>bands.map(share=>{
    const mesh=foliageMesh(quad(cardEdge(width/columns)),cardMaterial,shadow||castShadow&&!separate)
    // Populate depth from solid wood before the cutouts, then draw the
    // partially transparent whole trees behind them.
    mesh.renderOrder=1
    if(shadow){mesh.layers.set(shadowLayer);mesh.receiveShadow=false}
    mesh.userData.per=Math.round(share*packetCount)
    return {mesh,list:[]}
  })
  const cards=batches(false),castCards=separate?batches(true):[]
  yield
  const farList=[],farMesh=distant?foliageMesh(quad(),farMaterial(tables,shared,{bark:uniform(new Vector3(...first.bark.map(v=>v*.42)))}),castShadow&&!separate):null
  if(farMesh)farMesh.renderOrder=2
  yield
  // Leaves around the eye: arched blades for the nearest, flat ones behind.
  const leaves=[]
  if(!opening)for(const {cap,rows} of [{cap:400,rows:8},{cap:5000,rows:0}]){
    yield
    const geometry=packetGeometry(hullShape(kinds,rows),leafSlots,slots-leafSlots)
    const link=new InstancedBufferAttribute(new Float32Array(cap*4),4)
    const socket=new InstancedBufferAttribute(new Float32Array(cap*2),2)
    geometry.setAttribute('link',link);geometry.setAttribute('socket',socket)
    const joint=sprung?new InstancedBufferAttribute(new Float32Array(cap),1):null
    if(joint)geometry.setAttribute('joint',joint)
    leaves.push({mesh:foliageMesh(geometry,leafMaterial(tables,shared,{detail:rows>0}),false),link,socket,joint,cap,count:0})
  }
  let lateral
  if(!opening){
    const geometry=packetGeometry(hullShape(kinds,8),spurLeaves,0),cap=48
    const link=new InstancedBufferAttribute(new Float32Array(cap*4),4)
    geometry.setAttribute('link',link)
    geometry.setAttribute('socket',new InstancedBufferAttribute(new Float32Array(cap*2),2))
    const joint=sprung?new InstancedBufferAttribute(new Float32Array(cap),1):null
    if(joint)geometry.setAttribute('joint',joint)
    lateral={mesh:foliageMesh(geometry,leaves[0].mesh.material,false),link,joint,cap,count:0}
  }
  const tips=opening?null:twigBatch(foliageMesh,twigMaterial(tables,shared),!!sprung)
  const charts={}
  const sheet=(c,data)=>{
    const t=new DataTexture(data,c.width,c.height,RGBAFormat)
    t.wrapS=t.wrapT=RepeatWrapping;t.magFilter=LinearFilter;t.minFilter=LinearMipmapLinearFilter
    t.generateMipmaps=true;t.anisotropy=8;t.needsUpdate=true
    return t
  }
  yield
  let corks
  const cork=()=>corks??=(()=>{const c=baked[kinds[0]]?.cork??corkCharts();return {colour:sheet(c,c.colour),surface:sheet(c,c.surface)}})()
  function barkOf(kind){
    return charts[kind]??=(()=>{
      const c=baked[kind]?.bark??barkCharts(kind),make=data=>sheet(c,data)
      return {colour:make(c.colour),surface:make(c.surface),relief:uniform(c.relief),cork:cork()}
    })()
  }
  const barks={},barkOn=kind=>barks[kind]??=opening?opening.stem(tables,shared):barkMaterial(tables,shared,{charts:barkOf(kind),colour:uniform(new Vector3(...foliage[kind].bark)),grain:foliage[kind].grain??1,leaf:{gold:foliage[kind].gold,rust:foliage[kind].rust,wide:foliage[kind].width}})
  for(const kind of kinds){if(!opening)yield barkOf(kind);yield barkOn(kind)}
  const woodGeometry=w=>{
    const g=new InstancedBufferGeometry()
    for(const [name,n] of [['position',3],['normal',3],['uv',2],['bough',4],['graft',3]])
      if(!opening||name==='position'||name==='normal')g.setAttribute(name,new BufferAttribute(w[name],n))
    if(sprung)g.setAttribute('limb',new BufferAttribute(w.limb??new Float32Array(w.position.length/3),1))
    g.setIndex(new BufferAttribute(w.index,1));g.instanceCount=0
    let start=w.index.length
    while(start>=6&&w.graft&&w.graft[3*w.index[start-1]+2]<-2.5)start-=6
    g.userData={...woodBounds(w),start,patches:(w.index.length-start)/6}
    showLitter(g,tables.litter.value)
    return g
  }
  // Setting up a large stand includes a bounds scan of every wood mesh.
  // Leave the scheduler an opportunity to paint between seeds.
  const wood=[]
  for(const t of trees){
    if(trees.length>1)yield
    for(const w of t.wood){
      const mesh=new Mesh(w?woodGeometry(w):new InstancedBufferGeometry(),barkOn(t.kind))
      mesh.visible=!!w;mesh.frustumCulled=false;mesh.castShadow=castShadow&&!separate;mesh.receiveShadow=true;group.add(mesh)
      wood.push({mesh,list:[]})
    }
  }
  // The sun has its own frustum and never needs fine bark geometry. Share
  // the existing buffers, with a separate instance count and no ground cover.
  const castWood=separate?trees.flatMap((t,i)=>[2,3].map(level=>{
    const source=wood[4*i+level].mesh,g=new InstancedBufferGeometry()
    for(const [name,a] of Object.entries(source.geometry.attributes))g.setAttribute(name,a)
    g.setIndex(source.geometry.index);g.instanceCount=0
    const w=t.wood[level]
    let end=source.geometry.userData.start
    while(end>=3&&w.graft&&w.graft[3*w.index[end-1]+2]<-.5)end-=3
    g.setDrawRange(0,end)
    const mesh=foliageMesh(g,source.material,true)
    mesh.layers.set(shadowLayer);mesh.receiveShadow=false
    return {mesh,list:[]}
  })):[]
  const distantLimits=trees.map((t,i)=>distantShare(t,castShadow,separate,
    separate?castWood[2*i+1].mesh.geometry.drawRange.count/3:0))
  // Shoots near the eye: tree, shoot and distance, and how many lie how far.
  const rings=new Uint32Array(96)
  let close=new Float32Array(3*4096)
  const box=new Box3(),ball=new Sphere(),other=new Vector3(),frustum=new Frustum(),view=new Matrix4(),inverse=new Matrix4(),eye=tables.eye
  // The last row is a speck far below the ground, for explicit warm-up
  // and late uploads only. A normal first call draws just the visible set.
  table.image.data.set([0,-9000,0,.001,1,0,1,0,0,1,1,1],12*spare)
  // Near trees are drawn first and hide what lies behind them.
  const overlap=overlapMap(),standing=[],nearby=[],stems=[],nearer=(a,b)=>a.distance-b.distance
  function queue(list,row,share){
    list[bandIndex(share)].list.push(row)
  }
  // Reserve room for a whole range of wind speeds. Keep the lists as the
  // wind varies within that range, including changes of direction.
  const receivers=new Frustum(),toSun=new Vector3(),worldEye=new Vector3(),foot=new Vector3()
  let lastMoving,lastGust
  const lastView=new Matrix4(),lastGroup=new Matrix4(),lastSun=new Matrix4()
  let info={draws:0,triangles:0,shadowDraws:0,shadowTriangles:0,covered:0,close:[0,0],twigTriangles:0,shoots:0,far:0}
  let upload=null,uploader=null,stable=false,lastPixel,lastShadow,lastSystem,lastDepth
  const fresh=[]
  return {group,trees,get info(){return info},get near(){return tables.near.value},
    /** 0 spring, 1 summer, 2 autumn, 3 winter, and everything between. */
    get season(){return season},
    set season(value){
      if(value===season)return
      stable=false
      yearOf(season=value,tables.year.value);tables.litter.value=fallenOf(value,litter)
      if(tables.autumn)autumnShift(value,autumnSpread,tables.autumn.value)
      for(const w of wood)showLitter(w.mesh.geometry,tables.litter.value)
    },
    update(camera,seconds=0,wind={x:.35,z:.14},frame=1080,shadow=null){
      camera.updateWorldMatrix(true,false);group.updateWorldMatrix(true,false)
      inverse.copy(group.matrixWorld).invert()
      worldEye.setFromMatrixPosition(camera.matrixWorld)
      eye.copy(worldEye).applyMatrix4(inverse)
      tables.air.set(wind.x??0,0,wind.z??0,seconds)
      const gust=Math.ceil(2*Math.hypot(tables.air.x,tables.air.z))*.5
      const pixel=2*Math.tan(camera.fov*Math.PI/360)/frame/(camera.zoom||1)
      tables.pixel.value=pixel
      // A tree that starts or stops to move asks for a new list of what is in
      // view. In between only the poses change, and the margin covers them.
      if(sprung?.update(seconds,group.matrixWorld))stable=false
      // Leaves become pictures once a texel of the picture fits into a pixel.
      const reach=closest||Math.min(6,Math.max(3,.0039/pixel))
      // A moving shadow map only needs casters that can reach a visible
      // surface. Cache the entire light frustum when the wind stops, so a
      // turn of the head never exposes a missing shadow.
      const moving=!!(separate&&shadow?.isDirectionalLightShadow&&shadow.autoUpdate)
      view.multiplyMatrices(camera.projectionMatrix,inverse.copy(camera.matrixWorld).invert()).multiply(group.matrixWorld)
      if(stable&&lastGust===gust&&lastMoving===moving&&pixel===lastPixel&&view.equals(lastView)&&group.matrixWorld.equals(lastGroup)
        &&lastSystem===camera.coordinateSystem&&lastDepth===camera.reversedDepth&&lastShadow===shadow
        &&(!shadow||lastSun.equals(shadow.matrix)))return info
      lastGust=gust;lastMoving=moving;lastPixel=pixel;lastView.copy(view);lastGroup.copy(group.matrixWorld);lastShadow=shadow
      lastSystem=camera.coordinateSystem;lastDepth=camera.reversedDepth
      if(shadow)lastSun.copy(shadow.matrix)
      // Let the next frame remove any temporary upload instance.
      if(upload){showLitter(upload,tables.litter.value);upload=null}
      stable=!fresh.length
      frustum.setFromProjectionMatrix(view,camera.coordinateSystem,camera.reversedDepth)
      for(const l of cards)l.list.length=0;for(const l of leaves)l.count=0
      if(lateral)lateral.count=0
      for(const w of wood)w.list.length=0
      for(const l of castCards)l.list.length=0
      for(const w of castWood)w.list.length=0
      farList.length=nearby.length=stems.length=0
      const sun=separate&&shadow?.getFrustum()
      let margin
      if(moving){
        receivers.setFromProjectionMatrix(inverse.premultiply(camera.projectionMatrix),camera.coordinateSystem,camera.reversedDepth)
        const c=shadow.camera,res=shadow.mapSize
        const texel=Math.max((c.right-c.left)/res.x,(c.top-c.bottom)/res.y)/c.zoom
        // Allow for the shadow filter and positions shifted off the surface.
        margin=Math.max(.75,Math.abs(shadow.normalBias)+2*(shadow.radius+1)*texel)
        toSun.setFromMatrixColumn(c.matrixWorld,2)
      }
      const reachesView=(bounds,pad,pose)=>{
        box.copy(bounds)
        if(pose)box.applyMatrix4(pose)
        box.expandByScalar(pad).applyMatrix4(group.matrixWorld)
        return sun.intersectsBox(box)&&castsInto(box,receivers,toSun,margin)
      }
      // Impostors already thin their leaf pixels in autumn. Give way to
      // 3D crowns gradually as the hidden wood starts to show through.
      const opaque=Math.min(1,(.42-tables.year.value.z)/.14)
      let wanted=0
      for(const row of rows){
        const d=eye.distanceTo(row.sphere.center)
        row.distance=Math.max(1,d-row.sphere.radius*.7)
        // Shadows of trees behind the eye still fall into the picture.
        const b=row.bounds,seen=frustum.intersectsBox(b.all)
        const behind=castShadow&&!separate&&d<=70
        // Screen size uses the eye in tree space. The hard distance
        // limit is in world metres, even under a scaled parent.
        const metres=foot.copy(row.root).applyMatrix4(group.matrixWorld).distanceTo(worldEye)
        if(separate){
          if(sun?sun.intersectsBox(box.copy(b.all).applyMatrix4(group.matrixWorld)):d<70){
            // A 116 m sun map at 4096 px resolves 28 mm per texel. Keep a
            // single hero's exact shadow and a stable, area-matched prefix
            // elsewhere. Neither changes as the camera turns on the spot.
            const hero=rows.length<=3
            // In the centre of a wood keep more of the actual gaps between
            // sprays. The edges of the map can use the coarser outline.
            if(sun)ball.center.copy(row.sphere.center).applyMatrix4(group.matrixWorld).applyMatrix4(shadow.camera.matrixWorldInverse)
            const middle=sun&&Math.max(Math.abs(ball.center.x),Math.abs(ball.center.y))<24
            row.casting=Math.max(row.floor,metres>=90?.125:hero?1:rows.length>100?middle?.25:.125:.34)
            const scale=coverSize(foliage[trees[row.tree].kind].cover,row.casting)
            if(!moving||reachesView(b.body,b.wind+b.reach*scale)||b.foot&&reachesView(b.foot,.08+b.sprout*scale))
              queue(castCards,row,row.full*row.casting)
            const coarse=metres<90&&(hero||metres<12)?0:1
            const bounds=wood[4*row.tree+2+coarse].mesh.geometry.userData.bare
            if(!moving||reachesView(bounds,b.wind,b.pose))
              castWood[2*row.tree+coarse].list.push(row)
          }
          if(!seen)continue
        }
        if(!seen&&!behind)continue
        // Past the size of a texel the picture comes up over the tree, then
        // the tree below it goes. Nothing is ever missing in between.
        let going=0
        // The pictures do not hold the limbs behind the leaves.
        if(distant&&pictured[row.tree]&&opaque>0){
          const t=trees[row.tree].far,start=2*t.radius*row.scale/farTile/pixel*farAt/opaque
          going=Math.min(1,Math.max(0,(Math.max(1,d)-start)/(.16*start)))
          if(going>0){row.far=Math.min(1,2*going);farList.push(row)}
          if(going>=1)continue
        }
        const t=trees[row.tree],grown=(t.size??row.height)/18*row.scale
        // Ease into the 100 m limit. Retain at least one eighth of a crown.
        const cap=distantLimits[row.tree],limit=cap+(1-cap)*Math.max(0,Math.min(1,(96-metres)/38))
        row.nearby=!opening&&seen&&metres<96&&b.bases.distanceToPoint(eye)<=reach*Math.min(1,row.scale)
        row.share=seen?row.nearby?1:Math.max(row.floor,Math.min(limit,(grown*.8/(row.distance*pixel*shootPixels))**2)):row.floor
        // The shader may enlarge a distant shoot, but a tree that reaches
        // the eye always keeps its own size, including at the frame edge.
        const pad=row.nearby?1:2.4
        if(behind||frustum.intersectsBox(box.copy(b.body).expandByScalar(b.wind+pad*b.reach))||
          b.foot&&frustum.intersectsBox(box.copy(b.foot).expandByScalar(.08+pad*b.sprout))){
          if(row.nearby)nearby.push(row)
          row.going=going;wanted+=row.share*t.count;standing.push(row)
        }
        // Project stem diameter, not height. A forest beech can be twice as
        // high as an open oak yet need half as many pixels across the trunk.
        // A single low bough shows its twigs from further away than a crown does.
        const low=!!row.plant?.rig?.paths.length
        const width=row.diameter*(frustum.intersectsBox(b.bole)?1:.34)/(Math.max(1,eye.distanceTo(row.root))*Math.min(pixel,.0008))*(1+.8*tables.year.value.z)*(low?2.4:1)
        row.inspect=row.nearby&&b.bases.distanceToPoint(eye)<(low?7:4.8)
        row.level=!seen||metres>=90?3:width>200&&t.wood[0]?0:width>90&&t.wood[1]?1:width>31?2:3
        row.behind=behind;stems.push(row)
      }
      // Count overlap before applying the stand budget. Keep it independent
      // of the sun and of the near leaf handover.
      let covered=0
      standing.sort(nearer)
      if(standing.length>1){
        overlap.begin(camera,tables.year.value.w)
        for(const row of standing){
          const mask=overlap.cover(row,view)
          if(row.nearby||row.share<=row.floor)continue
          const keep=1-.86*mask*mask
          const less=Math.max(row.floor,row.share*keep)
          if(less<.75*row.share)covered++
          wanted-=(row.share-less)*trees[row.tree].count;row.share=less
        }
      }
      const tight=Math.min(1,budget/wanted)
      for(const row of standing){
        const f=foliage[trees[row.tree].kind]
        if(tight<1&&!row.nearby)row.share=Math.max(row.floor,row.share*Math.max(tight,Math.min(1,(12/row.distance)**2)))
        row.record[10]=coverSize(f.cover,row.share);row.share*=row.full;row.record[11]=row.share*Math.min(1,2-2*row.going)
        queue(cards,row,row.record[11])
      }
      standing.length=0
      // Rows used by the leaves first, then the same trees again by the wood.
      let at=0,triangles=0,draws=0,shown=0,shadowTriangles=0,shadowDraws=0
      const write=row=>{table.image.data.set(row.record,12*at);if(sprung)sprung.write(at,row);return at++}
      const count=(mesh,n)=>{
        mesh.geometry.instanceCount=n;mesh.visible=n>0
        if(!n)return
        const total=n*Math.min(mesh.geometry.index.count,mesh.geometry.drawRange.count)/3
        if(mesh.castShadow){shadowTriangles+=total;shadowDraws++}
        if(!separate||!mesh.castShadow){draws++;triangles+=total}
      }
      cards.forEach((l,b)=>{
        l.mesh.userData.first=at
        for(const row of l.list)row.slot=write(row)
        const n=l.list.length*Math.round(packetCount*bands[b])
        shown+=n;count(l.mesh,n)
      })
      let found=0,nearest=Infinity,focus
      rings.fill(0)
      for(const row of nearby){
        const {root,scale,cos,sin}=row,size=Math.min(1,scale),far=(reach*size)**2
        const {packets:p,count:n}=trees[row.tree],bounds=boundsByTree[row.tree],stretch=scale*Math.max(1,row.tall)
        for(let k=0;k<n;k++){
          const x=p[12*k],z=p[12*k+2]
          const X=(x*cos+z*sin)*scale+root.x-eye.x,Y=p[12*k+1]*row.tall*scale+root.y-eye.y,Z=(z*cos-x*sin)*scale+root.z-eye.z
          const d=X*X+Y*Y+Z*Z
          if(d>=far)continue
          const {along,radius}=bounds[p[12*k+8]]
          shootCentre(p,12*k,centre,0,along)
          ball.center.fromArray(centre).applyMatrix4(row.bounds.pose)
          // Bound the sway at this height and flexibility, not the top
          // of the tree. From sharedNodes, maximum lean is .011 * 1.67,
          // limb travel .0085 * hypot(1.55, .35, .385). Allow for flutter.
          const sockets=trees[row.tree].wood[0]?.sockets,q=socketSize*k,j=12*k
          const fitted=sockets&&(d<(4.8*size)**2||sockets[q+9])
          const y=Math.max(0,p[j+1],fitted?sockets[q+1]:0)
          const flex=Math.max(p[j+10],fitted?sockets[q+8]:0)
          const sway=.0184*y*y/row.height+.014*row.height*Math.min(1.6,flex)
          ball.radius=(row.loose??0)+stretch*((radius+.11*gust)*p[j+3]+sway*gust)
          if(!frustum.intersectsSphere(ball)){
            if(!fitted)continue
            // The centre travels on a line, or stays in the fitted pose.
            // Reject only if one plane excludes the whole swept capsule.
            // Expanding in all directions by the full travel can promote
            // an entire tree for an invisible shoot above the camera.
            shootCentre(sockets,q,centre,0,along*(1-sockets[q+3]),p[j+3])
            other.fromArray(centre).applyMatrix4(row.bounds.pose)
            if(outside(frustum.planes,ball,other))continue
          }
          const away=Math.sqrt(d)/size
          if(away<nearest&&trees[row.tree].wood[0]){nearest=away;focus=row}
          rings[Math.min(rings.length-1,Math.floor(away/reach*rings.length))]++
          if(3*found+3>close.length){const more=new Float32Array(2*close.length);more.set(close);close=more}
          close[3*found]=row.slot;close[3*found+1]=k;close[3*found+2]=away;found++
        }
      }
      // Among many small crowns more shoots are close than the lists hold. The
      // pictures then take over sooner. Whatever a list left out without that
      // would be drawn by neither.
      const room=(cap,most)=>{
        let sum=0,b=0
        while(b<rings.length&&(sum+=rings[b])<=cap)b++
        return Math.min(most,reach*b/rings.length)
      }
      const until=tables.near.value=!opening&&found>leaves[1].cap?Math.max(.01,room(leaves[1].cap,reach)):reach
      const arched=tables.arched.value=opening?0:Math.min(room(leaves[0].cap,1.7),until*.5)
      // Reserve entire sprays. At most 84 axis segments, 192 stalk/spur
      // segments and 700 bud/scale segments per spray. Leave room for
      // 48 four-leaf laterals and at least 1,700 supports in a dense view.
      const last=Math.min(4.2,until*.72)
      const axes=room(90,last),stalks=room(40,Math.min(3.55,axes)),buds=room(14,Math.min(2.18,stalks))
      // A shoot can be in reach while the trunk is well outside the
      // frame. Keep the nearest visible spray on its full supporting
      // branch, independent of how many other trees are planted.
      if(nearest<axes)focus.level=0
      for(const row of stems){
        const batch=wood[4*row.tree+row.level],limits=batch.mesh.geometry.userData,b=row.bounds
        const local=tables.litter.value?limits.autumn:limits.bare
        if(row.behind||frustum.intersectsBox(box.copy(local).applyMatrix4(b.pose).expandByScalar(b.wind)))batch.list.push(row)
      }
      const weight=(d,end)=>{
        if(d>=end)return 0
        const t=Math.min(1,(end-d)/(.26*end))
        return t*t*(3-2*t)
      }
      // 48 lateral shoots and at most 5,000 sprays fit the ten rows.
      // Even if small stems thin out, keep the remaining blade sockets
      // on their supports. Retain packet numbers for wind and leaf drop.
      let local=lateral?.cap??0
      for(let i=0;i<found;i++){
        const away=close[3*i+2]
        if(away>=until)continue
        const l=leaves[away<arched?0:1]
        const slot=close[3*i],packet=close[3*i+1],axis=weight(away,axes)
        let extension=0,socket=0,cut=0
        const t=trees[table.image.data[12*slot+7]],p=t.packets,s=t.wood[0]?.sockets
        const amount=s&&fitAmount(away,until,s[socketSize*packet+9])
        if(amount){
          const data=tables.laterals.image.data
          socket=local++
          cut=placeSpray(p,packet,s,amount,data,12*socket)
        }
        if(axis)extension=tips.spray(t.kind,p[12*packet+8],slot,packet,axis,weight(away,stalks),weight(away,buds),socket,cut,t.limbs?.shootLimb[packet])
        l.joint?.setX(l.count,t.limbs?.shootLimb[packet]??0)
        l.socket.setXY(l.count,socket,cut)
        l.link.setXYZW(l.count++,slot,packet,axis,extension)
      }
      if(lateral&&local>lateral.cap)tables.laterals.needsUpdate=true
      for(const l of leaves){if(l.count){l.socket.needsUpdate=l.link.needsUpdate=true;if(l.joint)l.joint.needsUpdate=true}count(l.mesh,l.count)}
      if(farMesh){
        farMesh.userData.first=at
        for(const row of farList){row.record[11]=row.far;write(row)}
        count(farMesh,farList.length)
      }
      for(const w of wood){
        w.mesh.userData.first=at
        for(const row of w.list){
          const slot=write(row)
          if(row.inspect&&row.level===0){
            const t=trees[row.tree],fine=t.wood[0]
            tips.laterals(fine.spurs,row,slot,eye,frustum,t.kind,lateral,tables.laterals,gust,fine.spurLimbs)
            tips.wood(fine.twigs,row,slot,eye,frustum,gust,lateral.cap-lateral.count,fine.twigLimbs)
          }
        }
        count(w.mesh,w.list.length)
      }
      const segments=tips?.finish()??0
      if(tips)count(tips.mesh,segments)
      let twigTriangles=segments?segments*tips.mesh.geometry.index.count/3:0
      if(lateral){
        count(lateral.mesh,lateral.count)
        if(lateral.count){
          lateral.link.needsUpdate=tables.laterals.needsUpdate=true
          if(lateral.joint)lateral.joint.needsUpdate=true
          twigTriangles+=lateral.count*lateral.mesh.geometry.index.count/3
        }
      }
      for(const l of castCards){
        l.mesh.userData.first=at
        for(const row of l.list){
          row.record[10]=coverSize(foliage[trees[row.tree].kind].cover,row.casting)
          row.record[11]=row.full*row.casting;write(row)
        }
        count(l.mesh,l.list.length*l.mesh.userData.per)
      }
      for(const w of castWood){
        w.mesh.userData.first=at
        for(const row of w.list)write(row)
        count(w.mesh,w.list.length)
      }
      // One triangle triggers the upload of a late mesh. Sending every
      // index of a hidden fine stem here used to defeat the 100 m budget.
      const late=fresh.shift()
      if(late&&!late.visible){
        late.userData.first=spare;upload=late.geometry
        upload.setDrawRange(0,3);count(late,1)
      }
      table.needsUpdate=true;sprung?.upload()
      return info={draws,triangles,shadowTriangles,shadowDraws,covered,twigTriangles,close:opening?[0,0]:leaves.map(l=>l.count),shoots:shown,far:farList.length}
    },
    /** Hand in a finer level of the wood of one tree, 0 is the finest. */
    setWood(i,data,level=0){
      stable=false
      const {mesh}=wood[4*i+level]
      mesh.geometry.dispose();mesh.geometry=woodGeometry(data);trees[i].wood[level]=data;fresh.push(mesh)
    },
    /** Hand in the pictures of one tree. Goes to the graphics card in two frames. */
    async setFar(i,pictures,frame=()=>new Promise(r=>requestAnimationFrame(r))){
      if(!distant)return
      trees[i].far=pictures
      for(const [t,part] of [[tables.farNormals,'normal'],[tables.farMasks,'cover']]){
        t.image.data.set(pictures[part],i*sheetSize*sheetSize*4)
        t.source.dataReady=true;t.mipmapsAutoUpdate=true
        t.addLayerUpdate(i);t.needsUpdate=true
        // If no tree is far enough to draw this chart yet, a render alone
        // won't upload it. Keep later layers from piling up at handover.
        uploader?.initTexture(t)
        await frame()
      }
      tables.balls.image.data.set([...pictures.centre,pictures.radius],4*i);tables.balls.needsUpdate=true
      pictured[i]=true;stable=false
    },
    /**
     * Optional: get everything onto the graphics card before the trees show,
     * one mesh a frame, so that the page keeps drawing. The scene has to hold
     * the group and its lights. `built` says that the shaders exist already.
     */
    async warm(renderer,scene,camera,frame=()=>new Promise(r=>requestAnimationFrame(r)),built=false,phase=null,drawFrame=null){
      stable=false;uploader=renderer
      // One representative per shader, with its separate caster if present.
      // All prefix lengths share the same quad. Warming every empty batch used
      // to take a frame each, even with no extra shader or useful data.
      const passes=new Map(),rest=[],building=[]
      for(const m of group.children){
        m.visible=false
        const detail=m===farMesh||!!m.geometry.attributes.link
        if(!m.geometry.index||phase==='primary'&&detail||phase==='detail'&&!detail)continue
        m.userData.first=spare;m.geometry.instanceCount=1
        if(!passes.has(m.material))passes.set(m.material,[])
        const pair=passes.get(m.material)
        if(!pair.some(other=>other.layers.mask===m.layers.mask))pair.push(m)
        else if(!phase&&(m.geometry.attributes.bough||opening&&m.geometry.attributes.normal)&&(!separate||!m.castShadow))rest.push(m)
      }
      tips?.warm(spare)
      for(const l of leaves){l.link.setXYZW(0,spare,0,0,0);l.link.needsUpdate=true}
      table.needsUpdate=true
      // Stage array textures one species at a time. Generate the mip chain
      // only once, after the last layer, and skip empty far sheets entirely.
      let load=0
      for(const t of [tables.normals,tables.masks,light,tables.packets,tables.farNormals,tables.farMasks,...Object.values(charts).flatMap(c=>[c.colour,c.surface]),corks?.colour,corks?.surface]){
        if(!t||!t.source.dataReady)continue
        const bytes=t.image.data.byteLength,n=bytes>6e6&&t.isDataArrayTexture?t.image.depth:1
        if(bytes/n>6e6&&renderer.backend?.isWebGPUBackend&&renderer.copyTextureToTexture&&
          t.format===RGBAFormat&&t.image.data instanceof Uint8Array){
          if(load)await frame()
          await uploadStrips(renderer,t,frame)
          load=6e6
          continue
        }
        for(let i=0;i<n;i++){
          if(load&&load+bytes/n>6e6){await frame();load=0}
          if(n>1){
            t.mipmapsAutoUpdate=i===n-1
            t.addLayerUpdate(i);t.needsUpdate=true
          }
          renderer.initTexture(t);load+=bytes/n
        }
      }
      await frame()
      if(!built)for(const [mesh] of passes.values()){
        mesh.visible=true
        try{building.push(renderer.compileAsync(mesh,camera,scene))}finally{mesh.visible=false}
        await frame()
      }
      await Promise.all(building)
      // Shadow shaders first appear during a draw. Restore the backend before
      // yielding so the main loop and another planting never inherit this hook.
      const {backend}=renderer,create=backend.createRenderPipeline,aside=!!renderer._pipelines?.isReady,own=Object.hasOwn(backend,'createRenderPipeline')
      const open=[]
      function draw(meshes){
        if(aside)backend.createRenderPipeline=function(object,promises){return create.call(this,object,promises??open)}
        const ranges=meshes.map(m=>m.geometry.drawRange.count)
        for(const m of meshes){m.geometry.setDrawRange(0,3);m.visible=true}
        try{renderer.render(scene,camera)}finally{
          meshes.forEach((m,i)=>{m.visible=false;m.geometry.setDrawRange(0,ranges[i])})
          if(aside){if(own)backend.createRenderPipeline=create;else delete backend.createRenderPipeline}
        }
      }
      // A host with an animation loop can make the warm-up draw its
      // regular scene frame, instead of drawing the whole scene twice.
      const submit=meshes=>{
        if(drawFrame)return drawFrame(()=>draw(meshes))
        draw(meshes)
        return frame()
      }
      for(const pair of passes.values())await submit(pair)
      if(open.length){
        await Promise.all(open)
        await submit([...passes.values()].flat())
      }
      // Real instances of other seeds need buffers, but share the programs.
      let batch=[];load=0
      for(const mesh of rest){
        const g=mesh.geometry,bytes=g.index.array.byteLength+Object.values(g.attributes).reduce((s,a)=>s+a.array.byteLength,0)
        if(load&&load+bytes>4e6){await submit(batch);batch=[];load=0}
        batch.push(mesh);load+=bytes
      }
      if(batch.length)await submit(batch)
    },
    /** How many limbs bend right now, and how many bodies touch them. */
    get limbs(){return sprung?.state??null},
    dispose(){
      uploader=null;sprung?.dispose()
      group.removeFromParent()
      for(const m of new Set(group.children.map(mesh=>mesh.material)))m.dispose()
      for(const mesh of group.children)mesh.geometry.dispose()
      for(const t of [tables.packets,tables.shoots,tables.laterals,tables.boxes,tables.species,tables.frames,tables.normals,tables.masks,table,light,outlines,veins,tables.farNormals,tables.farMasks,tables.balls])t?.dispose()
      if(corks){corks.colour.dispose();corks.surface.dispose()}
      for(const c of Object.values(charts)){c.colour.dispose();c.surface.dispose()}
    }}
}
