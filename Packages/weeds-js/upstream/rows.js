// Row crops for the classic WebGLRenderer: cabbages, potatoes, beet or maize in drills that follow the viewer.
// Plants stand on one endless lattice per crop, so walking there and back finds the same plant again. Metres, y up.
import * as THREE from 'three'
import {createPlantGeometry,plantCatalog} from './geometry.js'
import {applyLeafTransmission} from './transmission.js'
import {unit} from './seed.js'

/** Reach of the levels in metres for a plant half a metre high. */
export const rowReach=Object.freeze({near:3,mid:7,far:14,stand:60})

/** The variants of one plant in several levels, `[{geometries, upTo}]`, ready for `createRowCrops`. */
export function rowLevels(species,{reach=rowReach,variants,...options}={}){
  const info=plantCatalog[species]
  if(!info)throw new RangeError('Unknown plant species')
  const kinds=variants??Array.from({length:info.variants},(_,i)=>i)
  if(!kinds.length||kinds.some(v=>!(v>=0&&v<info.variants)))throw new RangeError('Unknown variant of a plant')
  const steps=Object.entries(reach).filter(([lod])=>lod!=='stand'||info.stand)
  // Plants without a stand keep their far level up to the last limit.
  if(!info.stand&&reach.stand>steps.at(-1)[1])steps.at(-1)[1]=reach.stand
  return steps.map(([lod,upTo])=>({geometries:kinds.map(variant=>createPlantGeometry(species,{...options,lod,variant})),upTo}))
}

const hash=(a,b,c)=>{let h=Math.imul(a|0,374761393)^Math.imul(b|0,668265263)^Math.imul(c|0,2147483629);h=Math.imul(h^h>>>13,1274126177);return((h^h>>>16)>>>0)/4294967296}

/**
 * `crops` lists `{levels, row, step, scale, loose}`: distance between drills and between plants in a drill, `scale` as `[min, max]`
 * and `loose` the scatter along and across the drill. `sample(x, z, out)` fills `out.crop` (index, or -1 for none), `out.y` (ground)
 * and `out.thin` (share of plants that are missing). `cull` leaves out what lies behind the camera passed to `update`. `turn` is the angle of the drills around y; one array entry per crop is allowed.
 */
export function createRowCrops({crops,sample,material:own,turn=0,tile=6,stir=1.5,cull=true,ceiling=60,seed=1,translucency=1,castShadow=false,receiveShadow=true}={}){
  unit(translucency,'translucency')
  if(!crops?.length||crops.some(c=>!c.levels?.length||!(c.row>0)||!(c.step>0)||c.levels.some((l,i)=>!(l.upTo>(i?c.levels[i-1].upTo:0)))))throw new RangeError('A row crop needs levels with a rising reach, a row and a step')
  if(typeof sample!=='function')throw new RangeError('Row crops need a sample function')
  const materials=new Map()
  function materialFor(g){
    if(own!==undefined)return own
    const {species,season}=g.userData,plant=!!(g.attributes.transmission&&g.attributes.organ)
    const key=species+'/'+season+'/'+plant
    if(!materials.has(key)){
      const options={species,season,plant,translucency}
      const m=applyLeafTransmission(new THREE.MeshStandardMaterial({
        vertexColors:true,roughness:.85,side:THREE.DoubleSide
      }),options)
      materials.set(key,m)
    }
    return materials.get(key)
  }
  const group=new THREE.Group(),o=new THREE.Object3D(),tone=new THREE.Color(),eye=new THREE.Vector3(),last=new THREE.Vector3(1e9,0,0),look=new THREE.Vector3(),facing=new THREE.Vector3(),out={}
  let half=Math.PI
  group.name='row-crops'
  const sets=crops.map((c,i)=>{
    const reach=c.levels.at(-1).upTo,a=Array.isArray(turn)?turn[i]??0:turn
    return{...c,i,reach,cos:Math.cos(a),sin:Math.sin(a),turn:a,tiles:new Map(),meshes:c.levels.map(l=>l.geometries.map(g=>{
      const m=new THREE.InstancedMesh(g,materialFor(g),64);m.count=0;m.visible=false;m.receiveShadow=receiveShadow;m.castShadow=castShadow;m.frustumCulled=false;m.name='row-crop-'+i;group.add(m);return m
    }))}
  })
  // Plants of one square of the lattice, in the turned frame of its crop.
  function plant(s,ti,tj){
    const list=[],{row,step,loose=.08,scale=[.85,1.15]}=s,i0=Math.ceil(ti*tile/row),i1=Math.ceil((ti+1)*tile/row),j0=Math.ceil(tj*tile/step),j1=Math.ceil((tj+1)*tile/step),k=seed*7919+s.i*131
    for(let i=i0;i<i1;i++)for(let j=j0;j<j1;j++){
      const u=i*row+(hash(i,j,k)-.5)*loose*row,v=j*step+(hash(i,j,k+1)-.5)*loose*2*step,x=u*s.cos+v*s.sin,z=-u*s.sin+v*s.cos
      out.crop=-1;out.y=0;out.thin=0;sample(x,z,out)
      if(out.crop!==s.i||hash(i,j,k+2)<out.thin)continue
      list.push(x,out.y,z,hash(i,j,k+3)*6.2832,scale[0]+(scale[1]-scale[0])*hash(i,j,k+4),hash(i,j,k+5),.82+.3*hash(i,j,k+6))
    }
    return list
  }
  function room(m,n){
    if(m.instanceMatrix.count>=n)return
    const size=Math.ceil(n*1.5);m.dispose();m.instanceMatrix=new THREE.InstancedBufferAttribute(new Float32Array(size*16),16);m.instanceColor=new THREE.InstancedBufferAttribute(new Float32Array(size*3),3)
  }
  function sort(){
    let total=0
    for(const s of sets){
      const u=eye.x*s.cos-eye.z*s.sin,v=eye.x*s.sin+eye.z*s.cos,span=Math.ceil(s.reach/tile),ci=Math.floor(u/tile),cj=Math.floor(v/tile),seen=new Map(),lists=s.meshes.map(l=>l.map(()=>[]))
      for(let j=cj-span;j<=cj+span;j++)for(let i=ci-span;i<=ci+span;i++){
        const du=Math.max(i*tile-u,u-(i+1)*tile,0),dv=Math.max(j*tile-v,v-(j+1)*tile,0);if(du*du+dv*dv>s.reach**2)continue
        if(half<Math.PI){
          const a=(i+.5)*tile-u,b=(j+.5)*tile-v,x=a*s.cos+b*s.sin,z=-a*s.sin+b*s.cos,d=Math.hypot(x,z)
          if(d>tile*1.5&&(x*facing.x+z*facing.z)/d<Math.cos(Math.min(Math.PI,half+Math.asin(tile*.75/d)))){const kept=s.tiles.get(i+','+j);if(kept)seen.set(i+','+j,kept);continue}
        }
        const key=i+','+j,list=s.tiles.get(key)??plant(s,i,j);seen.set(key,list)
        for(let q=0;q<list.length;q+=7){
          // The limits are ragged, otherwise a ring would run through the field.
          const d=Math.hypot(list[q]-eye.x,list[q+1]-eye.y,list[q+2]-eye.z)*(.9+.2*list[q+5]),l=s.levels.findIndex(k=>d<=k.upTo)
          // The last quarter thins out instead of ending at a line.
          if(l>=0&&d<s.reach*(.75+.25*(list[q+5]*7.3%1))){const kinds=lists[l];kinds[Math.floor(list[q+5]*kinds.length*.9999)].push(list,q)}
        }
      }
      s.tiles=seen
      lists.forEach((kinds,l)=>kinds.forEach((all,k)=>{
        const m=s.meshes[l][k],n=all.length/2;room(m,n);if(!m.instanceColor)m.instanceColor=new THREE.InstancedBufferAttribute(new Float32Array(m.instanceMatrix.count*3),3)
        for(let i=0;i<n;i++){const p=all[i*2],q=all[i*2+1];o.position.set(p[q],p[q+1],p[q+2]);o.rotation.y=p[q+3];o.scale.setScalar(p[q+4]);o.updateMatrix();m.setMatrixAt(i,o.matrix);m.setColorAt(i,tone.setScalar(p[q+6]))}
        m.count=n;m.visible=n>0;m.instanceMatrix.needsUpdate=m.instanceColor.needsUpdate=true;total+=n
      }))
    }
    return total
  }
  return{group,meshes:sets.map(s=>s.meshes),
    /** Call once per picture. Returns true when plants were placed anew, which happens every `stir` metres. */
    update(camera){
      camera.updateMatrixWorld();eye.setFromMatrixPosition(camera.matrixWorld)
      out.crop=-1;out.y=0;out.thin=0;sample(eye.x,eye.z,out);group.visible=eye.y-out.y<ceiling
      if(!group.visible)return false
      // Looking steeply down shows ground on every side. A turn of 12 degrees fits into the margin.
      look.set(0,0,-1).transformDirection(camera.matrixWorld);const level=Math.hypot(look.x,look.z);look.y=0;look.normalize()
      // An orthographic picture has no cone from the eye, so nothing is left out for it.
      const wide=!cull||level<.75||camera.isOrthographicCamera?Math.PI:Math.min(Math.PI,Math.atan(Math.tan((camera.fov??90)*Math.PI/360)*(camera.aspect??1)/(camera.zoom??1)/level)+.3)
      if(eye.distanceTo(last)<stir&&wide<=half+.02&&(half===Math.PI||look.dot(facing)>.978))return false
      half=wide;facing.copy(look);last.copy(eye);sort();return true
    },
    /** Call after the ground or the plan of the fields has changed. */
    refresh(){for(const s of sets)s.tiles.clear();last.set(1e9,0,0)},
    dispose(){group.removeFromParent();for(const s of sets)for(const l of s.meshes)for(const m of l)m.dispose();for(const m of materials.values())m.dispose()}
  }
}
