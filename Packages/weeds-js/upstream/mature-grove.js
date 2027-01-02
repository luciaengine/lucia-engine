import * as T from 'three'
import {selectViews,views,shadowClearance,canopyShadow,farReach,viewSpan,viewTexels} from './tree-projection.js'
import {crownVolumes,neighbourSky} from './crown-light.js'
import {oakSprays,oakFans} from './oak-shoot.js'
import {frames,leafyFrame} from './mature.js'
import {overlap} from './grove-range.js'
import {matureLevels,tile,coverageMips} from './mature-distance.js'
import {oakHeight,oakAspect} from './tree-skin.js'
import {closeSprays} from './mature-close.js'
import {leafOptics,patchLeafShader} from './transmission.js'
import {unit} from './seed.js'

const hashGLSL=`
      float sampleAt(vec2 xy){
        vec3 q=fract(xy.xyx*vec3(.1031,.11369,.13787));
        q+=dot(q,q.yzx+19.19);
        return fract((q.x+q.y)*q.z);
      }
`
const rangeGLSL=`
      float cut=.88+.24*sampleAt(gl_FragCoord.xy);
      if(rangeAt<=limits.x*cut||rangeAt>limits.y*cut)discard;`

function moveWood(s){
    s.vertexShader=s.vertexShader.replace('#include <common>',`#include <common>
      varying float vTwig;
      varying float vSky;
      attribute float loose;
      attribute vec4 rind;
      attribute vec4 detail;
      varying vec4 vDetail;
      varying vec2 vOffset;
      varying vec4 vStem;
      varying float layer;
      attribute vec4 base;
      uniform vec4 gust;
      uniform vec3 observer;
      varying float rangeAt;`)
    .replace('#include <begin_vertex>',`#include <begin_vertex>
      vTwig=1.-step(0.,rind.w);vSky=abs(rind.w);layer=loose;
      vDetail=detail;vOffset=rind.yz;
      vStem=vec4((position-base.xyz)/base.w,rind.x);
      rangeAt=distance(base.xyz,observer)/base.w;
      if(rind.x>.5&&loose==0.)transformed+=normal*detail.x*base.w*(1.-smoothstep(6.,8.,distance(observer,position)));
      float h=max(0.,position.y-base.y), t=gust.w, phase=dot(base.xz,vec2(.17,.23));
      float bend=h*h*.0012*sin(.9*t+phase)+.006*h*sin(t*2.+position.x*.7+phase);
      vec3 sway=gust.xyz*(bend+.035*max(loose,0.)*sin(7.*t+position.z*5.));
      transformed+=sway;
      #ifdef TREE_SHADOW
        // Far vertices store signed half-extents in the unused normal.
        // Rebuild the plane in the light basis while retaining the
        // viewer's blend of elevations and distance bands.
        if(loose<0.){
          mat3 axes=transpose(mat3(modelViewMatrix));
          vec3 axis=normalize(axes[2]);
          vec3 card=normalize(axes[0])*normal.x+normalize(axes[1])*normal.y+sway;
          transformed=base.xyz+vec3(0.,normal.z,0.)+card-axis*dot(axis,card);
        }
      #endif
    `)
}

// Shadow cameras share the viewer's distance bands and the wood motion.
// The renderer forces alphaTest=.5 for MSAA. Use our own stroke test
// because shadow maps are single-sampled.
function fadeShadow(material,eye,band,wind){
  material.defines={...material.defines,TREE_SHADOW:1}
  material.onBeforeCompile=s=>{
    Object.assign(s.uniforms,{gust:{value:wind},observer:{value:eye},limits:{value:band}})
    moveWood(s)
    s.fragmentShader=s.fragmentShader.replace('#include <common>',`#include <common>
      varying float rangeAt,layer,vTwig;
      varying vec4 vStem,vDetail;
      uniform vec2 limits;
      ${hashGLSL}`)
    .replace('#include <map_fragment>',`
      vec2 at=vMapUv;
      if(layer<0.){
        float noise=sampleAt(gl_FragCoord.yx+73.);
        if(layer < -2.5 ? noise>=-3.-layer : noise< -1.-layer)discard;
        if(sampleAt(gl_FragCoord.xy+37.)<vStem.w)at=vDetail.xy;
      }
      float area=textureGrad(map,at,dFdx(vMapUv),dFdy(vMapUv)).a;
      if((layer<0.||vStem.w<.5)&&area<(vTwig>.5?.085:.35))discard;
      ${rangeGLSL}`)
    .replace('#include <alphatest_fragment>','')
  }
  return material
}

function classic(map,wind,eye,band){
  // Three r185 has no SunLight count in its shader preprocessor.
  const sunShadow=T.ShaderChunk.lights_fragment_begin.includes('NUM_SUN_LIGHT_SHADOWS')?'+ NUM_SUN_LIGHT_SHADOWS':''
  const transparentTarget={value:false}
  const m=new T.MeshStandardMaterial({map,vertexColors:true,side:T.DoubleSide,roughness:1,alphaToCoverage:true})
  m.transparentTarget=transparentTarget
  m.defines.TREE_SWATCHES=map.userData.leaves.length
  // onBeforeCompile closes over the band. Give the extra shadow code
  // a distinct program key even when both textures have the same format.
  if(band.y>1e9)m.defines.TREE_DISTANT=1
  else if(map.userData.summerOak)m.defines.TREE_OAK=1
  const chart=map.userData.oakChart??oakSprays
  if(chart===oakFans)m.defines.TREE_OAK_FANS=1
  // Coverage selects colour samples. Preserve the target's opaque
  // alpha instead of unpremultiplying the resolved colour twice.
  m.blending=T.CustomBlending
  m.blendSrc=T.OneFactor
  m.blendDst=T.ZeroFactor
  m.blendSrcAlpha=T.OneFactor
  m.blendDstAlpha=T.OneMinusSrcAlphaFactor
  m.onBeforeCompile=s=>{
    Object.assign(s.uniforms,{transparentTarget,leafSwatch:{value:map.userData.leaves},
      stride:{value:map.userData.stride},baked:{value:map.userData.baked},
      gust:{value:wind},observer:{value:eye},limits:{value:band}})
    moveWood(s)
    if(band.y>1e9)s.vertexShader=s.vertexShader.replace('#include <shadowmap_vertex>',`#include <shadowmap_vertex>
      #if defined(USE_SHADOWMAP) && NUM_DIR_LIGHT_SHADOWS > 0
        // Retain the ray through each visible point, but sample at the
        // depth of this tree's light-facing card. Otherwise the two
        // planes intersect in a straight shadow across the crown.
        vec4 treeCentre=modelMatrix*vec4(base.xyz+vec3(0.,normal.z,0.),1.);
        float clearance=${shadowClearance};
        #ifdef USE_REVERSED_DEPTH_BUFFER
          clearance=-clearance;
        #endif
        #pragma unroll_loop_start
        for ( int i = 0; i < NUM_DIR_LIGHT_SHADOWS; i ++ ) {
          vDirectionalShadowCoord[ i ]=directionalShadowMatrix[ i ]*worldPosition;
          vDirectionalShadowCoord[ i ].z=(directionalShadowMatrix[ i ]*treeCentre).z
            -clearance*length(transpose(directionalShadowMatrix[ i ])[2].xyz);
        }
        #pragma unroll_loop_end
      #endif
    `)
    else if(map.userData.summerOak)s.vertexShader=s.vertexShader.replace('#include <shadowmap_vertex>',`#include <shadowmap_vertex>
      #if defined(USE_SHADOWMAP) && NUM_DIR_LIGHT_SHADOWS > 0
        // A two-sided blade can face away from the sun. Move the
        // receiver towards the light so it can still transmit light.
        if(rind.z>0.){
          #ifdef USE_REVERSED_DEPTH_BUFFER
            float towardSun=1.;
          #else
            float towardSun=-1.;
          #endif
          #pragma unroll_loop_start
          for ( int i = 0; i < NUM_DIR_LIGHT_SHADOWS; i ++ ) {
            vDirectionalShadowCoord[ i ]=directionalShadowMatrix[ i ]*worldPosition;
            vDirectionalShadowCoord[ i ].z+=towardSun*directionalLightShadows[ i ].shadowNormalBias
              *length(transpose(directionalShadowMatrix[ i ])[2].xyz);
          }
          #pragma unroll_loop_end
        }
      #endif
    `)
    s.fragmentShader=s.fragmentShader.replace('#include <common>',`#include <common>
      varying float vSky;
      varying float vTwig;
      #ifdef TREE_OAK
        uniform mat4 modelViewMatrix;
        // Intersect a sun ray with the measured height differences
        // across the nearest lip, the plate and the adjacent ridge.
        float oakHorizon(sampler2D heightMap,vec2 origin,vec2 stepUV,float height,float cosine,float lod){
          float lip=textureLod(heightMap,origin+.006*stepUV,lod).b-height;
          float plate=textureLod(heightMap,origin+.014*stepUV,lod).b-height;
          float ridge=textureLod(heightMap,origin+.028*stepUV,lod).b-height;
          float horizon=.102*max(lip/.006,max(plate/.014,ridge/.028));
          return smoothstep(.01,.35,horizon-max(.0,cosine));
        }
      #endif
      uniform sampler2D baked;
      uniform vec4 leafSwatch[TREE_SWATCHES];
      uniform float stride;
      uniform bool transparentTarget;
      varying vec4 vDetail;
      varying vec2 vOffset;
      uniform vec2 limits;
      varying vec4 vStem;
      varying float layer;
      varying float rangeAt;
${hashGLSL}      `)
    .replace('#include <map_fragment>',`
      vec2 coord=vMapUv;
      vec4 field=vec4(.5,.5,.5,1.);
      #ifdef TREE_OAK
        float woodFold=1.;
      #endif
      // The grain bends over a root shoulder and turns with a bough.
      // Recover both chart directions in view space, including mirrors.
      vec2 du=dFdx(vMapUv),dv=dFdy(vMapUv);
      vec3 px=-dFdx(vViewPosition),py=-dFdy(vViewPosition);
      float hand=sign(du.x*dv.y-du.y*dv.x);
      vec3 grainX=(px*dv.y-py*du.y)*hand;
      vec3 grainY=(py*du.x-px*dv.x)*hand;
      grainX/=max(length(grainX),1.e-12);
      grainY/=max(length(grainY),1.e-12);
      if(layer<0.){
        bool other=sampleAt(gl_FragCoord.xy+37.)<vStem.w;
        if(other)coord=vDetail.xy;
        // A single inverse reprojection. Reject empty depths and disallow
        // travel across atlas cells at silhouettes.
        vec2 ddx=dFdx(vMapUv),ddy=dFdy(vMapUv);
        field=textureGrad(baked,coord,ddx,ddy);
        vec2 shift=(other?vOffset:vDetail.zw)*(field.b-.502)*min(1.,field.a*2.);
        vec2 target=coord-shift;
        vec2 grid=vec2(stride/256.);
        if(all(equal(floor(coord*grid),floor(target*grid))))coord=target;
        field=textureGrad(baked,coord,ddx,ddy);
        diffuseColor*=textureGrad(map,coord,ddx,ddy);
      }else{
        if(vStem.w>.5){
          float origin=floor(vDetail.w+.5),cols=stride/1024.;
          vec2 tile=vec2(mod(origin,cols),floor(origin/cols))*1024.;
          coord.x=(tile.x+8.+mod(coord.x*stride-tile.x-8.,1008.))/stride;
          float over=coord.y*stride-tile.y-504.,fold=1.;
          if(over>0.){
            float along=mod(over,2.*vOffset.x)-vOffset.x;
            coord.y=(tile.y+504.-vOffset.x+abs(along))/stride;
            fold=sign(along);
          }
          float strength=(1.-smoothstep(2.,7.,rangeAt))*(vStem.w>5.5?.24:1.);
          vec3 eyeDir=normalize(vViewPosition);
          vec2 ray=vec2(dot(eyeDir,grainX),fold*dot(eyeDir,grainY));
          // Bound parallax inside the guard texels at grazing angles.
          coord+=ray*(textureGrad(baked,coord,dFdx(vMapUv),dFdy(vMapUv)).b-.502)*strength*vec2(9.,3.)/stride;
          #ifdef TREE_OAK
            // Restore the guard texels after the view displacement.
            if(vOffset.y<0.)coord.x=(tile.x+8.+mod(coord.x*stride-tile.x-8.,1008.))/stride;
          #endif
          field=textureGrad(baked,coord,dFdx(vMapUv),dFdy(vMapUv));
          field.g=.502+fold*(field.g-.502);
          #ifdef TREE_OAK
            woodFold=fold;
          #endif

          vec2 repeatUV=mod((vDetail.yz+vDetail.zy*vec2(.09,-.18))/vec2(.72,.108),2.);
          vec2 micro=(tile+vec2(16.,908.)+(1.-abs(repeatUV-1.))*vec2(720.,108.))/stride;
          vec4 fibre=texture2D(baked,micro);
          vec2 weave=mod(vDetail.yz*vec2(4.,3.)/vec2(.72,.108),2.);
          vec2 small=(tile+vec2(16.,908.)+(1.-abs(weave-1.))*vec2(720.,108.))/stride;
          vec4 grit=texture2D(baked,small);
          float shade=fibre.a*(.52+.99*fibre.b)*(.65+.88*grit.b);
          #ifdef TREE_OAK
            if(vOffset.y<0.){
              float ripe=clamp(vStem.w-1.,0.,1.);
              strength*=.2+.8*ripe;
              field.rg=mix(vec2(.502),field.rg,ripe);
              field.a=mix(1.,field.a,ripe);
            }
          #endif
          diffuseColor.rgb*=field.a*mix(1.,shade,strength);
          field.rg+=strength*((fibre.rg-.502)*sign(1.-repeatUV)+.88*(grit.rg-.502)*sign(1.-weave));
        }
        // Winter strokes carry pigment in the vertex colour. Transparent
        // texels contribute only coverage, never a second RGB attenuation.
        vec4 paint=textureGrad(map,coord,dFdx(vMapUv),dFdy(vMapUv));
        #ifdef TREE_OAK
          if(vOffset.y<0.&&vStem.w<2.){
            // Mirror the node material's young rind on the first years
            // of wood. Keep the folded chart clear of the blade atlas.
            float origin=floor(vDetail.w+.5),cols=stride/1024.;
            vec2 tile=vec2(mod(origin,cols),floor(origin/cols))*1024.;
            vec2 local=abs(mod(vDetail.zy/vec2(.37,.042),2.)-1.);
            vec2 young=(tile+vec2(780.,984.)+local*vec2(184.,32.))/stride;
            float lod=clamp(log2(max(1.,length(vViewPosition)*.64)),0.,3.);
            vec3 skin=textureLod(map,young,lod).rgb*(1.37/2.35);
            paint.rgb=mix(skin,paint.rgb,clamp(vStem.w-1.,0.,1.));
          }
        #endif
        diffuseColor*=vTwig>.5?vec4(vec3(1.),paint.a):paint;
        #ifdef TREE_OAK
          // Skip the second texture lookup on clear parts of the card.
          if(vOffset.y>0.){
            if(vStem.w> -1.5){
              // A grazing projection averages several leaves into a line.
              // The Jacobian ratio measures foreshortening at any scale.
              float spread=max(1.e-18,dot(du,du)+dot(dv,dv));
              float aspect=abs(du.x*dv.y-du.y*dv.x)/spread;
              diffuseColor.a=clamp((diffuseColor.a-.0125)/.56,0.,1.)*smoothstep(.094,.196,aspect);
            }
            if(diffuseColor.a<.004)discard;
          }
          if(vOffset.y>0.&&vStem.w< -1.5){
            vec2 local=mod(coord*stride,1024.);
            vec2 d=vec2(104./74.,4.);
            vec2 uv=coord*stride-local+vec2(896.,544.)+d*vec2(mod(local.x,192.)-96.,local.y-906.);
            field=textureGrad(baked,uv/stride,d*du,d*dv);
            diffuseColor.rgb*=.32+.92*field.a+vec3(1.37,.68,.39)*field.b;
          }else if(vOffset.y>0.){
            vec2 local=mod(coord*stride,1024.);
            vec2 reduction=1./vec2(${chart.dx}.,${chart.dy}.);
            vec2 base=coord*stride-local+vec2(${chart.x}.,${chart.y}.);
            vec2 at=(base+reduction*(local-vec2(0.,512.)))/stride;
            field=textureGrad(baked,at,reduction*du,reduction*dv);
            field.rg-=vec2(.502)*field.a;
            field.b-=.5*field.a;
          }else
        #endif
        if(layer>0.&&vStem.w> -1.5&&rangeAt<7.){
          vec4 blade=textureGrad(baked,coord,dFdx(vMapUv),dFdy(vMapUv));
          float detailAt=(1.-smoothstep(3.,7.,rangeAt))*smoothstep(.75,1.,blade.a);
          float rib=(1.-smoothstep(.009,.036,abs(blade.r-.502)))*(1.-.72*blade.g);
          weedsVein=detailAt*rib;
          diffuseColor.rgb*=1.+detailAt*rib*vec3(1.7,1.3,.52);
          diffuseColor.a*=mix(1.,smoothstep(.18,.48,blade.b),detailAt);
        }
      }`)
    .replace('#include <alphatest_fragment>',`
      #ifdef TREE_OAK
        if(vOffset.y>0.){
          // Distribute the four MSAA thresholds over neighbouring pixels.
          float rank=fract(52.982*fract(dot(gl_FragCoord.xy,vec2(.06711,.00584))));
          float width=min(.245,2.*(1.-diffuseColor.a));
          if(vStem.w< -1.5){
            diffuseColor.a=clamp(.5+(diffuseColor.a-.5)/clamp(fwidth(diffuseColor.a),.035,1.),0.,1.);
          }else if(!transparentTarget&&length(vViewPosition)>=.85){
            diffuseColor.a=clamp(diffuseColor.a+width*(rank-.5),0.,1.);
          }
        }else
      #endif
      if(vTwig>.5){
        // No stochastic holes along a connected twig. A subpixel
        // width contributes partial MSAA coverage on a solid centreline.
        if(diffuseColor.a<.12)discard;
        diffuseColor.a=clamp(diffuseColor.a*1.65,.25,1.);
      }else{
        float edge=layer>0.?.025:.12;
        if(diffuseColor.a<=edge)discard;
        diffuseColor.a=clamp((diffuseColor.a-edge)/(layer>0.?.56:.76),0.,1.);
      }
      if(layer<0.){
        // A flat elevation cannot shadow its interior like a volume.
        #if defined(USE_SHADOWMAP) && (NUM_DIR_LIGHT_SHADOWS + NUM_SPOT_LIGHT_SHADOWS + NUM_POINT_LIGHT_SHADOWS ${sunShadow} > 0)
          diffuseColor.rgb*=mix(vec3(1.),vec3(${canopyShadow.join(',')}),clamp(field.a*2.-1.,0.,1.));
        #endif
        float noise=sampleAt(gl_FragCoord.yx+73.);
        if(layer < -2.5 ? noise>=-3.-layer : noise< -1.-layer)discard;
      }
${rangeGLSL}
      if(transparentTarget){
        float threshold=sampleAt(gl_FragCoord.xy+119.);
        #ifdef TREE_OAK
          if(vOffset.y>0.&&(vStem.w< -1.5||length(vViewPosition)<.85))threshold=.5;
        #endif
        if(diffuseColor.a<=threshold)discard;
        diffuseColor.a=1.;
      }
      // UVs stay in the prototype tile even when the atlas uses a smaller mip.
      float columns=stride/1024.;
      vec2 cell=floor(vMapUv*columns);
      int slot=clamp(int(cell.x+columns*cell.y),0,TREE_SWATCHES/2-1)*2;
      vec4 underside=leafSwatch[slot],passLight=leafSwatch[slot+1];
      float bladeArea=vStem.w< -1.5?1.:min(1.,abs(layer)*4.);
      if(layer<0.)bladeArea*=clamp(field.a*2.-1.,0.,1.);
      // The atlas stores ratios divided by pi. Undo that normalization
      // before the shared direct-light function applies it once.
      vec3 transmitted=diffuseColor.rgb*passLight.rgb*PI*bladeArea*min(1.,vSky);
      #ifdef TREE_OAK
        bool sunLeaf=vOffset.y>0.;
        if(sunLeaf){
          float thickness=vOffset.y*(vStem.w< -1.5?1.+1.72*field.b:.92+.56*field.b);
          transmitted=diffuseColor.rgb*passLight.rgb*PI*vec3(${leafOptics.oak.reliefTint.join(',')})/max(.1,thickness);
          if(vStem.w< -1.5)weedsVein=field.b;
        }
      #endif
      if(!gl_FrontFacing&&(layer>0.||vStem.w< -1.5))diffuseColor.rgb*=underside.rgb;`)
    .replace('#include <roughnessmap_fragment>',`#include <roughnessmap_fragment>
      if(vStem.w< -1.5)roughnessFactor=gl_FrontFacing?passLight.w:underside.w;
      #ifdef TREE_OAK
        if(sunLeaf){
          if(vStem.w> -1.5)roughnessFactor=gl_FrontFacing?.62:underside.w;
          else if(gl_FrontFacing)roughnessFactor=clamp(passLight.w+.5*(field.a-.79)+.18*field.b,.26,.7);
        }
      #endif`)
    .replace('#include <normal_fragment_begin>',`#include <normal_fragment_begin>
      if(layer!=0.&&vStem.w> -1.5)normal*=faceDirection;
      #ifdef TREE_OAK
        vec3 surfaceNormal=normal;
        if(sunLeaf){
          if(vStem.w> -1.5)normal=normalize(normal+1.68*(field.r*grainX+field.g*grainY))*faceDirection;
          else normal=normalize(normal+1.38*faceDirection*((field.r-.502)*grainX+(field.g-.502)*grainY));
        }
      #endif
      if(layer<0.){
        vec2 slope=(field.rg-.502)*2.;
        normal=normalize(vec3(slope,sqrt(max(.05,1.-dot(slope,slope)))));
      }else if(vStem.w>.5){
        normal=normalize(normal+2.1*((field.r-.502)*grainX+(field.g-.502)*grainY));
      }`)
    .replace('#include <aomap_fragment>',`#include <aomap_fragment>
      float fill=vSky*(vStem.w<-.5?.73:1.);
      #ifdef TREE_OAK
        if(sunLeaf)fill=.085+.66*vSky;
      #endif
      reflectedLight.indirectDiffuse*=fill;`)
    .replace('#include <lights_physical_fragment>',`#include <lights_physical_fragment>
      if(vStem.w< -1.5){
        float gloss=gl_FrontFacing?.54:.14;
        material.specularColor*=gloss;material.specularColorBlended*=gloss;material.specularF90*=gloss;
      }
      #ifdef TREE_OAK
        else if(sunLeaf){
          float gloss=gl_FrontFacing?.16:.05;
          material.specularColor*=gloss;material.specularColorBlended*=gloss;material.specularF90*=gloss;
        }
      #endif
      else if(layer<=0.||vStem.w<-.5){material.specularColor=material.specularColorBlended=vec3(0.);material.specularF90=0.;}`)
    patchLeafShader(s,{pass:'transmitted',before:`
      #ifdef TREE_OAK
        if(vOffset.y<0.&&rangeAt<14.){
          vec3 L=directLight.direction;
          vec2 sunUV=vec2(dot(L,grainX)*min(-vOffset.y,212.),dot(L,grainY)*woodFold*128.)/stride;
          float occluded=oakHorizon(baked,coord,sunUV,field.b,dot(surfaceNormal,L),max(0.,log2(rangeAt*.28)));
          directLight.color*=1.-.84*clamp(vStem.w-1.,0.,1.)*occluded*(1.-smoothstep(8.,14.,rangeAt));
        }
        if(sunLeaf){
          vec3 ray=normalize((vec4(directLight.direction,0.)*modelViewMatrix).xyz);
          vec3 openSky=vec3(ray.x>0.?vDetail.x:vDetail.y,vOffset.x,ray.z>0.?vDetail.z:vDetail.w);
          float beam=dot(openSky,ray*ray);
          directLight.color*=smoothstep(.04,.86,beam);
        }
      #endif
    `})
  }
  return m
}

// The last mips average thin stems and blades below the coverage
// threshold. Compensate only those foliage cells, after downsampling.
function filterSprays(tree,mipmaps,columns,i){
  const {tiers,strand}=frames.get(tree).woodForm
  if(!tree.leafCount||(!tiers&&!strand))return
  for(const mip of mipmaps){
    const size=mip.width/columns
    if(size>(strand?128:64)||size<8)continue
    const x0=i%columns*size,y0=Math.floor(i/columns)*size
    const gain=strand?(size===128?1.09:1.26):(size===64?1.12:1.35)
    for(let y=y0+size/2;y<y0+size;y++)for(let x=x0;x<x0+size;x++){
      const k=4*(y*mip.width+x)+3
      mip.data[k]=Math.min(255,Math.round(mip.data[k]*gain))
    }
  }
}

// Static placements share one index buffer per range, across all species.
// Only the visible index runs are recopied when a tree crosses a boundary.
export function createMatureGrove(trees,places,{reach:fixed,material=classic,maxTextureSize=2048,translucency=1}={}){
  unit(translucency,'translucency')
  const reach=fixed===undefined?[32,110]:fixed
  if(!trees.length||!places.length||reach.length!==2||!(reach[0]>0&&reach[1]>reach[0]))throw new RangeError('Expected trees, placements and two rising distances')
  if(!reach.every(Number.isFinite)||reach[1]>=1e9||!Number.isInteger(maxTextureSize)||maxTextureSize<2048||
    trees.length>25||places.length>64)throw new RangeError('Check reach, texture limit and grove batch size')
  // Exported arrays have no branch graph. Reject a mixed batch before
  // allocating textures or baking any of its live prototypes.
  for(const tree of trees)if(!frames.has(tree))throw new TypeError('Use original growMatureTree results for the grove')
  for(const {tree=0,at,scale=1,tall=1,tone=1,turn=0} of places){
    if(!Number.isInteger(tree)||!trees[tree]||!Array.isArray(at)||at.length!==3||
      ![...at,scale,tall,scale*tall,tone,turn].every(v=>Number.isFinite(v)&&Number.isFinite(Math.fround(v)))||
      !(Math.fround(scale)>0&&Math.fround(tall)>0&&Math.fround(scale*tall)>0&&tone>=0))throw new RangeError('Invalid grove placement')
  }
  const width=Math.ceil(Math.sqrt(trees.length)),stride=width*tile
  let size=tile
  while(width*size>maxTextureSize)size/=2
  const side=width*size,texels=viewTexels*size/tile
  // The range uniform is shared across the batch. Placement scale
  // cancels out in perspective because distances use tree space.
  let span=0,orthoSpan=0
  for(const {tree=0,tall=1,scale=1} of places){
    const extent=viewSpan*trees[tree].height*Math.max(1,tall)
    span=Math.max(span,extent)
    orthoSpan=Math.max(orthoSpan,extent*scale)
  }
  const separateSprays=trees.some(t=>{
    const f=frames.get(t).woodForm
    return t.leafCount&&(f.tiers||f.strand||f.summerOak)
  })
  function buffers(n){
    const rgba=()=>new Uint8Array(n*n*4)
    const maps={pixels:rgba(),far:rgba(),depth:rgba(),relief:rgba()}
    if(separateSprays)maps.middle=rgba()
    return maps
  }
  // Bake one full tile at a time. On smaller devices pack a lower mip
  // without changing the UV layout or allocating a full-size atlas.
  const maps=buffers(side),scratch=buffers(tile)
  const shapes=trees.map((tree,i)=>{
    const x=i%width,y=Math.floor(i/width)
    for(const data of Object.values(scratch))data.fill(0)
    const levels=matureLevels(tree,scratch.pixels,tile,0,0,scratch)
    for(const [key,data] of Object.entries(scratch)){
      const src=size===tile?data:coverageMips(data,tile,false)[Math.log2(tile/size)].data
      for(let j=0;j<size;j++)maps[key].set(src.subarray(j*size*4,(j+1)*size*4),4*((y*size+j)*side+x*size))
    }
    for(const {attributes:{uv,detail,rind}} of levels)for(let k=0;k<uv.count;k++){
      uv.setXY(k,(x+uv.getX(k))/width,(y+uv.getY(k))/width)
      if(rind.getX(k)>.5)detail.setW(k,i+detail.getW(k))
    }
    return levels
  })
  function texture(data,coverage){
    const map=new T.DataTexture(data,side,side)
    map.userData.stride=stride
    map.anisotropy=coverage?4:1
    if(coverage)map.mipmaps=coverageMips(data,side)
    map.generateMipmaps=!coverage
    map.minFilter=T.LinearMipmapLinearFilter;map.magFilter=T.LinearFilter;map.needsUpdate=true
    return map
  }
  const map=texture(maps.pixels,true),far=texture(maps.far,true)
  // One pair per prototype. Pack roughness beside the colour so close
  // blades and cards share a palette without another vertex buffer.
  far.userData.leaves=map.userData.leaves=trees.flatMap(({surface:s})=>[
    new T.Vector4(...s.back,s.backRoughness),
    new T.Vector4(...s.through.map(channel=>channel*translucency/Math.PI),s.roughness)
  ])
  far.userData.bare=map.userData.bare=trees.some(tree=>!tree.leafCount)
  map.userData.summerOak=trees.some(tree=>frames.get(tree).woodForm.summerOak)
  map.userData.onlyOak=trees.every(tree=>frames.get(tree).woodForm.summerOak)
  if(map.userData.summerOak)map.userData.oakChart=oakSprays
  map.userData.baked=texture(maps.relief,false)
  far.userData.baked=texture(maps.depth,true)
  const middle=separateSprays?texture(maps.middle,true):map
  if(separateSprays){
    middle.userData=map.userData.summerOak?{...map.userData,oakChart:oakFans}:map.userData
    trees.forEach((tree,i)=>filterSprays(tree,middle.mipmaps,width,i))
  }
  // Only the near node material reads the finer oak chart. Leave the
  // shared palette and the two coarser levels independent of it.
  if(material!==classic&&map.userData.summerOak){
    const edge=Math.min(size*2,Math.floor(maxTextureSize/width))
    if(edge>=1024){
      const n=edge*width,red=new Uint8Array(n*n)
      trees.forEach((tree,i)=>{
        const f=leafyFrame(tree).woodForm
        if(f.summerOak&&f.skin==='furrows')oakHeight(f,red,n,i%width*edge,Math.floor(i/width)*edge,edge)
      })
      const relief=map.userData.oakHeight=new T.DataTexture(red,n,n,T.RedFormat)
      relief.generateMipmaps=true
      relief.minFilter=T.LinearMipmapLinearFilter;relief.magFilter=T.LinearFilter;relief.needsUpdate=true
    }
  }
  const wind=new T.Vector4(),eye=new T.Vector3(),group=new T.Group()
  const rows=places.map(({at,tree=0,turn=0,scale=1,tall=1,tone=1})=>{
    const matrix=new T.Matrix4().makeRotationY(turn).scale(new T.Vector3(scale,scale*tall,scale)).setPosition(...at)
    return {weights:new Float64Array(6),tall,root:new T.Vector3(...at),tree,matrix,scale,tone,first:-1,end:-1,runs:[],
      sin:Math.sin(turn),cos:Math.cos(turn),half:trees[tree].height*viewSpan*.5*scale}
  })
  crownVolumes(rows,trees,trees.map(leafyFrame))
  const close=closeSprays(trees,shapes,rows,width)
  // Always start from the prototype. Far vertices move through the
  // neighbours' shade as the camera turns.
  function illuminate(row,a,j,source,k){
    const cover=neighbourSky(row.nearby,a.position.getX(j),a.position.getY(j),a.position.getZ(j))
    const signed=source.rind.getW(k),sky=Math.abs(signed)*cover
    const sun=(.54+.46*sky)*row.tone
    a.rind.setW(j,(signed<0?-1:1)*(.035+.965*sky**1.55)/(.54+.46*sky))
    a.color.setXYZ(j,source.color.getX(k)*sun,source.color.getY(k)*sun,source.color.getZ(k)*sun)
  }
  const barkPoint=new T.Vector3(),aspect=new T.Vector3(),tone=new T.Color()
  const levels=[...reach,Infinity].map((upTo,l)=>{
    const vertexCount=rows.reduce((n,r)=>n+shapes[r.tree][l].attributes.position.count,0)
    const indexCount=rows.reduce((n,r)=>n+shapes[r.tree][l].index.count,0)
    const pool=l===0?close:null
    const g=new T.BufferGeometry(),indices=new Uint32Array(indexCount+(pool?.indices??0))
    for(const [name,n] of Object.entries({position:3,normal:3,color:3,uv:2,loose:1,rind:4,base:4,detail:4}))
      g.setAttribute(name,new T.BufferAttribute(new Float32Array((vertexCount+(pool?.vertices??0))*n),n))
    let start=0
    for(const row of rows){
      const shape=shapes[row.tree][l],a=g.attributes
      const form=leafyFrame(trees[row.tree]).woodForm
      const part=shape.clone().applyMatrix4(row.matrix)
      for(const [key,attr] of Object.entries(part.attributes))a[key].array.set(attr.array,start*attr.itemSize)
      if(l===2)row.far=shape.attributes
      for(let j=start;j<start+part.attributes.position.count;j++){
        a.base.setXYZW(j,row.root.x,row.root.y,row.root.z,row.scale)
        illuminate(row,a,j,shape.attributes,j-start)
        if(l!==2&&form.summerOak&&a.rind.getZ(j)<0&&a.rind.getX(j)>1.94){
          barkPoint.fromBufferAttribute(shape.attributes.position,j-start)
          aspect.fromBufferAttribute(a.normal,j)
          tone.fromBufferAttribute(a.color,j)
          oakAspect(form,barkPoint,aspect,a.rind.getW(j),tone)
          a.color.setXYZ(j,tone.r,tone.g,tone.b)
        }
        if(l!==2&&a.rind.getZ(j)>0){
          // Rotate the directional visibility with the static placement.
          const c=row.cos,s=row.sin,C=c*c,S=s*s
          const x=a.detail.getX(j),X=a.detail.getY(j),z=a.detail.getZ(j),Z=a.detail.getW(j)
          a.detail.setXYZW(j,C*(c>0?x:X)+S*(s>0?z:Z),C*(c>0?X:x)+S*(s>0?Z:z),
            C*(c>0?z:Z)+S*(s>0?X:x),C*(c>0?Z:z)+S*(s>0?x:X))
        }
      }
      row.runs.push(Uint32Array.from(shape.index.array,i=>i+start))
      start+=part.attributes.position.count
    }
    pool?.reserve(g,vertexCount)
    // Let version changes and the active range drive uploads. Dynamic
    // usage would resend the entire reserve on wind-only WebGPU frames.
    g.setIndex(new T.BufferAttribute(indices,1))
    const band=new T.Vector2(l?reach[l-1]:-1,Number.isFinite(upTo)?upTo:1e10)
    const mesh=new T.Mesh(g,material(l===2?far:l===1?middle:map,wind,eye,band))
    // Alpha-to-coverage also writes alpha to covered samples. On clear
    // backgrounds use binary coverage so resolve does not square alpha.
    if(mesh.material.transparentTarget)mesh.onBeforeRender=(renderer,scene)=>{
      mesh.material.transparentTarget.value=!scene.background&&!scene.backgroundNode&&renderer.getClearAlpha()<1
    }
    if(material===classic){
      mesh.customDepthMaterial=fadeShadow(new T.MeshDepthMaterial(),eye,band,wind)
      mesh.customDistanceMaterial=fadeShadow(new T.MeshDistanceMaterial(),eye,band,wind)
    }
    mesh.frustumCulled=false;mesh.visible=false;mesh.castShadow=mesh.receiveShadow=true
    group.add(mesh)
    return {upTo,mesh,band,range:{start:0,count:0}}
  })
  // One quad carries the first frame and one shares the other two.
  // Complementary masks cover the triangle of directions without sorting.
  function face(row,i){
    const dx=eye.x-row.root.x,dz=eye.z-row.root.z,h=row.half*row.tall
    const d=Math.hypot(dx,dz),above=eye.y-row.root.y
    const dy=d?Math.max(0,above-h):(above-h||-h)
    const x=d?dz/d:1,z=d?-dx/d:0,r=Math.hypot(d,dy)
    const side=x*row.sin+z*row.cos,front=x*row.cos-z*row.sin
    const weights=row.weights,g=levels[2].mesh.geometry.attributes
    selectViews(-side*d,Math.abs(dy),front*d,weights)
    const ox=(row.tree%width)*tile,oy=Math.floor(row.tree/width)*tile
    for(let j=0;j<8;j++){
      const k=i*8+j,right=j%4>=2,upper=j%2,view=j>>2
      const w=right?row.half:-row.half,v=upper?h:-h
      const a=weights[view],b=weights[2],f=views[a],other=views[b]
      g.position.setXYZ(k,row.root.x+x*w+z*dy/r*v,row.root.y+h+d/r*v,row.root.z+z*w-x*dy/r*v)
      const u=ox+(right?252:4),t=oy+(upper?252:4)
      g.uv.setXY(k,(u+a%4*256)/stride,(t+(a>>2)*256)/stride)
      g.loose.setX(k,-1-view*2-(1-weights[3]))
      const scale=255/stride
      g.detail.setXYZW(k,(u+b%4*256)/stride,(t+(b>>2)*256)/stride,
        (front*f.x+side*f.z)*f.r*scale,(d*f.h-dy*(front*f.z-side*f.x)*f.r)/r*scale)
      g.rind.setXYZ(k,view?weights[5]/(weights[4]+weights[5]||1):0,(front*other.x+side*other.z)*other.r*scale,
        (d*other.h-dy*(front*other.z-side*other.x)*other.r)/r*scale)
      g.normal.setXYZ(k,w,v,h)
      if(row.nearby.length)illuminate(row,g,k,row.far,j)
    }
    if(row.nearby.length)g.color.needsUpdate=true
    g.position.needsUpdate=g.uv.needsUpdate=g.normal.needsUpdate=g.loose.needsUpdate=true
    g.rind.needsUpdate=g.detail.needsUpdate=true
  }
  const inverse=new T.Matrix4()
  let windX=1,windZ=.4
  const previousEye=new T.Vector3(Infinity,Infinity,Infinity),previousWorld=new T.Matrix4()
  const triangles=shapes.map(level=>level.map(g=>g.index.count/3))
  return {group,triangles,get closeTriangles(){return close?.extra??0},
    update(camera,seconds=0,air){
      const x=air?air.x??0:windX,z=air?air.z??0:windZ
      if(!Number.isFinite(seconds)||!Number.isFinite(x)||!Number.isFinite(z))throw new RangeError('Invalid wind or time')
      windX=x;windZ=z
      group.updateWorldMatrix(true,false)
      inverse.copy(group.matrixWorld).invert()
      // Keep the last world vector. Only the linear part acts on a direction.
      const e=inverse.elements
      wind.set(e[0]*x+e[8]*z,e[1]*x+e[9]*z,e[2]*x+e[10]*z,seconds)
      camera.updateWorldMatrix(true,false);eye.setFromMatrixPosition(camera.matrixWorld);eye.applyMatrix4(inverse)
      const farCut=fixed?reach[1]:farReach(camera,span,texels,
        camera.isOrthographicCamera?orthoSpan*group.matrixWorld.getMaxScaleOnAxis():span)
      if(farCut===levels[1].upTo&&previousEye.equals(eye)&&previousWorld.equals(group.matrixWorld))return 0
      levels[1].upTo=levels[1].band.y=levels[2].band.x=farCut
      previousEye.copy(eye)
      previousWorld.copy(group.matrixWorld)
      let changed=0
      for(let i=0;i<rows.length;i++){
        const row=rows[i],d=row.root.distanceTo(eye)/row.scale,first=row.first,end=row.end
        overlap(row,levels,d<=reach[0]?0:d<=farCut?1:2,d)
        if(row.end===2)face(row,i)
        row.dirty=first!==row.first||end!==row.end
        if(row.dirty)changed++
      }
      const shootsChanged=close?.update(eye,group.matrixWorld)
      if(changed||shootsChanged)for(let l=0;l<(changed?3:1);l++){
        const mesh=levels[l].mesh,g=mesh.geometry
        let n=0
        for(let i=0;i<rows.length;i++){
          const row=rows[i]
          if(row.first>l||row.end<l)continue
          g.index.array.set(row.runs[l],n)
          n+=!l&&close&&row.slots?close.trim(row,g.index.array,n):row.runs[l].length
        }
        if(!l&&close)n=close.write(g.index.array,n)
        if(n){
          const range=levels[l].range
          range.count=n
          g.index.updateRanges[0]=range
          g.index.needsUpdate=true
        }
        g.setDrawRange(0,n);mesh.visible=n>0
      }
      if(shootsChanged){
        changed=0
        for(let i=0;i<rows.length;i++)if(rows[i].dirty)changed++
      }
      return changed
    },
    dispose(){
      group.removeFromParent()
      for(const {mesh} of levels){
        mesh.geometry.dispose();mesh.material.dispose()
        mesh.customDepthMaterial?.dispose();mesh.customDistanceMaterial?.dispose()
      }
      map.userData.baked.dispose();far.userData.baked.dispose()
      map.userData.oakHeight?.dispose()
      if(separateSprays)middle.dispose()
      map.dispose();far.dispose()
    }}
}
