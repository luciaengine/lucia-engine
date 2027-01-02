import {BufferGeometry,Color,DataTexture,LinearFilter,LinearMipmapLinearFilter,DoubleSide,Float32BufferAttribute,Mesh,MeshDepthMaterial,MeshStandardMaterial,RGBADepthPacking,Vector3} from 'three'
import {cellSeed,positive,random,finite} from './seed.js'
import {blade,cluster,template,tau,vinePixels} from './vine-form.js'
import {leafTransmittance,patchLeafShader} from './transmission.js'

const v=(...args)=>new Vector3(...args)
const offset=(p,d,length)=>p.clone().addScaledVector(d,length)
const levels=['far','mid','near']
const palettes={
  houseVine:['9cc84b','568331','e3ae30','7e492b'],
  climbingRose:['84aa43','396329','be7832','804329'],
  ivy:['629342','31592f','48642d','304e32']
}

// Parallel transport keeps a wrapped cane continuous through vertical spans.
function train(g,curve,options,index,secondary=false){
  const {species,seed,season,radius,density,fruit,level}=options
  const grape=species==='houseVine',rose=species==='climbingRose'
  const rng=random(cellSeed(seed,index,0))
  const length=positive(curve.getLength(),'curve length')
  const count=Math.max(2,Math.ceil(length/.085))
  const {normals,binormals}=curve.computeFrenetFrames(count,false)
  const phase=tau*rng(),speed=2.1+rng()
  const start=secondary?Math.floor(count*.32):0
  const path=[],radii=[],directions=[]
  for(let i=0;i<=count;i++){
    const t=i/count,s=t*length,a=phase+s*speed+.34*Math.sin(5*s)
    const split=Math.min(1,Math.max(0,(i-start)/9))
    const angle=a+(secondary?split*2.85:0)
    const d=normals[i].multiplyScalar(Math.cos(angle)).addScaledVector(binormals[i],Math.sin(angle))
    const r=(.011+.023*Math.exp(-s*1.6))*(1-.79*t*t)*(secondary?1-.44*split:1)
    const p=curve.getPointAt(t)
    finite(p.lengthSq(),'curve point')
    directions.push(d)
    path.push(offset(p,d,radius+r+.004))
    radii.push(r)
  }
  if(!secondary){
    // Flare the root and seat the first ring just below the foot.
    path.unshift(offset(path[0],curve.getTangentAt(0),-.018))
    radii.unshift(radii[0]*1.3)
  }
  const wood={color:new Color(0x71442b),kind:9,scale:.44/(3.24*(length+.1))}
  g.tube(path.slice(start),radii.slice(start),[3,5,9][level],wood)
  const stem={color:new Color(0x736531)}
  function twig(points,r){
    const widths=points.map((_,i)=>r*(1-.62*i/(points.length-1)))
    if(level===2)g.tube(points,widths,4,stem)
    else g.strip(points,widths,stem)
  }
  const bare=season==='winter'&&species!=='ivy'
  const palette=palettes[species]
  const green=new Color('#'+palette[['spring','summer','autumn','winter'].indexOf(season)])
  if(!secondary)train(g,curve,options,index,true)
  else for(let j=0;j<7;j++)rng()
  for(let i=start+1;i<count;i++){
    const t=i/count
    if(rng()>Math.min(.94,density*(.14+.8*t))||rng()<.22+.2*Math.sin(i*.47+phase))continue
    const shoot=random(cellSeed(seed,index,secondary?-i:i))
    const d=directions[i],a=Math.atan2(d.z,d.x)
    const hanging=t>.64&&shoot()<.42
    const nodes=[path[i]],n=3+Math.floor(shoot()*5)
    for(let j=1;j<=n;j++){
      const angle=a+.55*Math.sin(j+phase)
      const step=v(Math.cos(angle),hanging?-.4-j*.39:.9-j*.19,Math.sin(angle))
      // Leave the support radially before arching out or hanging down.
      step.lerp(d,.76/j).normalize()
      nodes.push(offset(nodes.at(-1),step,.06+.04*shoot()))
    }
    twig(nodes,.004)
    if(bare)continue
    for(let j=1;j<=n;j++){
      const yaw=a+(j%2?1:-1)*(.64+shoot()*1.23)
      const tilt=(hanging?-.85:-.45)+shoot()*.74
      const base=offset(nodes[j],v(Math.cos(yaw),.4+shoot(),Math.sin(yaw)),.046)
      twig([nodes[j],base],.0018)
      const tone=shoot(),color=green.clone()
      if(season==='autumn'&&grape)color.lerp(new Color(0xda5317),Math.min(1,tone*2)).lerp(new Color(0x932433),Math.max(0,2*tone-1))
      color.multiplyScalar(.63+.65*shoot())
      const size=(grape?.16:rose?.084:.113)*(.68+.56*shoot())*(j===n?.74:1)
      const part={color,tone,base,size}
      if(grape)blade(g,level,part,base,yaw,tilt,shoot()-.5,size)
      else{
        simpleLeaf(g,part,yaw,tilt,rose)
        if(rose)for(const sign of [-1,1]){
          const side=nodes[j].clone().lerp(base,.64)
          simpleLeaf(g,{...part,base:side,size:size*.8},yaw+sign*1.14,tilt-.18,true)
        }
      }
    }
    if(grape&&level&&shoot()<.55){
      const curl=[nodes[n]]
      for(let k=1;k<=24;k++){
        const w=k*.68
        curl.push(offset(nodes[n],d,k*.005).add(v(.012*Math.sin(w),.012*(1-Math.cos(w)),0)))
      }
      twig(curl,.0012)
    }
    if(grape&&fruit&&t>.38&&season!=='spring'&&cellSeed(seed,index,secondary?-i:i)%7===0){
      const top=nodes[2].clone()
      top.y-=.056
      twig([nodes[2],top],.003)
      cluster(g,level,stem,top,cellSeed(seed,i,index))
    }
    if(rose&&hasBloom(seed,index,i)&&season!=='autumn')bloom(g,nodes[n],a,level)
  }
}

function simpleLeaf(g,part,yaw,tilt,rose){
  const {base,size}=part
  const forward=v(Math.cos(yaw)*Math.cos(tilt),Math.sin(tilt),Math.sin(yaw)*Math.cos(tilt))
  const side=v(-Math.sin(yaw),0,Math.cos(yaw))
  const up=side.clone().cross(forward)
  const outline=rose?[[0,0],[.28,.25],[.33,.5],[.23,.77],[0,1]]:
    [[0,0],[.21,-.08],[.41,-.09],[.32,.19],[.54,.32],[.61,.48],[.28,.45],[.22,.69],[0,1]]
  for(const sign of [-1,1]){
    const center=g.vertex(offset(base,forward,.33*size),up,part,0,0,1.3)
    let last
    for(const [x,y] of outline){
      const p=offset(base,forward,y*size).addScaledVector(side,x*sign*size).addScaledVector(up,-size*(x*x*.6+y*y*.14))
      const id=g.vertex(p,offset(up,side,sign*x).normalize(),part)
      if(last!=null)g.indices.push(center,sign>0?last:id,sign>0?id:last)
      last=id
    }
  }
}

const hasBloom=(seed,index,i)=>cellSeed(seed,i,index)%3!==0

function bloom(g,p,yaw,level){
  const axis=v(Math.cos(yaw),.54,Math.sin(yaw)).normalize()
  const side=v(-Math.sin(yaw),0,Math.cos(yaw))
  const count=[6,11,21][level]
  for(let i=0;i<count;i++){
    const f=i/count,r=.053*(1-.82*f)
    const radial=side.clone().applyAxisAngle(axis,i*2.4)
    const tangent=axis.clone().cross(radial)
    const part={color:new Color(0xf65775).lerp(new Color(0x860f34),f),petal:true}
    const base=g.vertex(p,axis,part,0,0,.4)
    const tip=offset(p,radial,r).addScaledVector(axis,.02+.031*f)
    for(let j=-2;j<=2;j++){
      const q=offset(tip,tangent,r*.34*j).addScaledVector(radial,-r*.09*j*j)
      q.addScaledVector(axis,.004*Math.sin(i*3+j)-.002*j*j)
      const normal=offset(axis,radial,-.4-f).addScaledVector(tangent,.42*j).normalize()
      const id=g.vertex(q,normal,part,0,0,1.2)
      if(j>-2)g.indices.push(base,id-1,id)
    }
  }
}

// Share the procedural pixels, with an independently disposable texture per mesh.
let atlas
function surfaceMap(){
  if(atlas)return atlas.clone()
  const {data:source,width,height}=vinePixels()
  const data=new Uint8Array(source.length*2)
  for(let i=0;i<source.length;i+=4){
    const value=Math.min(255,174+source[i]*.32+(source[i+1]-128)*.32)
    data[i]=data[i+1]=data[i+2]=value
    data[i+3]=255
    const k=source.length+i
    data[k]=data[k+1]=data[k+2]=Math.min(255,45+source[i+3])
    data[k+3]=255
  }
  data.fill(180,0,3)
  const map=new DataTexture(data,width,height*2)
  map.generateMipmaps=true
  map.magFilter=LinearFilter
  map.minFilter=LinearMipmapLinearFilter
  map.needsUpdate=true
  atlas=map
  return map.clone()
}

export function createClimbingPlant({curves,species='houseVine',lod='near',seed=1,season='summer',radius=.033,density=1,fruit=false,translucency=1,receiveShadow=true,castShadow=false}={}){
  const level=levels.indexOf(lod)
  if(level<0||!Object.hasOwn(palettes,species)||!['spring','summer','autumn','winter'].includes(season))
    throw new RangeError('Invalid climber lod, species or season')
  if(!Array.isArray(curves)||!curves.length)throw new TypeError('Supply support curves')
  positive(radius,'radius')
  positive(density,'density')
  finite(seed,'seed')
  const leaf=new Vector3(...leafTransmittance(species,translucency,species==='ivy'?'summer':season))
  const uv=[],positions=[],colors=[],normals=[],flex=[],indices=[]
  const grape=new Color(0x423157),bark=new Color(0x674023)
  const g=template({indices,vertex(p,n,part,u,w,light=1){
    const c=part.kind===3?grape:part.color??bark
    if(part.base&&species==='houseVine')uv.push(u,w*.5)
    else if(part.kind===9)uv.push(u,.51+w*part.scale)
    // Both signs sample the neutral corner of the clamped atlas.
    else uv.push(part.petal?-.002:.002,.001)
    positions.push(p.x,p.y,p.z)
    normals.push(n.x,n.y,n.z)
    colors.push(c.r*light,c.g*light,c.b*light)
    flex.push(part.base?p.distanceTo(part.base)/part.size:0)
    return flex.length-1
  }})
  curves.forEach((curve,i)=>train(g,curve,{species,seed,season,radius,density,fruit,level},i))
  const geometry=new BufferGeometry()
  for(const [name,data] of Object.entries({position:positions,normal:normals,color:colors,flex}))
    geometry.setAttribute(name,new Float32BufferAttribute(data,name==='flex'?1:3))
  geometry.setIndex(indices)
  geometry.setAttribute('uv',new Float32BufferAttribute(uv,2))
  const map=surfaceMap()
  const material=new MeshStandardMaterial({map,color:new Color(1.42,1.42,1.42),vertexColors:true,side:DoubleSide})
  const time={value:0},wind={value:0}
  material.customProgramCacheKey=()=>'weedsjs-climbing-plant-v2/'+species+'/'+!!translucency
  function bend(shader){
    shader.uniforms.vineTime=time
    shader.uniforms.vineWind=wind
    shader.vertexShader='attribute float flex; uniform float vineTime, vineWind;\n'+shader.vertexShader.replace(
      '#include <begin_vertex>',`#include <begin_vertex>
      float phase=position.x*3.+position.z*2.+vineTime*2.;
      transformed.x+=vineWind*(.004*sin(phase)*smoothstep(0.,1.,position.y)+.018*flex*sin(phase*2.+position.y*4.));
      transformed.y+=vineWind*.013*flex*cos(phase*2.3);`)
  }
  material.onBeforeCompile=shader=>{
    bend(shader)
    if(!translucency)return
    shader.uniforms.uWeedsLeaf={value:leaf}
    shader.uniforms.uWeedsPetal={value:new Vector3(...leafTransmittance('petal',translucency))}
    shader.vertexShader='uniform vec3 uWeedsLeaf,uWeedsPetal; varying vec3 vWeedsPass;\n'+shader.vertexShader.replace(
      '#include <begin_vertex>',`#include <begin_vertex>
      vWeedsPass=uv.x<0.?uWeedsPetal:(flex>0.?uWeedsLeaf:vec3(0.));`)
    shader.fragmentShader='varying vec3 vWeedsPass;\n'+shader.fragmentShader
    patchLeafShader(shader,{pass:'vWeedsPass',vein:species==='houseVine'?'(sampledDiffuseColor.r-.71)*4.':'0.'})
  }
  const mesh=new Mesh(geometry,material)
  mesh.receiveShadow=receiveShadow
  mesh.castShadow=castShadow
  if(castShadow){
    mesh.customDepthMaterial=new MeshDepthMaterial({side:DoubleSide,depthPacking:RGBADepthPacking})
    mesh.customDepthMaterial.onBeforeCompile=bend
  }
  return {mesh,update(seconds,strength=.5){
    time.value=finite(seconds,'seconds')
    wind.value=finite(strength,'strength')
  },dispose(){
    map.dispose()
    mesh.customDepthMaterial?.dispose()
    geometry.dispose()
    material.dispose()
  }}
}
