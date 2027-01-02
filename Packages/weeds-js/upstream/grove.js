// Woods and orchards for the classic WebGLRenderer: every tree picks its detail by distance, crowns move in the wind and
// leaves let the light through. Metres, y up. Needs only Three.js and trees from `weedsjs/trees`.
import * as THREE from 'three'
import {overlap} from './grove-range.js'
import {createMatureGrove} from './mature-grove.js'
import {growTree} from './trees.js'
import {bindLeafColour,patchLeafShader} from './transmission.js'
import {unit} from './seed.js'

export {createMatureGrove}

/** Reach of the details in metres for a tree of ordinary size. */
export const groveReach=Object.freeze({full:20,mid:50,low:130,far:Infinity})

/** The same tree in several details, ready for `createGrove`. `options` are those of `growTree`. */
export function growLevels(form='broad',options={},reach=groveReach){
  return Object.entries(reach).map(([detail,upTo])=>({tree:growTree(form,{...options,detail}),upTo}))
}

const BEND=`
  uniform vec4 uWind;
  vec3 groveBend(vec3 p,vec3 root,float loose){
    float phase=dot(root.xz,vec2(.071,.053)),t=uWind.w,strength=length(uWind.xz),h=max(p.y-root.y,0.);
    float gust=.55+.45*sin(t*.9-phase*3.)+.18*sin(t*2.3+phase*11.);
    vec3 d=vec3(uWind.x,0.,uWind.z)*gust*h*h*.0016;
    if(loose>0.){vec3 q=p*1.7+phase;d+=vec3(sin(t*3.1+q.x+q.y),.6*sin(t*3.7+q.z),cos(t*2.9+q.z-q.y))*strength*.035*min(1.,h*.5);}
    return d;}`

function moving(source,shared,leaf,band,info){
  const m=source.clone(),before=source.onBeforeCompile
  const variant=info.tissue?'mixed':info.species==='willow'?'willow':'plain'
  m.customProgramCacheKey=()=>'weedsjs-grove-'+(leaf?'leaf':'wood')+Boolean(band)+variant+source.customProgramCacheKey()
  m.onBeforeCompile=(s,r)=>{
    before?.call(source,s,r);Object.assign(s.uniforms,shared)
    const bend=`transformed+=inverse(mat3(modelMatrix)*mat3(instanceMatrix))*groveBend(stood,rootAt,${leaf?'1.':'0.'});`
    s.vertexShader=s.vertexShader.replace('#include <common>','#include <common>'+BEND).replace('#include <project_vertex>',`
      #ifdef USE_INSTANCING
        vec3 rootAt=(modelMatrix*vec4(instanceMatrix[3].xyz,1.)).xyz;vec3 stood=(modelMatrix*instanceMatrix*vec4(transformed,1.)).xyz;
        // Back into the space of the instance, so that shadows, fog and logarithmic depth keep working.
        ${bend}
      #endif
      #include <project_vertex>`)
    if(band){
      s.uniforms.uBand={value:band}
      s.vertexShader=s.vertexShader.replace('#include <common>',`#include <common>
        attribute vec4 willowSway;
        float swingAt(float f,float phase,float seconds){
          float t=seconds-1.3*f;
          return f*f*(.21+.17*sin(t*1.7+phase)+.055*sin(t*3.7-phase));
        }
        varying vec4 vBark;
        varying float vDamp;
        uniform vec3 uEye;
        varying float vRange;`).replace(bend,`
        vBark=vec4(position,uv.y);
        vDamp=${leaf?'uv.x':'dot(mat3(instanceMatrix)*normal,vec3(-.72,.35,.6))'};
        vRange=distance(uEye,instanceMatrix[3].xyz)/length(instanceMatrix[0].xyz);
        float f=willowSway.x, phase=willowSway.y+dot(rootAt.xz,vec2(.31,.17));
        float lo=willowSway.z,hi=willowSway.w;
        float swing=mix(swingAt(lo,phase,uWind.w),swingAt(hi,phase,uWind.w),(f-lo)/max(.00001,hi-lo));
        vec3 delta=groveBend(stood,rootAt,0.)+vec3(uWind.x,0.,uWind.z)*swing;
        transformed+=inverse(mat3(modelMatrix)*mat3(instanceMatrix))*delta;`)
      const insert=m.isMeshDepthMaterial?'#include <clipping_planes_fragment>':'#include <color_fragment>'
      s.fragmentShader=s.fragmentShader.replace('#include <common>',`#include <common>
        uniform vec2 uBand;
        varying vec4 vBark;
        varying float vDamp;
        float grain(vec2 p){
          vec2 i=floor(p),f=fract(p);
          f=f*f*(3.-2.*f);
          vec4 n=fract(sin(dot(i,vec2(17.,83.))+vec4(0.,17.,83.,100.))*4137.);
          return mix(mix(n.x,n.y,f.x),mix(n.z,n.w,f.x),f.y);
        }
        varying float vRange;`).replace(insert,`${insert}
        vec3 hash=fract(gl_FragCoord.xyx*vec3(.1031,.11369,.13787));
        hash+=dot(hash,hash.yzx+19.19);
        float noise=fract((hash.x+hash.y)*hash.z);
        if(vRange>uBand.y*(.88+.24*noise)||vRange<=uBand.x*(.88+.24*noise)) discard;
        ${m.isMeshDepthMaterial?'':leaf?`
        if(vBark.w<-.5){
          vec2 uv=(vBark.xz+vBark.y*vec2(.31,-.23))*16.;
          float gap=grain(uv)+.37*grain(uv*3.1);
          if(gap<.59+.27*abs(vDamp))discard;
          diffuseColor.rgb*=.39+.34*gap;
        }
        if(vRange<5. && vBark.w>=0.){
          float rib=1.-smoothstep(.015,.095,abs(vDamp));
          float vein=abs(fract(15.*vBark.w-1.6*vDamp+.12*sin(40.*vBark.w))-.5);
          float detail=1.-smoothstep(1.6,4.8,vRange);
          float secondary=(1.-smoothstep(.0,.11,vein))*(1.-vDamp);
          weedsVein=detail*max(rib,.6*secondary);
          diffuseColor.rgb+=vec3(.125,.14,.037)*(rib+.23*secondary)*detail;
          diffuseColor.rgb*=1.+detail*(.12-.19*vDamp);
        }
        if(!gl_FrontFacing) diffuseColor.rgb=mix(diffuseColor.rgb,vec3(.48,.62,.44),.28*(1.-smoothstep(.2,.62,diffuseColor.r)));`:`
        if(vBark.w>=0. && vRange<30.){
          vec3 q=vBark.xyz;
          vec2 p=vec2(q.x+.52*q.z,q.y)*vec2(23.,3.2);
          vec2 r=vec2(q.z-.6*q.x,q.y)*vec2(21.,3.3);
          float patchiness=grain(p*.32)+.5*grain(r*.65);
          p.x+=1.3*patchiness+.27*grain(p*2.)+.19*grain(q.xz*36.);
          r.x+=1.8*grain(r*.45)-.32*p.y;
          float crack=abs(grain(p)-.5);
          float seam=min(crack+.16*grain(r*2.),abs(grain(r*1.6)-.48)*1.6+.21*grain(p));
          float grit=grain((q.xz+q.y*vec2(.31,.77))*210.)+.72*grain(r*9.);
          float fibres=grain(p*vec2(4.,2.)+vec2(grain(r*3.),0.));
          float ridge=.54+.35*smoothstep(.11,.24,seam+.055*(grit-.9))+.36*fibres;
          // Small scales follow the larger ridges.
          vec2 fibreUV=vec2(4.*r.x+1.3*fibres,2.4*p.y+.4*grain(q.xz*32.));
          float fissure=grain(fibreUV)+.36*grain(2.4*fibreUV)+.17*grit;
          float flakes=smoothstep(.43,.88,fissure)-.6*smoothstep(1.,1.4,fissure);
          float detail=mix(1.,.51+.91*flakes,1.-smoothstep(2.,6.,vRange));
          vec3 bark=diffuseColor.rgb*ridge*detail*(.71+.56*grit+.11*patchiness);
          float moss=smoothstep(.86,1.35,.72*vDamp+.52*patchiness+.42*grit-.47*q.y);
          float exposed=smoothstep(.018,.083,max(diffuseColor.r,diffuseColor.g));
          bark=mix(bark,vec3(.072,.101,.022)*grit*ridge,moss*exposed);
          diffuseColor.rgb=mix(bark,diffuseColor.rgb,smoothstep(9.,30.,vRange));
        }`}`)
    }
    if(!leaf||m.isMeshDepthMaterial)return
    // Leaves shade by the crown they belong to, so the back of a blade is not turned into the dark.
    s.fragmentShader=s.fragmentShader.replace('#include <common>','#include <common>\nuniform float uGlow;')
      .replace('#include <normal_fragment_begin>','vec3 normal=normalize(vNormal);vec3 nonPerturbedNormal=normal;float faceDirection=1.;')
    // A caller can supply a leaf material already using the shared helper.
    // Preserve its pigment and apply the grove strength exactly once.
    if(s.fragmentShader.includes('vec3 weedsLeafTransmission(')){
      s.fragmentShader=s.fragmentShader.replaceAll('+=weedsLeafTransmission(','+=uGlow*weedsLeafTransmission(')
    }else{
      patchLeafShader(s,{pass:'uGlow*'+bindLeafColour(s,info)})
    }
  }
  return m
}

/**
 * Pass a flat list of live mature trees for a mature grove, or use the level arrays below.
 * Plants `species`, each a list of levels `{tree, upTo}` sorted from near to far, at `places` as for `plantTrees`.
 * A level can hold `{card, upTo}` with a card from `weedsjs/cards`. A place is
 * `{at:[x,y,z], tree, turn, scale, tall, tone}`. Call `update(camera, seconds, wind)` once per picture.
 * A level may bring its own `wood` and `leaves` materials. `cull` draws only the trees that the camera of `update` can see,
 * while shadow maps still get all of them.
 */
export function createGrove(species,places,options={}){
  if(species.some(tree=>!Array.isArray(tree)))return createMatureGrove(species,places,options)
  const {wood,leaves,glow=1,translucency=glow,slack=.12,cull=false}=options
  unit(translucency,'translucency')
  if(!species.length||species.some(l=>!l.length||l.some((v,i)=>!(v.upTo>(i?l[i-1].upTo:0)))||l.at(-1).upTo!==Infinity))throw new RangeError('Levels need a rising reach that ends with Infinity')
  if(places.some(p=>!species[p.tree??0]))throw new RangeError('A place names a tree that does not exist')
  if(species.some(l=>l.some(v=>!v.card&&(!(v.wood??wood)||!(v.leaves??leaves)))))throw new RangeError('A grove needs a material for wood and one for leaves')
  const group=new THREE.Group(),shared={uWind:{value:new THREE.Vector4(1,0,.4,0)},uGlow:{value:translucency}},mats=new Map(),o=new THREE.Object3D(),tone=new THREE.Color()
  group.name='grove'
  const skin=(m,leaf,band,info={})=>{
    const k=m.uuid+leaf+(band?band.x+","+band.y:"")+(leaf?info.species+'/'+info.season+'/'+!!info.tissue:'')
    if(!mats.has(k))mats.set(k,moving(m,shared,leaf,band,info))
    return mats.get(k)
  }
  const shapes=l=>l.card?[l.card.geometry]:[l.tree.wood,l.tree.leaves]
  const rows=places.map(p=>{const k=p.scale??1;o.position.set(...p.at);o.rotation.set(0,p.turn??0,0);o.scale.set(k,k*(p.tall??1),k);o.updateMatrix();return{at:new THREE.Vector3(...p.at),kind:p.tree??0,size:Math.max(k,.01),tone:p.tone??1,matrix:o.matrix.clone(),level:-1,ball:null}})
  const depth=new THREE.MeshDepthMaterial({depthPacking:THREE.RGBADepthPacking,side:THREE.DoubleSide})
  const cards=[]
  const sets=species.map((levels,kind)=>{
    const mine=rows.filter(r=>r.kind===kind)
    const fade=levels.every(l=>l.tree?.wood.attributes.willowSway)
    const meshes=levels.map((l,j)=>shapes(l).map((g,i)=>{
      const band=g.attributes.willowSway
        ?new THREE.Vector2(fade&&j?levels[j-1].upTo:-1,!fade||l.upTo===Infinity?1e20:l.upTo):null
      const material=l.card?.material??skin(i?l.leaves??leaves:l.wood??wood,i,band,g.userData)
      const m=new THREE.InstancedMesh(g,material,Math.max(1,mine.length))
      m.setColorAt(0,tone.setScalar(1))
      m.count=0;m.castShadow=m.receiveShadow=true
      if(l.card){m.customDepthMaterial=l.card.shadow;cards.push(m)}
      // Shadows bend like the trees that throw them. Willows share one depth patch, leaves flutter apart from wood.
      else m.customDepthMaterial=skin(depth,band?0:i,band)
      m.frustumCulled=false
      group.add(m)
      // Trees behind the viewer still throw shadows, after visible ones in the buffer.
      if(cull){
        m.userData.all=0
        m.onBeforeShadow=()=>{m.userData.seen=m.count;m.count=m.userData.all}
        m.onAfterShadow=()=>{m.count=m.userData.seen}
      }
      return m
    }))
    return {levels,mine,fade,meshes}
  })
  // Cards can be shared by independent groves. Keep their original material
  // until this grove requests its own gain, then share only its textures.
  function setLight(value){
    shared.uGlow.value=unit(value,'translucency')
    for(const mesh of cards){
      const source=mesh.material,key=source.uuid+'/card'
      if(!mats.has(key)){
        const m=source.clone()
        m.customProgramCacheKey=source.customProgramCacheKey.bind(source)
        m.onBeforeCompile=(s,r)=>{
          source.onBeforeCompile(s,r)
          if(s.uniforms.uWeedsLeaf)s.uniforms.uGlow=shared.uGlow
        }
        mats.set(key,m)
      }
      mesh.material=mats.get(key)
    }
    cards.length=0
  }
  if(translucency!==1)setLight(translucency)
  if(cull)for(const s of sets){
    const box=new THREE.Box3();for(const l of s.levels)for(const g of shapes(l)){if(!g.boundingBox)g.computeBoundingBox();if(!g.boundingBox.isEmpty())box.union(g.boundingBox)}
    const ball=box.getBoundingSphere(new THREE.Sphere());for(const r of s.mine)r.ball=ball.clone().applyMatrix4(r.matrix)
  }
  const eye=new THREE.Vector3(),last=new THREE.Vector3(1e9,0,0),view=new THREE.Matrix4(),drawn=new THREE.Matrix4(),frustum=new THREE.Frustum(),ball=new THREE.Sphere(),ahead=new THREE.Vector3(),looked=new THREE.Vector3(),up=new THREE.Vector3(),tilt=new THREE.Vector3(),lens=new THREE.Matrix4()
  let changed=0
  // The view is taken wider than it is, so that small movements need no new buffers: 1 m and about 3 degrees.
  const STEP=1,TURN=.055,inside=r=>{ball.copy(r.ball);ball.radius=ball.radius*1.05+2*STEP+ball.center.distanceTo(eye)*TURN*1.5;return frustum.intersectsSphere(ball)}
  shared.uEye={value:eye}
  for(const s of sets){
    s.n=new Uint32Array(s.levels.length)
    s.shown=s.n.slice()
  }
  function put(s,r){
    for(let l=r.first;l<=r.end;l++){
      const i=s.n[l]++,pair=s.meshes[l]
      for(let j=0;j<pair.length;j++){
        pair[j].setMatrixAt(i,r.matrix)
        pair[j].setColorAt(i,tone.setScalar(r.tone))
      }
    }
  }
  function sort(far){
    let count=0
    for(let k=0;k<sets.length;k++){
      const s=sets[k]
      let dirty=false
      for(let i=0;i<s.mine.length;i++){
        const r=s.mine[i]
        if(far){
          const d=r.at.distanceTo(eye)/r.size
          let l=0
          while(d>s.levels[l].upTo)l++
          if(!s.fade&&r.level>=0&&l!==r.level&&d<s.levels[r.level].upTo*(1+slack)&&(r.level===0||d>s.levels[r.level-1].upTo*(1-slack)))l=r.level
          const prevFirst=r.first,prevEnd=r.end
          if(s.fade)overlap(r,s.levels,l,d)
          else r.first=r.end=l
          if(prevFirst!==r.first||prevEnd!==r.end||l!==r.level){r.level=l;dirty=true;count++}
        }
        if(cull){const seen=inside(r);if(seen!==r.seen){r.seen=seen;dirty=true}}
      }
      if(!dirty)continue
      s.n.fill(0)
      for(let i=0;i<s.mine.length;i++)if(!cull||s.mine[i].seen)put(s,s.mine[i])
      s.shown.set(s.n)
      if(cull)for(let i=0;i<s.mine.length;i++)if(!s.mine[i].seen)put(s,s.mine[i])
      for(let l=0;l<s.meshes.length;l++)for(let j=0;j<s.meshes[l].length;j++){
        const m=s.meshes[l][j]
        m.count=s.shown[l];m.userData.all=s.n[l];m.visible=s.n[l]>0;m.instanceMatrix.needsUpdate=m.instanceColor.needsUpdate=true
      }
    }
    return count
  }
  const fade=sets.some(s=>s.fade)
  return{group,levelOf:i=>rows[i].level,
    /** Returns how many trees changed their detail, so that a host with a still shadow map knows when to draw it again. */
    update(camera,seconds=0,wind){
      shared.uWind.value.w=seconds;if(wind){shared.uWind.value.x=wind.x;shared.uWind.value.z=wind.z}
      camera.updateMatrixWorld();eye.setFromMatrixPosition(camera.matrixWorld);group.updateWorldMatrix(true,false);group.worldToLocal(eye)
      const moved=fade?!eye.equals(last):!(eye.distanceTo(last)<STEP)
      let turned=false
      if(cull){
        view.multiplyMatrices(camera.matrixWorldInverse,group.matrixWorld);ahead.set(-view.elements[2],-view.elements[6],-view.elements[10]).normalize();up.set(view.elements[1],view.elements[5],view.elements[9]).normalize()
        turned=ahead.distanceTo(looked)>TURN||up.distanceTo(tilt)>TURN||!lens.equals(camera.projectionMatrix)
      }
      if(!moved&&!turned)return 0
      if(cull){looked.copy(ahead);tilt.copy(up);lens.copy(camera.projectionMatrix);frustum.setFromProjectionMatrix(drawn.multiplyMatrices(camera.projectionMatrix,view),camera.coordinateSystem,camera.reversedDepth)}
      // Distances count from the last place where the details were sorted.
      if(moved)last.copy(eye)
      changed=sort(moved);return changed
    },
    set({glow,translucency=glow}={}){if(translucency!==undefined)setLight(translucency)},
    dispose(){group.removeFromParent();for(const s of sets)for(const p of s.meshes)for(const m of p)m.dispose();for(const m of mats.values())m.dispose()}
  }
}
