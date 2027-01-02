// Pictures of grown trees for the distance, lit by the scene like the trees themselves. For the classic WebGLRenderer.
// Metres, y up. Needs only Three.js and trees from `weedsjs/trees`, `weedsjs/conifers` or `weedsjs/shrubs`.
import * as THREE from 'three'
import {leafTransmittance,patchLeafShader} from './transmission.js'

const COMMON=`
  varying vec3 vCard;varying vec2 vSides;varying mat3 vTree;varying vec3 vLook;
  uniform sampler2D uSkin;uniform vec4 uCrown;uniform vec3 uShape;uniform vec4 uCells;uniform float uGlow;uniform vec2 uStand;
  uniform vec3 uWeedsLeaf;
  vec3 cardPoint;float cardShade;
  // Way of a ray through the crown in crown widths; a rounded body stands in for the leaves.
  float cardWay(vec3 d){vec3 q=(cardPoint-uCrown.xyz)/uShape,e=d/uShape;float a=dot(e,e),b=dot(q,e),c=dot(q,q)-1.,k=b*b-a*c;if(k<=0.)return 0.;k=sqrt(k);return max(0.,k-b-max(0.,-b-k))/a/uCrown.w;}`

/**
 * Takes a tree from `views` sides and returns `{ geometry, material, shadow, textures, dispose }` for one upright card that turns to the
 * viewer. Use it with an `InstancedMesh`; the turn, scale and colour of each instance count. Neighbouring sides melt into each other.
 * `size` is the height of the picture, `map` the cut-out picture of leaf sprays with factors of two, as from `createNeedleTexture`.
 * `translucency` scales the light through the leaves. `fill` thickens the crown at a distance.
 * `shadow` is the `customDepthMaterial` of a mesh that casts shadows from directional and spot lights.
 * Set `material.alphaToCoverage` for soft edges on a multisampled canvas or target.
 */
export function createTreeCard(renderer,tree,{views=8,size=512,map=null,glow=1,translucency=glow,fill=.12,cutoff=.4}={}){
  const {species,season,tissue}=tree.leaves.userData
  const pass=new THREE.Vector3(...leafTransmittance(species,translucency,season))
  if(!Number.isInteger(views)||views<1||views>16)throw new RangeError('views must be a whole number from 1 to 16')
  if(!(size>=32&&size<=2048))throw new RangeError('size must lie between 32 and 2048')
  const box=new THREE.Box3(),crown=new THREE.Box3()
  for(const g of [tree.wood,tree.leaves]){g.computeBoundingBox();box.union(g.boundingBox)}
  crown.copy(tree.leaves.boundingBox)
  const R=Math.max(-box.min.x,box.max.x,-box.min.z,box.max.z)*1.04,low=Math.min(0,box.min.y),H=box.max.y*1.015-low,w=Math.max(16,Math.min(Math.floor(renderer.capabilities.maxTextureSize/views),Math.round(size*2*R/H/4)*4))
  const target=new THREE.WebGLRenderTarget(w*views,size,{count:2,samples:4,generateMipmaps:true,minFilter:THREE.LinearMipmapLinearFilter,magFilter:THREE.LinearFilter,anisotropy:4})
  // First picture: colour as square root, so that dark greens keep their steps. Second: normal of the tree and depth.
  // Store tissue in the length of the existing normal. Short marks wood
  // or fruit. For mixed crowns the longest vectors mark pale petals.
  const leafLength=tissue?'(q.y<-.5&&q.x<-.5?(q.x< -1.5?.125:.5):.35)':'.5'
  const plain=(picture,blade)=>new THREE.ShaderMaterial({glslVersion:THREE.GLSL3,defines:picture?{CUT:1}:{},side:THREE.DoubleSide,vertexColors:true,uniforms:{leaf:{value:picture},look:{value:new THREE.Vector3()},reach:{value:R}},
    vertexShader:'uniform vec3 look;uniform float reach;out vec3 tint,face;out vec2 q;out float deep;void main(){tint=color;face=normal;q=uv;vec3 d=normalize((vec4(0.,0.,1.,0.)*modelMatrix).xyz);deep=dot(position,d)/reach;gl_Position=projectionMatrix*modelViewMatrix*vec4(position,1.);}',
    fragmentShader:`layout(location=0) out vec4 skin;layout(location=1) out vec4 form;in vec3 tint,face;in vec2 q;in float deep;uniform sampler2D leaf;
      void main(){vec3 c=tint;
      #ifdef CUT
        vec4 t=texture(leaf,q);if(t.a<${cutoff.toFixed(3)})discard;c*=t.rgb*2.;
      #endif
      skin=vec4(sqrt(clamp(c,0.,1.)),1.);form=vec4(normalize(face)*${blade?leafLength:'.125'}+.5,deep*.5+.5);}`})
  const flat=[plain(null,false),plain(map,true)],scene=new THREE.Scene(),mean=new THREE.Color(),one=new THREE.Color(),c=tree.leaves.attributes.color
  for(let v=0;v<views;v++){const o=new THREE.Group();o.position.x=(2*v+1)*R;o.rotation.y=-v/views*Math.PI*2;for(const [i,g] of [tree.wood,tree.leaves].entries()){const m=new THREE.Mesh(g,flat[i]);m.frustumCulled=false;o.add(m)}scene.add(o)}
  // A bare tree takes the colour of its wood.
  const shade=c.count?c:tree.wood.attributes.color
  for(let i=0;i<shade.count;i+=31)mean.add(one.fromBufferAttribute(shade,i));mean.multiplyScalar(1/Math.max(1,Math.ceil(shade.count/31)))
  if(species==='willow'&&mean.r>mean.g)pass.fromArray(leafTransmittance(species,translucency,'autumn'))
  const eye=new THREE.OrthographicCamera(0,2*R*views,low+H,low,0,4*R);eye.position.z=2*R
  const old={target:renderer.getRenderTarget(),alpha:renderer.getClearAlpha(),colour:renderer.getClearColor(new THREE.Color()),auto:renderer.autoClear,shadows:renderer.shadowMap.needsUpdate}
  // The empty ground holds the mean colour of the leaves and no direction, so that small picture levels get no dark rims.
  renderer.shadowMap.needsUpdate=false;renderer.autoClear=false;renderer.setRenderTarget(target);const gl=renderer.getContext()
  renderer.clear();gl.clearBufferfv(gl.COLOR,0,[...mean.toArray().map(Math.sqrt),0]);gl.clearBufferfv(gl.COLOR,1,[.5,.5,.5,.5])
  renderer.render(scene,eye);renderer.setRenderTarget(old.target);renderer.setClearColor(old.colour,old.alpha);renderer.autoClear=old.auto;renderer.shadowMap.needsUpdate=old.shadows
  flat.forEach(m=>m.dispose())
  // Without leaves the body that dims the light shrinks to a point in the middle of the wood.
  if(crown.isEmpty())crown.setFromCenterAndSize(box.getCenter(new THREE.Vector3()),new THREE.Vector3(2e-3,2e-3,2e-3))
  const middle=crown.getCenter(new THREE.Vector3()),half=crown.getSize(new THREE.Vector3()).multiplyScalar(.5).max(new THREE.Vector3(1e-3,1e-3,1e-3)),wide=c.count?Math.max(half.x,half.z):1
  const geometry=new THREE.PlaneGeometry(2*R,H).translate(0,low+H/2,0)
  // Bounds for every turn of the card.
  geometry.boundingSphere=new THREE.Sphere(new THREE.Vector3(0,low+H/2,0),Math.hypot(R,H/2));geometry.boundingBox=new THREE.Box3(new THREE.Vector3(-R,low,-R),new THREE.Vector3(R,low+H,R))
  const material=new THREE.MeshStandardMaterial({map:target.textures[0],alphaTest:.42,roughness:.95,side:THREE.DoubleSide}),uniforms={uSkin:{value:target.textures[1]},uCrown:{value:new THREE.Vector4(...middle.toArray(),wide)},uShape:{value:new THREE.Vector3(half.x,half.y,half.z).multiplyScalar(1.02)},uCells:{value:new THREE.Vector4(views,R,w*views,size)},uGlow:{value:1},uStand:{value:new THREE.Vector2(low,H)}}
  uniforms.uWeedsLeaf={value:pass}
  if(tissue)uniforms.uWeedsPetal={value:new THREE.Vector3(...leafTransmittance('petal',translucency))}
  material.name='tree-card';material.customProgramCacheKey=()=>'weedsjs-card'+fill+'/'+!!tissue
  material.onBeforeCompile=s=>{
    Object.assign(s.uniforms,uniforms)
    s.vertexShader=s.vertexShader.replace('#include <common>','#include <common>\nvarying vec3 vCard;varying vec2 vSides;varying mat3 vTree;varying vec3 vLook;uniform vec4 uCells;')
      .replace('#include <beginnormal_vertex>',`
        #ifdef USE_INSTANCING
          mat4 cardStand=modelMatrix*instanceMatrix;
        #else
          mat4 cardStand=modelMatrix;
        #endif
        vec3 cardX=normalize(cardStand[0].xyz),cardUp=normalize(cardStand[1].xyz),cardZ=normalize(cardStand[2].xyz);
        vec3 cardEye=isOrthographic?vec3(viewMatrix[0][2],viewMatrix[1][2],viewMatrix[2][2]):cameraPosition-cardStand[3].xyz;
        vLook=vec3(dot(cardEye,cardX),0.,dot(cardEye,cardZ));vLook/=max(length(vLook),1e-4);
        vec3 cardSide=vec3(vLook.z,0.,-vLook.x);float cardTurn=atan(vLook.x,vLook.z)/6.2831853*uCells.x;
        vSides=vec2(mod(floor(cardTurn),uCells.x),smoothstep(.4,.6,fract(cardTurn)));vCard=vec3(uv,position.x);
        vTree=mat3(viewMatrix)*mat3(cardX,cardUp,cardZ);vec3 objectNormal=vLook;`)
      .replace('#include <begin_vertex>','vec3 transformed=cardSide*position.x+vec3(0.,position.y,0.);')
      .replace('#include <shadowmap_vertex>',`#include <shadowmap_vertex>
        #if defined(USE_SHADOWMAP) && NUM_DIR_LIGHT_SHADOWS > 0
          // Read other casters at the depth of the sun-facing sheet.
          // The two turned planes must not cut a shadow across one another.
          vec4 cardAxis=cardStand*vec4(0.,position.y,0.,1.);
          float clearCard=.012;
          #ifdef USE_REVERSED_DEPTH_BUFFER
            clearCard=-clearCard;
          #endif
          #pragma unroll_loop_start
          for ( int i = 0; i < NUM_DIR_LIGHT_SHADOWS; i ++ ) {
            {
              vec3 axis=transpose(directionalShadowMatrix[ i ])[2].xyz;
              vec3 across=axis-cardUp*dot(axis,cardUp);
              float depth=dot(worldPosition.xyz-cardAxis.xyz,across)*dot(axis,axis)/max(1.e-12,dot(across,across));
              vDirectionalShadowCoord[ i ].z=(directionalShadowMatrix[ i ]*worldPosition).z-depth-clearCard*length(axis);
            }
          }
          #pragma unroll_loop_end
        #endif`)
    s.fragmentShader=s.fragmentShader.replace('#include <common>','#include <common>'+COMMON)
      .replace('#include <map_fragment>',`
        float cardNo=floor(vSides.x+.5);vec2 cardA=vec2((cardNo+vCard.x)/uCells.x,vCard.y),cardB=vec2((mod(cardNo+1.,uCells.x)+vCard.x)/uCells.x,vCard.y),cardU=dFdx(vCard.xy)*uCells.zw/vec2(uCells.x,1.),cardV=dFdy(vCard.xy)*uCells.zw/vec2(uCells.x,1.);
        // A little sharper than the usual level: leaves should sparkle, not melt.
        vec2 cardDx=dFdx(vCard.xy)/vec2(uCells.x,1.)*.7,cardDy=dFdy(vCard.xy)/vec2(uCells.x,1.)*.7;float cardMip=max(0.,.5*log2(max(dot(cardU,cardU),dot(cardV,cardV))));
        // Between two sides both stay whole for a moment, so that the crown never gets thin.
        vec4 texel=textureGrad(map,cardA,cardDx,cardDy),form=textureGrad(uSkin,cardA,cardDx,cardDy);vec2 cardAt=cardA;
        if(vSides.y>0.){vec4 other=textureGrad(map,cardB,cardDx,cardDy),face=textureGrad(uSkin,cardB,cardDx,cardDy);float a=texel.a*min(1.,2.-2.*vSides.y),b=other.a*min(1.,2.*vSides.y);if(b>a){texel=other;form=face;cardAt=cardB;}texel.a=max(a,b);}
        texel.a*=1.+cardMip*${fill.toFixed(3)};diffuseColor.rgb*=texel.rgb*texel.rgb;diffuseColor.a=texel.a;
        // Leaves that lie deeper than those round them sit in their shade.
        float cardPit=0.;for(int i=1;i<=2;i++)cardPit+=.5*smoothstep(-.02,.13,textureLod(uSkin,cardAt+vec2(0.,float(i)*5./uCells.w),cardMip+float(i)+1.).a-form.a);cardShade=1.-.72*cardPit;
        cardPoint=vec3(vLook.z,0.,-vLook.x)*vCard.z+vec3(0.,uStand.x+vCard.y*uStand.y,0.)+vLook*(form.a*2.-1.)*uCells.y;`)
      // The usual softening takes the slope of the picture, which is all noise in leaves this small.
      .replace('#include <alphatest_fragment>',`
        #ifdef ALPHA_TO_COVERAGE
          diffuseColor.a=smoothstep(alphaTest-.12,alphaTest+.2,diffuseColor.a);if(diffuseColor.a<=0.)discard;
        #else
          if(diffuseColor.a<alphaTest)discard;
        #endif`)
      .replace('#include <normal_fragment_begin>','float faceDirection=1.;vec3 cardFace=form.xyz*2.-1.;vec3 normal=normalize(vTree*cardFace+vec3(0.,0.,1e-4));vec3 nonPerturbedNormal=normal;')
      // Leaves in the depth of the crown get less sun, and less of the sky from above.
      .replace('#include <aomap_fragment>','#include <aomap_fragment>\nreflectedLight.indirectDiffuse*=cardShade*(.38+.62*exp(-1.1*cardWay(vec3(0.,1.,0.))));')
    if(tissue)s.fragmentShader='uniform vec3 uWeedsPetal;\n'+s.fragmentShader
    const pigment=tissue?'mix(uWeedsLeaf,uWeedsPetal,smoothstep(.75,.95,length(cardFace)))':'uWeedsLeaf'
    patchLeafShader(s,{pass:'uGlow*'+pigment+'*smoothstep(.3,.69,length(cardFace))',
      before:'directLight.color*=cardShade*cardShade*exp(-.2-1.7*cardWay(directLight.direction*vTree));'})
  }
  // For shadow maps: the card turns to the light and shows it the side that lies there.
  const shadow=new THREE.ShaderMaterial({side:THREE.DoubleSide,uniforms:{map:{value:target.textures[0]},views:{value:views}},
    vertexShader:`varying vec2 q;uniform float views;void main(){
      #ifdef USE_INSTANCING
        mat4 stand=modelMatrix*instanceMatrix;
      #else
        mat4 stand=modelMatrix;
      #endif
      // Third column of the inverse view: towards the light. A lamp overhead still sees the card from some side.
      mat4 back=inverse(viewMatrix);vec3 way=projectionMatrix[2][3]==0.?back[2].xyz:back[3].xyz-stand[3].xyz,x=normalize(stand[0].xyz),z=normalize(stand[2].xyz);vec2 l=vec2(dot(way,x),dot(way,z))+vec2(0.,1e-5);l/=length(l);
      q=vec2((mod(floor(atan(l.x,l.y)/6.2831853*views+.5),views)+uv.x)/views,uv.y);gl_Position=projectionMatrix*viewMatrix*stand*vec4(l.y*position.x,position.y,-l.x*position.x,1.);}`,
    fragmentShader:'varying vec2 q;uniform sampler2D map;void main(){if(texture2D(map,q).a<.35)discard;gl_FragColor=vec4(1.);}'});shadow.name='tree-card-shadow'
  return{geometry,material,shadow,textures:target.textures,dispose(){target.dispose();geometry.dispose();material.dispose();shadow.dispose()}}
}
