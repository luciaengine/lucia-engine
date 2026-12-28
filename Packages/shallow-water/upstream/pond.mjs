import {shafts} from './sun.mjs';
import * as T from 'three';
import {Surface,swells} from './waves.js';
import {landscapeViews} from './visibility.mjs';
import {waveGrid} from './wave-grid.mjs';
import {waveLight} from './wave-light.mjs';
import {ground} from './land.mjs';
import {createSpray} from './spray.mjs';

const ballRadius=.245;

export function pond(opaque,ball,key,breeze,device,solver){
  const gpu=solver!=='cpu'&&device?.extensions.has('EXT_color_buffer_float')&&device.capabilities.maxVertexTextures>0;
  const water=new Surface(ground,gpu?(water,k)=>waveGrid(device,water,k,solver==='gpu'):null);
  const layers={
    bed:{value:1},depth:{value:1},reflection:{value:1},fresnel:{value:1},waves:{value:1},
    refraction:{value:1},caustics:{value:1},micro:{value:1},glints:{value:1},foam:{value:1},spray:{value:1},
  };
  const spray=createSpray(water,layers.spray);
  const mirrored=new T.PerspectiveCamera(),reflectionMatrix=new T.Matrix4();
  const colorAndDepth=()=>new T.WebGLRenderTarget(4,4,{type:T.HalfFloatType,depthTexture:new T.DepthTexture(4,4,T.UnsignedIntType)});
  const base=colorAndDepth(),mirror=colorAndDepth(),sceneImage=colorAndDepth();
  const full=new T.OrthographicCamera(-1,1,1,-1,0,1);
  const sheet=new T.Scene(),sprayScene=new T.Scene(),post=new T.Scene();
  sprayScene.add(spray.group);
  const geom=new T.PlaneGeometry(2,2);
  const vertexShader='varying vec2 vUv; void main(){vUv=uv;gl_Position=vec4(position.xy,0.,1.);}';
  const vp=new T.Matrix4(), inv=new T.Matrix4();
  const u={swells:{value:new Float32Array(swells.flat())},canopy:{value:null},pondView:{value:base.texture}, reflectedDepth:{value:mirror.depthTexture}, reflected:{value:mirror.texture}, dep:{value:base.depthTexture},pixel:{value:new T.Vector2()},
    invertVP:{value:inv},mirrorVP:{value:reflectionMatrix},viewProj:{value:vp}, eye:{value:new T.Vector3()},
    center:{value:ball.position},clock:{value:0},
    // Match the opening blue in the water film, in the pond's linear pipeline.
    openingBlue:{value:new T.Color(0x087fae)},
    bedLayer:layers.bed,depthLayer:layers.depth,reflectionLayer:layers.reflection,fresnelLayer:layers.fresnel,
    waveLayer:layers.waves,refractionLayer:layers.refraction,causticLayer:layers.caustics,
    microLayer:layers.micro,glintLayer:layers.glints,foamLayer:layers.foam};
  const sun=new T.Vector3(-4,7,-5).normalize();
  // Half of the bed away from the banks lies deeper than 0.58 m.
  const focus=gpu?waveLight(device,water.field,{cellSize:water.stepSize,toSun:sun,depth:.58}):null;
  const lake=colorAndDepth();
  // Carry the previous pass's depth forward so the actual triangles of the
  // bank, water, ball and drops occlude one another at every grazing angle.
  function backdrop(src){
    const copy=new T.Mesh(geom,new T.ShaderMaterial({vertexShader,
      uniforms:{color:{value:src.texture},depth:{value:src.depthTexture}},
      fragmentShader:'varying vec2 vUv;uniform sampler2D color,depth;void main(){gl_FragColor=texture2D(color,vUv);gl_FragDepth=texture2D(depth,vUv).r;}',
      depthFunc:T.AlwaysDepth,depthWrite:true,depthTest:true
    }));
    copy.frustumCulled=false;copy.renderOrder=-2;
    return copy;
  }
  const grid=new T.PlaneGeometry(water.span,water.span,water.segments,water.segments);
  grid.rotateX(-Math.PI/2);
  if(gpu){
    u.waveField={value:water.field.texture};
    u.waveLight={value:focus.texture};
    u.waveLightSpan={value:focus.span};
    u.waveLightDepth={value:focus.depth};
    u.sunSlant={value:focus.slant};
  }else grid.setAttribute('shape',new T.BufferAttribute(water.shape,4).setUsage(T.DynamicDrawUsage));
  const material=new T.ShaderMaterial({defines:gpu?{GPU_WAVES:1}:{},uniforms:u,vertexShader:waterVertex,fragmentShader:waterShader});
  const ocean=new T.Mesh(grid,material);
  ocean.name='Displaced pond surface';ocean.frustumCulled=false;
  sheet.add(backdrop(base),ocean);
  const beneath=new T.Scene();
  beneath.add(backdrop(lake));
  const out={sunDepth:{value:null},sunMatrix:{value:key.shadow.matrix},worldFromClip:{value:inv},eye:u.eye,sceneMap:{value:sceneImage.texture},depthMap:{value:sceneImage.depthTexture},pixelSize:{value:new T.Vector2()},focal:{value:2},clip:{value:new T.Vector2()},sunPos:{value:new T.Vector3()},blur:{value:1}};
  const sunImage=new T.WebGLRenderTarget(4,4,{type:T.HalfFloatType,depthBuffer:false});
  const lights=new T.Scene();
  const shaftsPass=new T.Mesh(geom,new T.ShaderMaterial({uniforms:out,vertexShader,fragmentShader:shafts,depthWrite:false,depthTest:false}));
  shaftsPass.frustumCulled=false;lights.add(shaftsPass);
  out.sunbeams={value:sunImage.texture};
  out.glintLayer=layers.glints;
  const finish=new T.ShaderMaterial({uniforms:out,vertexShader,fragmentShader:finishShader,depthWrite:false,depthTest:false});
  const grade=new T.Mesh(geom,finish);grade.frustumCulled=false;post.add(grade);
  function resize(w,h){
    sunImage.setSize(Math.ceil(w/2),Math.ceil(h/2));u.pixel.value.set(1/w,1/h);lake.setSize(w,h);base.setSize(w,h);sceneImage.setSize(w,h);
    mirror.setSize(Math.ceil(w*.80),Math.ceil(h*.80));out.pixelSize.value.set(1/w,1/h);
  }
  function reflect(camera){
    mirrored.copy(camera);
    mirrored.position.y*=-1;
    mirrored.up.set(0,1,0).applyQuaternion(camera.quaternion);mirrored.up.y*=-1;
    const f=camera.getWorldDirection(new T.Vector3());f.y*=-1;
    mirrored.lookAt(mirrored.position.clone().add(f));mirrored.updateMatrixWorld();
    reflectionMatrix.multiplyMatrices(mirrored.projectionMatrix,mirrored.matrixWorldInverse);
    // Reflect only geometry above water using an oblique near plane.
    const plane=new T.Plane(new T.Vector3(0,1,0),.014).applyMatrix4(mirrored.matrixWorldInverse);
    const p=new T.Vector4(...plane.normal.toArray(),plane.constant);
    const e=mirrored.projectionMatrix.elements,q=new T.Vector4(Math.sign(p.x)/e[0],Math.sign(p.y)/e[5],-1,(1+e[10])/e[14]);
    p.multiplyScalar(2/p.dot(q));
    e[2]=p.x;e[6]=p.y;e[10]=p.z+1;e[14]=p.w;
  }
  let selectView;
  // Static terrain, bark and rocks have fixed lighting and shadows. Keep a
  // full resolution color/depth pair for each view only after it holds still.
  const scenery=[null,null];
  function drawLandscape(renderer,camera,view,target){
    const moved=selectView(camera,view,renderer.shadowMap.needsUpdate);
    const layers=camera.layers;
    let cached=scenery[view];
    if(moved){
      if(cached)cached.ready=false;
    }else{
      if(!cached){
        const image=colorAndDepth();
        const background=backdrop(image);
        background.layers.set(2);
        opaque.add(background);
        cached=scenery[view]={image,background};
      }
      const {image,background}=cached;
      if(!cached.ready||image.width!==target.width||image.height!==target.height){
        image.setSize(target.width,target.height);
        layers.set(1);
        renderer.setRenderTarget(image);renderer.render(opaque,camera);
        cached.ready=true;
      }
      layers.set(2);
      background.visible=true;
    }
    renderer.setRenderTarget(target);renderer.render(opaque,camera);
    if(!moved){
      cached.background.visible=false;
      layers.set(0);
    }
  }
  // Camera-only redraws can reuse the previous heights, slopes and foam.
  let waterDirty=true;
  function render(renderer,camera,time,aperture=1){
    breeze.value=time;camera.updateMatrixWorld();reflect(camera);
    vp.multiplyMatrices(camera.projectionMatrix,camera.matrixWorldInverse);inv.copy(vp).invert();
    u.eye.value.copy(camera.position);u.clock.value=time;
    out.focal.value=-ball.position.clone().applyMatrix4(camera.matrixWorldInverse).z;
    out.clip.value.set(camera.near,camera.far);
    out.sunPos.value.copy(sun).transformDirection(camera.matrixWorldInverse);out.blur.value=aperture;
    u.canopy.value=opaque.environment;
    if(waterDirty){
      water.pack();
      if(gpu)focus.render();
      else grid.attributes.shape.needsUpdate=true;
      waterDirty=false;
    }
    // Only the ball moves on the CPU. Foliage sway is applied in the shader.
    if(!selectView){
      selectView=landscapeViews(opaque,ball);
      opaque.matrixWorldAutoUpdate=false;
    }
    ball.updateMatrixWorld();
    drawLandscape(renderer,camera,0,base);
    out.sunDepth.value=key.shadow.map.depthTexture;
    drawLandscape(renderer,mirrored,1,mirror);
    const airborne=spray.visible();
    if(airborne){
      spray.background(base.texture,true,opaque.environment);
      renderer.autoClear=false;renderer.render(sprayScene,mirrored);renderer.autoClear=true;
    }
    renderer.setRenderTarget(lake);renderer.render(sheet,camera);
    // Only airborne water needs a clean background to refract.
    const composed=airborne?sceneImage:lake;
    if(airborne){
      renderer.setRenderTarget(sceneImage);renderer.render(beneath,full);
      spray.background(lake.texture,false,opaque.environment);
      renderer.autoClear=false;renderer.render(sprayScene,camera);renderer.autoClear=true;
    }
    out.sceneMap.value=composed.texture;out.depthMap.value=composed.depthTexture;
    if(layers.glints.value>0){
      renderer.setRenderTarget(sunImage);renderer.render(lights,full);
    }
    renderer.setRenderTarget(null);renderer.render(post,full);
  }
  let elapsed=0,impactNumber=0;
  function impact(x,z,p=1,radius=0){
    waterDirty=true; // Foam changes even if the next tick hasn't arrived.
    const a=water.impact(x,z,p,radius,++impactNumber*2.39996);
    spray.impact(a);
  }
  let tiltX=0,tiltZ=0,vertical=-2.94;
  let driftX=0,driftZ=0;
  const contact=.30;
  function step(x,z,dt){
    waterDirty=true;
    elapsed+=dt;
    const vx=(x-ball.position.x)/dt,vz=(z-ball.position.z)/dt;
    driftX+=(vx-driftX)*.19;
    driftZ+=(vz-driftZ)*.19;
    const t=elapsed-contact;
    const entered=t>=-1e-6;
    const sample=(dx,dz)=>water.sample(x+dx,z+dz);
    const dx=sample(.21,0),mx=sample(-.21,0),dz=sample(0,.21),mz=sample(0,-.21);
    const level=.25*(dx+mx+dz+mz);
    let y=ballRadius+4.905*(contact*contact-elapsed*elapsed);
    if(entered){
      if(t<dt-1e-6){
        y=ballRadius;
        impact(x,z,1.06,.19);
      }else{
        const buoyancy=.074+level*Math.min(1,t*3)-ball.position.y;
        vertical+=(buoyancy*144-vertical*5.7)*dt;
        y=ball.position.y+vertical*dt;
      }
      const r=Math.sqrt(Math.max(0,ballRadius**2-(y-level)**2));
      water.moveBody(x,z,r,vx,vz,vertical,t<.175);
      if(t>.12&&r>.06)spray.trail(x,z,r,vx,vz,vertical);
    }
    water.step(dt);
    ball.position.set(x,y,z);
    spray.step(dt,ball.position);
    tiltX+=.10*(.26*Math.tanh(driftZ)-.51*Math.tanh((dz-mz)*2.3)-tiltX);
    tiltZ+=.10*(-.29*Math.tanh(driftX)+.51*Math.tanh((dx-mx)*2.3)-tiltZ);
    ball.rotation.set(.16+tiltX,.43+x*.39,-.28+tiltZ,'ZXY');
  }
  return {step,render,resize,impact,surface:water,layers,get waterDirty(){return waterDirty}};
}
const waterVertex=`
 #ifdef GPU_WAVES
 uniform sampler2D waveField;
 #else
 attribute vec4 shape;
 #endif
 varying vec3 point;
 varying vec3 waveData;
 varying float entrained;
 uniform float clock;
 uniform float waveLayer;
 uniform vec4 swells[${swells.length}];
 void main(){
   vec2 p=position.xz;
   #ifdef GPU_WAVES
   int side=textureSize(waveField,0).x;
   vec4 shape=texelFetch(waveField,ivec2(gl_VertexID%side,gl_VertexID/side),0).rbag;
   #endif
   vec3 wave=shape.xyz;
   for(int i=0;i<${swells.length};i++){
     vec4 a=swells[i];
     float phase=dot(p,a.xy)+clock*a.z;
     wave+=a.w*vec3(sin(phase),a.xy*cos(phase));
   }
   wave*=waveLayer;
   point=vec3(p.x,wave.x,p.y);
   waveData=wave;
   entrained=shape.w;
   gl_Position=projectionMatrix*viewMatrix*vec4(point,1.);
 }`;
const waterShader=`
varying vec3 point,waveData;
varying float entrained;
uniform vec2 pixel;
uniform sampler2D pondView,dep,reflected,reflectedDepth,canopy;
uniform vec3 eye,center;
uniform vec3 openingBlue;
uniform float bedLayer,depthLayer,reflectionLayer,fresnelLayer,waveLayer,refractionLayer,
              causticLayer,microLayer,glintLayer,foamLayer;
#ifdef GPU_WAVES
uniform sampler2D waveLight;
uniform float waveLightSpan,waveLightDepth;
uniform vec2 sunSlant;
#endif

const float ballRadius=${ballRadius};
uniform float clock;
uniform mat4 invertVP,mirrorVP,viewProj;
// Random numbers from "Hash without Sine" by David Hoskins (vendor/HASH-LICENSE.txt).
vec2 hash(vec2 p){
 vec3 q=fract(p.xyx*vec3(.1031,.11369,.13787));q+=dot(q,q.yzx+19.19);
 return fract((q.xx+q.yz)*q.zy);
}
float noise(vec2 p){
 vec2 i=floor(p),s=smoothstep(0.,1.,fract(p));
 return mix(mix(hash(i).x,hash(i+vec2(1,0)).x,s.x),mix(hash(i+vec2(0,1)).x,hash(i+1.).x,s.x),s.y);
}
float caustic(vec2 p){
  vec2 g=floor(p),w=fract(p);float a=8.,b=8.;
  for(int j=-1;j<=1;j++)for(int i=-1;i<=1;i++){
    vec2 cell=vec2(i,j),phase=6.283*hash(g+cell);
    vec2 d=cell+.5+.382*sin(phase+clock*.63)-w;
    float l=dot(d,d);b=min(b,max(a,l));a=min(a,l);
  }
  float h=sqrt(b)-sqrt(a);
  return exp(-24.*h)+.36*exp(-6.*h);
}
vec3 world(vec2 uv,float depth){
  vec4 p=invertVP*vec4(uv*2.-1.,depth*2.-1.,1.);return p.xyz/p.w;
}
vec2 screen(mat4 proj,vec3 p){vec4 q=proj*vec4(p,1.);return q.xy/q.w*.5+.5;}
void main(){
 vec2 uv=gl_FragCoord.xy*pixel;
 vec3 p=point,ray=normalize(p-eye);
 float depth=texture2D(dep,uv).r;
 vec3 end=world(uv,depth);
 vec2 x=p.xz;
 float h=waveData.x,t=clock;
 vec2 grad=waveData.yz;
 float bubbles=clamp(entrained,0.,1.);
 vec2 wind=vec2(noise(x*vec2(4.5,9.1)+t*vec2(.19,-.65)),noise(x*vec2(8.,6.1)-t*vec2(-.34,.5)))-.5;
 vec2 detail=vec2(noise(x*vec2(13.,26.)+.72*t),noise(x*vec2(27.,49.)-.62*t))-.5;
 vec2 slope=grad+.067*wind+.026*detail;
 if(microLayer<1.)slope=mix(grad,slope,microLayer);
 vec2 rough=vec2(noise(x*63.+t*1.28),noise(x*48.-t*1.16))-.5;
 slope+=rough*.39*bubbles*foamLayer;
 // A narrow meniscus bends light at the displaced surface. Broaden it
 // over the pixel footprint at grazing angles, preserving its strength.
 vec3 fromBall=p-center;
 float gap=length(fromBall)-ballRadius;
 const float capillaryWidth=.005;
 float width=capillaryWidth+.5*fwidth(gap);
 float meniscus=(capillaryWidth/width)*exp(-abs(gap)/width)*microLayer;
 slope-=.30*meniscus*fromBall.xz/ballRadius;
 vec3 N=normalize(vec3(-slope.x,1.,-slope.y));
 if(dot(N,ray)>0.)N=normalize(mix(N,-ray,.55));
 float angle=max(0.,-dot(ray,N)),fresnel=.021+.8*pow(1.-angle,4.)*fresnelLayer;
 vec3 reflectedRay=reflect(ray,N);
 vec3 bend=reflectedRay-reflect(ray,vec3(0.,1.,0.));
 float z=length(end-p);
 vec2 calm=screen(mirrorVP,vec3(p.x,0.,p.z));
 vec2 ruv=screen(mirrorVP,vec3(p.x,0.,p.z)+bend*length(p-eye)*.182*waveLayer);
 float border=min(min(ruv.x,ruv.y),min(1.-ruv.x,1.-ruv.y));
 ruv=mix(calm,ruv,.38+.62*smoothstep(.0,.06,border));
 ruv=clamp(mix(calm,ruv,smoothstep(.012,.62,z)),.002,.998);
 if(z<1.15&&texture2D(reflectedDepth,ruv).r>=.99999)ruv=calm;
 vec3 reflection=texture2D(reflected,ruv).rgb;
 // Steep faces reflect objects beyond the camera's view. Sample the same
 // forest panorama that lights the ball when the planar mirror loses coverage.
 float slopeMag=length(grad);
 vec2 envUv=vec2(atan(reflectedRay.z,reflectedRay.x)*.15915494+.5,
                 asin(clamp(reflectedRay.y,-1.,1.))*.31830989+.5);
 vec3 sky=texture2D(canopy,envUv).rgb;
 sky=mix(vec3(.004,.043,.046),min(sky*.54,vec3(2.1)),smoothstep(-.17,.2,reflectedRay.y));
 reflection=mix(reflection,sky,smoothstep(.18,.84,length(slope))*.88*waveLayer);
 vec3 ref=refract(ray,N,.752),baseRef=refract(ray,vec3(0,1,0),.752);
 vec2 coord=screen(viewProj,end+(ref-baseRef)*min(1.4,z)*mix(1.21,.44,smoothstep(.055,.57,length(slope))));
 if(refractionLayer<1.)coord=mix(uv,coord,refractionLayer);
 vec3 bottom=world(coord,texture2D(dep,coord).r);
 if(bottom.y>p.y+.006||any(lessThan(coord,vec2(.001)))||any(greaterThan(coord,vec2(.999)))){coord=uv;bottom=end;}
 vec3 bed=texture2D(pondView,coord).rgb;
 float lengthInWater=min(length(p-bottom),3.);
 vec2 q=bottom.xz+vec2(-.38,-.27)*bottom.y;
 q+=.088*(vec2(noise(3.7*q-.2*t),noise(4.1*q+.11*t))-.5)+.037*sin(q.yx*8.+vec2(.7,-.54)*t)+.012*sin(q.yx*16.-.56*t);
 float shade=smoothstep(.020,.34,dot(bed,vec3(.25,.55,.2)));
 float shore=smoothstep(.0,.42,lengthInWater);
 bed*=mix(vec3(1.),vec3(1.14,1.33,1.32),depthLayer);
 if(causticLayer>0.){
   float light=1.+caustic(q*2.86+vec2(.052,-.067)*t)*(.32+.9*noise(q*2.+.19*t));
   #ifdef GPU_WAVES
   // Splashes and wakes gather that light into rings and leave the bed darker between
   // them, lit by the sky alone. Shallow water has less room to bend the light.
   vec2 entry=bottom.xz+sunSlant*bottom.y;
   light*=mix(1.,texture2D(waveLight,entry/waveLightSpan+.5).r,waveLayer*clamp(-bottom.y/waveLightDepth,0.,1.));
   #endif
   bed*=1.-.8*max(0.,1.-light)*causticLayer;
   bed+=(bed+vec3(.15,.26,.23))*vec3(.88,1.78,1.56)*max(0.,light-1.)*(.32+.68*shade)*shore*causticLayer;
 }
 vec3 absorption=exp(-lengthInWater*vec3(2.96,1.1,.84));
 vec3 haze=mix(vec3(.002,.048,.056),vec3(.006,.137,.146),.45+.46*noise(.68*q));
 vec3 col=bed*absorption+haze*(1.-absorption);
 if(depthLayer<1.)col=mix(bed,col,depthLayer);
 float shadeBall=length(p.xz-center.xz-vec2(.088,.067));
 col*=mix(.39+.61*smoothstep(.089,.383,shadeBall),1.,smoothstep(.13,.69,center.y));
 if(bedLayer<1.)col=mix(openingBlue,col,bedLayer);
 float echo=1.-smoothstep(.185,.272,length(cross(center-p,reflectedRay)));
 echo*=step(.0,dot(center-p,reflectedRay));
 float reflectMix=clamp(fresnel+.082+.25*smoothstep(.11,.68,slopeMag)+.25*pow(1.-angle,1.55)*fresnelLayer+.34*echo,0.,1.);
 col=mix(col,reflection,reflectMix*mix(.57,1.,shore)*reflectionLayer);
 vec3 sun=normalize(vec3(-4.,7.,-5.));
 float spec=max(0.,dot(reflectedRay,sun));
 col*=1.-.48*meniscus;
 float glitter=noise(x*97.+t*.72);
 if(glintLayer>0.){
   vec3 beforeGlints=col;
   col+=vec3(.86,.97,1.)*.34*meniscus*(1.-meniscus)*pow(spec,5.);
   col+=vec3(1.,.88,.59)*(.2*pow(spec,147.)+2.5*pow(spec,1540.));
   col+=vec3(.93,1.,.94)*smoothstep(.025,.41,slopeMag)*pow(spec,58.)*.77;
   col+=vec3(1.09,1.,.78)*smoothstep(1.028,1.14,glitter+.24*min(1.,length(slope))+.104*max(0.,dot(N,sun)))*(.025+pow(spec,31.)*2.6);
   if(glintLayer<1.)col=mix(beforeGlints,col,glintLayer);
 }
 // Short-lived aeration remains where a crest broke or a drop landed.
 float grain=noise(x*62.+.56*t+2.*detail);
 float fleck=noise(x*139.-.28*t+1.6*rough);
 // Only water with trapped air can leave foam behind the moving ball.
 float wake=(1.-smoothstep(.03,.14,gap))*smoothstep(.04,.32,bubbles);
 float steep=smoothstep(.17,.91,slopeMag);
 float crest=steep*smoothstep(.002,.068,h);
 float froth=bubbles*(.38+.36*steep)+.11*crest;
 float islands=smoothstep(.76,1.17,.30*grain+.57*fleck+.37*glitter+detail.x*.26+.15*steep+.16*wake);
 float foam=clamp((froth+.18*wake)*islands,0.,.89);
 if(foamLayer>0.){
   vec3 beforeFoam=col;
   col=mix(col,vec3(.225,.391,.356),min(.2,.091*froth+.03*crest));
   col+=vec3(.025,.063,.055)*crest*max(0.,dot(N,sun));
   col=mix(col,vec3(.87,1.02,1.),foam);
   if(foamLayer<1.)col=mix(beforeFoam,col,foamLayer);
 }
 gl_FragColor=vec4(max(col,vec3(0.)),1.);
}`;
const finishShader=`
varying vec2 vUv;
uniform vec2 pixelSize,clip;
uniform vec3 sunPos;
uniform sampler2D sceneMap,depthMap;
uniform float focal,blur;
uniform sampler2D sunbeams;
uniform float glintLayer;
vec3 airLight(vec2 uv){
 float z=(1.-texture2D(depthMap,uv).r)*100.;
 float w=.004;
 vec3 sum=vec3(0.);
 for(int y=-1;y<=1;y++)for(int x=-1;x<=1;x++){
    vec4 s=texture2D(sunbeams,uv+vec2(float(x),float(y))*pixelSize*2.5);
    float k=1.-smoothstep(.025,.24,abs(s.w-z));
    sum+=s.rgb*k;
    w+=k;
 }
 return sum/w;
}
float distAt(vec2 uv){return clip.x*clip.y/(clip.y-texture2D(depthMap,uv).r*(clip.y-clip.x));}
void main(){
 vec2 uv=vUv;
 vec3 center=texture2D(sceneMap,uv).rgb;
 float z=distAt(uv);
 float radius=blur*min(6.4,4.4*abs(1.-focal/max(.24,z)))*.0012;
 vec3 col=center;vec3 glow=vec3(0.); float weights=1.;
 vec2 k=vec2(1.,0.);
 for(int j=0;j<14;j++){
   k=mat2(-.73737,.67549,-.67549,-.73737)*k;
   float len=sqrt((float(j)+.5)/14.);
   vec2 off=k*len*vec2(pixelSize.x/pixelSize.y,1.);
   vec2 loc=uv+off*max(.565*pixelSize.y,radius);
   vec3 q=texture2D(sceneMap,loc).rgb;
   float w=smoothstep(.2,.78,distAt(loc)/max(.01,z));
   col+=q*w;weights+=w;
   vec3 bloom=texture2D(sceneMap,uv+off*.014).rgb;
   glow+=max(vec3(0.),min(bloom,vec3(8.))-.89);
 }
 col=col/weights+glow*.007;
 if(glintLayer>0.)col+=airLight(uv)*glintLayer;
 col+=vec3(.00073,.0015,.0017)*clamp(z/4.,0.,1.);
 col*=1.026-.58*dot(uv-.5,uv-.5);
 col=mix(vec3(dot(col,vec3(.22,.7,.08))),col,1.05);
 col=max(vec3(.001),col*vec3(1.02,1.,.965));
 gl_FragColor=vec4(col,1.);
 #include <tonemapping_fragment>
 #include <colorspace_fragment>
}`;
