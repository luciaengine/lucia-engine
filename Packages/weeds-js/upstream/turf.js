// Dense grass for the classic WebGLRenderer. Blades stand in repeated tiles, height and growth of the ground travel with
// the viewer in two small textures, so moving costs a few texture rows instead of a new scatter. Metres, y up.
import * as THREE from 'three'
import {leafTransmittance,patchLeafShader} from './transmission.js'

const mod=(a,n)=>(a%n+n)%n
function stream(seed){let a=seed>>>0;return()=>{a=a+0x6d2b79f5|0;let t=Math.imul(a^a>>>15,1|a);t=t+Math.imul(t^t>>>7,61|t)^t;return((t^t>>>14)>>>0)/4294967296}}

/** Near blades have four parts, distant ones a single triangle. `density` is blades per square metre, `reach` metres. */
export const turfRings=Object.freeze([
  Object.freeze({reach:15,density:430,parts:3,tile:4}),
  Object.freeze({reach:38,density:95,parts:2,tile:8}),
  Object.freeze({reach:95,density:22,parts:1,tile:16})
])

/** Square window over the ground that wraps round. Each texel holds height, growth, cover and dryness. */
export function createTurfWindow(sample,{size,cell}){
  const n=Math.round(size/cell),data=new Float32Array(n*n*4),texture=new THREE.DataTexture(data,n,n,THREE.RGBAFormat,THREE.FloatType),out={y:0,grow:1,cover:1,dry:0}
  const box=new THREE.Vector4(1e9,1e9,cell,n);let ci=null,cj=null
  texture.minFilter=texture.magFilter=THREE.NearestFilter;texture.needsUpdate=true
  const put=(i,j)=>{out.y=0;out.grow=out.cover=1;out.dry=0;sample(i*cell,j*cell,out);const k=(mod(j,n)*n+mod(i,n))*4;data[k]=out.y;data[k+1]=out.grow;data[k+2]=out.cover;data[k+3]=out.dry}
  /** Moves the window. Returns how many texels were sampled again. */
  function follow(x,z,force=false){
    const a=Math.round(x/cell)-(n>>1),b=Math.round(z/cell)-(n>>1),fresh=force||ci===null
    if(!fresh&&Math.abs(a-ci)<n/16&&Math.abs(b-cj)<n/16)return 0
    let count=0
    for(let j=b;j<b+n;j++)for(let i=a;i<a+n;i++)if(fresh||i<ci||i>=ci+n||j<cj||j>=cj+n){put(i,j);count++}
    ci=a;cj=b;box.set(a*cell,b*cell,cell,n);texture.needsUpdate=true
    return count
  }
  /** Whether nothing grows in a square: `true` or `false` for the part inside the window, `null` when some of it lies outside and the rest is bare. */
  function bareAt(x,z,side){
    if(ci===null)return null
    const i0=Math.floor(x/cell),j0=Math.floor(z/cell),i1=Math.ceil((x+side)/cell),j1=Math.ceil((z+side)/cell)
    for(let j=Math.max(j0,cj);j<=Math.min(j1,cj+n-1);j++)for(let i=Math.max(i0,ci);i<=Math.min(i1,ci+n-1);i++){const k=(mod(j,n)*n+mod(i,n))*4;if(data[k+2]>0&&data[k+1]>0)return false}
    return i0<ci||j0<cj||i1>=ci+n||j1>=cj+n?null:true
  }
  return{texture,box,follow,bareAt,heightAt(x,z){const i=Math.round(x/cell),j=Math.round(z/cell);return ci===null||i<ci||j<cj||i>=ci+n||j>=cj+n?null:data[(mod(j,n)*n+mod(i,n))*4]}}
}

// Rows of a blade by height. Corn keeps its rows for the ear, so that few of them still show its outline.
const rowsAt=(rows,ear)=>Array.from({length:rows+1},(_,i)=>i===rows?1:!ear||!i?i/rows:rows<3?ear.from+(1-ear.from)*.35*i:i===rows-2?ear.from:i===rows-1?ear.from+(1-ear.from)*.5:ear.from*i/(rows-2))

function tileGeometry({density,parts,tile},seed,ear){
  const level=rowsAt(parts,ear),r=stream(seed),count=Math.round(density*tile*tile),rows=parts,verts=rows*2+1,pos=new Float32Array(count*verts*3),blade=new Float32Array(count*verts*4),up=new Int8Array(count*verts*3),index=new Uint32Array(count*(rows*2-1)*3)
  let q=0
  for(let b=0;b<count;b++){
    const x=r()*tile,z=r()*tile,side=[r(),r(),r()],first=b*verts
    for(let v=0;v<verts;v++){
      const k=first+v,t=level[v===verts-1?rows:v>>1]
      pos.set([x,t,z],k*3);blade.set([v===verts-1?0:v&1?1:-1,...side],k*4);up[k*3+1]=127
    }
    for(let row=0;row<rows;row++){
      const a=first+row*2
      if(row===rows-1){index[q++]=a;index[q++]=a+1;index[q++]=a+2}
      else{index.set([a,a+1,a+2,a+2,a+1,a+3],q);q+=6}
    }
  }
  const g=new THREE.BufferGeometry()
  g.setAttribute('position',new THREE.BufferAttribute(pos,3));g.setAttribute('normal',new THREE.BufferAttribute(up,3,true));g.setAttribute('blade',new THREE.BufferAttribute(blade,4));g.setIndex(new THREE.BufferAttribute(index,1))
  return g
}

const colourDefault=`vec3 turfColour(vec2 p,float dry){
  float a=sin(p.x*.31+sin(p.y*.23)*1.7)*sin(p.y*.27+1.3)*.5+.5,b=sin(p.x*1.13+p.y*.71)*sin(p.y*1.37-p.x*.4)*.5+.5;
  return mix(mix(vec3(.075,.13,.03),vec3(.16,.21,.06),a*.7+b*.3),vec3(.31,.27,.12),dry);}`

/**
 * Grass that follows the camera on WebGLRenderer.
 * `sample(x, z, out)` fills `out.y` (ground height), `out.grow` (blade length, 0 to 1), `out.cover` (share of blades that stand)
 * and `out.dry`, all but the height defaulting to a lush lawn. `colour` replaces the palette: GLSL with
 * `vec3 turfColour(vec2 p, float dry)` in linear colour, `uniforms` are the values it needs. `ear` turns the blades into standing
 * corn: `{from, width, hue, nod}` with the start of the ear as a share of the height, its half width in metres and a factor on the colour.
 */
export function createTurf({sample=()=>{},height=.42,width=.0052,rings=turfRings,windows=[{size:64,cell:.25},{size:208,cell:1}],colour=colourDefault,uniforms={},ceiling=60,seed=1,ear=null,translucency=1,castShadow=false,receiveShadow=true}={}){
  if(!(height>0)||!(width>0)||!rings.length||rings.some(r=>!(r.tile>0&&r.tile<Infinity&&r.reach>0))||windows.length!==2)throw new RangeError('Turf needs a height, a width, rings and two windows')
  if(ear&&!(ear.from>0&&ear.from<1&&ear.width>0))throw new RangeError('An ear needs a start between 0 and 1 and a width')
  const E=ear&&{hue:[1.25,1.12,.85],nod:.5,...ear},f=v=>Number(v).toFixed(5)
  const pass=new THREE.Vector3(...leafTransmittance(E?'wheat':'grass',translucency))
  const dry=new THREE.Vector3(...leafTransmittance('dry',translucency))
  const group=new THREE.Group(),fields=windows.map(w=>createTurfWindow(sample,w)),shared={uNear:{value:fields[0].texture},uWide:{value:fields[1].texture},uNearBox:{value:fields[0].box},uWideBox:{value:fields[1].box},uTurf:{value:new THREE.Vector4(height,width,0,0)},uBreeze:{value:new THREE.Vector2(.5,.2)},uEye:{value:new THREE.Vector3()},...uniforms}
  group.name='turf'
  const sets=rings.map((ring,i)=>{
    const material=new THREE.MeshStandardMaterial({roughness:.82,side:THREE.DoubleSide}),geometry=tileGeometry(ring,seed*31+i,E),inner=i?rings[i-1].reach:0
    // Tile and reach are written into the shader, so they belong to its key.
    material.customProgramCacheKey=()=>'weedsjs-turf'+i+':'+ring.tile+':'+ring.reach+(E?JSON.stringify(E):'')+colour+!!translucency
    function compile(s,depth){
      Object.assign(s.uniforms,shared)
      // Depth shaders normally construct a normal only for displacement.
      // Here that block also computes the actual camera-relative blade.
      if(depth)s.vertexShader=s.vertexShader.replace('#include <beginnormal_vertex>','')
        .replace('#include <begin_vertex>','#include <beginnormal_vertex>\n#include <begin_vertex>')
      s.vertexShader=s.vertexShader.replace('#include <common>',`#include <common>
        attribute vec4 blade;varying vec3 vBlade;uniform highp sampler2D uNear,uWide;uniform vec4 uNearBox,uWideBox,uTurf;uniform vec2 uBreeze;uniform vec3 uEye;
        ${colour}
        vec4 turfCell(highp sampler2D m,vec4 box,vec2 p,out vec2 grade){
          vec2 u=p/box.z,c=floor(u),f=u-c;ivec2 n=ivec2(int(box.w)),a=ivec2(mod(c,box.w)),b=(a+1)%n;
          vec4 q=texelFetch(m,a,0),r=texelFetch(m,ivec2(b.x,a.y),0),s=texelFetch(m,ivec2(a.x,b.y),0),t=texelFetch(m,b,0);
          grade=vec2(mix(r.x-q.x,t.x-s.x,f.y),mix(s.x-q.x,t.x-r.x,f.x))/box.z;return mix(mix(q,r,f.x),mix(s,t,f.x),f.y);}
        bool turfInside(vec4 box,vec2 p){vec2 d=p-box.xy;return min(d.x,d.y)>box.z&&max(d.x,d.y)<box.z*(box.w-2.);}
        float turfHash(vec2 p){return fract(sin(dot(p,vec2(12.9898,78.233)))*43758.5453);}`)
        .replace('#include <beginnormal_vertex>',`
        vec2 tileAt=instanceMatrix[3].xz;float salt=turfHash(tileAt*.137);
        vec2 local=mod(position.xz+vec2(salt,fract(salt*7.31))*${f(ring.tile)},${f(ring.tile)}),rootAt=tileAt+local,grade=vec2(0.);
        vec4 field=turfInside(uNearBox,rootAt)?turfCell(uNear,uNearBox,rootAt,grade):turfInside(uWideBox,rootAt)?turfCell(uWide,uWideBox,rootAt,grade):vec4(0.);
        vec3 rnd=fract(blade.yzw+salt*vec3(3.7,5.3,9.1));float away=distance(uEye,vec3(rootAt.x,field.x,rootAt.y)),t=position.y;
        float fade=1.-smoothstep(${(ring.reach*.62).toFixed(1)},${ring.reach.toFixed(1)},away+(rnd.z-.5)*${(ring.reach*.2).toFixed(1)});
        float stand=step(rnd.y,field.z)*fade*step(.02,field.y),tall=uTurf.x*field.y*(.42+.58*rnd.z)*stand,turn=rnd.x*6.2832;
        vec2 along=vec2(cos(turn),sin(turn)),across=vec2(-along.y,along.x);
        float gust=sin(uTurf.w*1.7-dot(rootAt,normalize(uBreeze+1e-4))*.55)*.5+.5,flutter=sin(uTurf.w*4.3+rnd.z*17.+rootAt.x)*.18;
        vec2 bend=along*(.18+.5*rnd.y)${E?'*.3':''}+uBreeze*(gust*.55+flutter);
        vec3 objectNormal=normalize(vec3(-grade.x,1.,-grade.y)+.42*vec3(-along.x*(1.-t),0.,-along.y*(1.-t)));`)
        .replace('#include <begin_vertex>',`
        float half_=uTurf.y*(.7+.6*rnd.y)*(1.+away*${inner?'.075':'.03'})*(1.-t*t*.85)*stand;${E?`
        // The ear: a spindle on the upper end of a stalk that thins out only a little.
        float grain=smoothstep(${f(E.from-.02)},${f(E.from+(1-E.from)*.3)},t)*(1.-smoothstep(${f(E.from+(1-E.from)*.55)},1.,t)*.75);
        half_=(uTurf.y*.42+${f(E.width)}*grain*(.75+.5*rnd.z))*(1.+away*${inner?'.05':'.02'})*stand;`:''}
        vec3 transformed=vec3(local.x,field.x-.01,local.y);
        transformed.xz+=bend*tall*t*t*.8+across*blade.x*half_;transformed.y+=tall*(t-.22*t*t*length(bend));${E?`
        transformed.xz+=along*tall*${f(E.nod)}*(1.-${f(E.from)})*grain*t;transformed.y-=tall*${f(E.nod)}*.35*(1.-${f(E.from)})*grain*rnd.y;`:''}
        vec3 hue=turfColour(rootAt,clamp(field.w,0.,1.));vBlade=hue*mix(.5,1.32,pow(t,.8))*(.8+.4*rnd.y);${E?`vBlade*=mix(vec3(1.),vec3(${E.hue.map(f).join(',')}),grain);`:''}
        vBlade=mix(vBlade,vBlade*vec3(1.35,1.15,.8),step(.86,rnd.x)*t);`)
      if(depth)return
      s.fragmentShader=s.fragmentShader.replace('#include <common>','#include <common>\nvarying vec3 vBlade;').replace('#include <color_fragment>','diffuseColor.rgb*=vBlade;')
        .replace('#include <normal_fragment_begin>','vec3 normal=normalize(vNormal);vec3 nonPerturbedNormal=normal;float faceDirection=1.;')
      if(!translucency)return
      s.uniforms.uWeedsLeaf={value:pass}
      s.uniforms.uWeedsDry={value:dry}
      // The ground-biased lighting normal is a poor proxy for a blade
      // at sunrise. Use the actual bend and bearing for transmission.
      const vary='varying vec3 vTurfPass,vTurfBlade;\n'
      s.vertexShader=vary+'uniform vec3 uWeedsLeaf,uWeedsDry;\n'+s.vertexShader.replace('#include <project_vertex>',`
        vTurfBlade=normalize(normalMatrix*vec3(-along.x,dot(bend,along)*1.6*t,-along.y));
        vTurfPass=mix(uWeedsLeaf,uWeedsDry,clamp(field.w,0.,1.))*(.12+.88*t)${E?'*(1.-.78*grain)':''};
        #include <project_vertex>`)
      s.fragmentShader=vary+s.fragmentShader
      patchLeafShader(s,{pass:'vTurfPass',normal:'normalize(vTurfBlade)'})
    }
    material.onBeforeCompile=s=>compile(s,false)
    const span=Math.ceil(ring.reach/ring.tile)+1,mesh=new THREE.InstancedMesh(geometry,material,(span*2+1)**2)
    mesh.frustumCulled=false;mesh.receiveShadow=receiveShadow;mesh.castShadow=castShadow;mesh.count=0;mesh.name='turf-'+i;group.add(mesh)
    if(castShadow){
      mesh.customDepthMaterial=new THREE.MeshDepthMaterial({side:THREE.DoubleSide,depthPacking:THREE.RGBADepthPacking})
      mesh.customDepthMaterial.onBeforeCompile=s=>compile(s,true)
      mesh.customDepthMaterial.customProgramCacheKey=material.customProgramCacheKey
    }
    // Which tiles are bare, one place per tile of the square that follows the camera.
    const side=span*2+1
    return{ring,mesh,span,side,atX:new Float64Array(side*side),atZ:new Float64Array(side*side),known:new Int8Array(side*side)}
  })
  const frustum=new THREE.Frustum(),view=new THREE.Matrix4(),ball=new THREE.Sphere(),M=new THREE.Matrix4(),eye=shared.uEye.value,probe={}
  const groundAt=(x,z)=>fields[0].heightAt(x,z)??fields[1].heightAt(x,z)??0
  // Tiles without a blade would cost their vertices all the same. The answer holds until a window moves.
  const isBare=({side,atX,atZ,known},i,j,x,z,T)=>{
    const k=mod(j,side)*side+mod(i,side)
    if(!known[k]||atX[k]!==x||atZ[k]!==z){atX[k]=x;atZ[k]=z;known[k]=(fields[0].bareAt(x,z,T)??fields[1].bareAt(x,z,T))===true?2:1}
    return known[k]===2
  }
  // How far the ground of a tile rises or falls from its middle, for slopes that leave the plain ball.
  const relief=(x,z,T,y)=>{
    let most=0
    for(let a=0;a<3;a++)for(let b=0;b<3;b++){const u=x+a*T/2,v=z+b*T/2;most=Math.max(most,Math.abs((fields[0].heightAt(u,v)??fields[1].heightAt(u,v)??y)-y))}
    return most
  }
  const seen=reach=>ball.center.distanceTo(eye)-ball.radius<=reach&&frustum.intersectsSphere(ball)
  let stale=true
  const api={group,rings:sets.map(s=>s.mesh),
    /** Call once per picture. `wind` is a world vector, its length sets the strength. `refresh()` first when the ground has changed. */
    update(camera,seconds=0,wind){
      camera.updateMatrixWorld();eye.setFromMatrixPosition(camera.matrixWorld)
      sample(eye.x,eye.z,probe);group.visible=eye.y-(probe.y??0)<ceiling;if(!group.visible)return 0
      let count=0;for(const f of fields)count+=f.follow(eye.x,eye.z,stale);stale=false;if(count)for(const s of sets)s.known.fill(0)
      shared.uTurf.value.w=seconds;if(wind)shared.uBreeze.value.set(wind.x,wind.z)
      frustum.setFromProjectionMatrix(view.multiplyMatrices(camera.projectionMatrix,camera.matrixWorldInverse),camera.coordinateSystem)
      for(const set of sets){
        const{ring,mesh,span}=set
        const T=ring.tile,ci=Math.floor(eye.x/T),cj=Math.floor(eye.z/T);let n=0
        for(let j=-span;j<=span;j++)for(let i=-span;i<=span;i++){
          const x=(ci+i)*T,z=(cj+j)*T,cx=x+T/2,cz=z+T/2,y=groundAt(cx,cz)
          ball.center.set(cx,y,cz);ball.radius=T*.78+height
          if(!seen(ring.reach)){ball.radius=Math.hypot(T*.78,relief(x,z,T,y))+height;if(!seen(ring.reach))continue}
          if(isBare(set,ci+i,cj+j,x,z,T))continue
          mesh.setMatrixAt(n++,M.makeTranslation(x,0,z))
        }
        mesh.count=n;mesh.visible=n>0;mesh.instanceMatrix.needsUpdate=true
      }
      return count
    },
    refresh(){stale=true},
    dispose(){group.removeFromParent();for(const{mesh}of sets){mesh.geometry.dispose();mesh.material.dispose();mesh.customDepthMaterial?.dispose();mesh.dispose()}for(const f of fields)f.texture.dispose()}
  }
  return api
}
