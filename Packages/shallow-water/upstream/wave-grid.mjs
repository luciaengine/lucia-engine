import * as T from 'three';

// All solver textures are linear, nearest-sampled arrays of grid cells.
// Coordinates use the same row-major order as the mesh and the contact model.
export function waveGrid(renderer,water,k,direct){
  const side=water.segments+1;
  function texture(data){
    const t=new T.DataTexture(data,side,side,T.RedFormat,T.FloatType);
    t.needsUpdate=true;
    return t;
  }
  // CPU impulses affect small patches. Upload their union with the previous
  // patch so cells that have just gone quiet also reach the GPU as zeros.
  function changes(data,permanent=false){
    const source=texture(data),map=texture(data);
    renderer.initTexture(map);
    const dirty=new T.Box2(),previous=new T.Box2(),upload=new T.Box2();
    function include(x,z,endX,endZ){
      if(x>=endX||z>=endZ)return;
      dirty.min.x=Math.min(dirty.min.x,x);dirty.min.y=Math.min(dirty.min.y,z);
      dirty.max.x=Math.max(dirty.max.x,endX);dirty.max.y=Math.max(dirty.max.y,endZ);
    }
    function send(){
      upload.copy(previous).union(dirty);
      if(upload.isEmpty())return;
      renderer.copyTextureToTexture(source,map,upload,upload.min);
      if(!permanent){
        previous.copy(dirty);
        dirty.makeEmpty();
      }
    }
    return {map,include,send};
  }
  function target(format=T.RGFormat){
    return new T.WebGLRenderTarget(side,side,{
      format,type:T.FloatType,depthBuffer:false,minFilter:T.NearestFilter,magFilter:T.NearestFilter
    });
  }
  const first=target(),state=target(direct?T.RGBAFormat:T.RGFormat),field=target(T.RGBAFormat);
  const camera=new T.OrthographicCamera(-1,1,1,-1,0,1);
  const quad=new T.PlaneGeometry(2,2);
  const kicks=changes(water.kicks),damping=texture(water.retention);
  const crest=changes(water.height),foam=changes(water.foam,true);
  const uniforms={source:{value:state.texture},retention:{value:damping},kicks:{value:kicks.map},
    applyForces:{value:true},k:{value:k},crest:{value:crest.map},foam:{value:foam.map},
    diameter:{value:2*water.stepSize}};
  function pass(name,fragmentShader){
    const scene=new T.Scene();
    const material=new T.ShaderMaterial({
      vertexShader:'void main(){gl_Position=vec4(position.xy,0.,1.);}',
      fragmentShader,uniforms,depthTest:false,depthWrite:false,toneMapped:false
    });
    const mesh=new T.Mesh(quad,material);
    mesh.name=name;
    mesh.frustumCulled=false;
    scene.add(mesh);
    return scene;
  }
  const solver=pass('Wave propagation',propagate);
  const shape=pass('Wave gradients',gradients);
  const gl=renderer.getContext();
  let crestChanged=false;
  function advance(){
    crestChanged=true;
    const previous=renderer.getRenderTarget();
    kicks.send();
    uniforms.applyForces.value=true;
    uniforms.source.value=state.texture;
    renderer.setRenderTarget(first);
    renderer.render(solver,camera);
    uniforms.applyForces.value=false;
    uniforms.source.value=first.texture;
    renderer.setRenderTarget(state);
    renderer.render(solver,camera);
    // GPU-only propagation needs an up-to-date height at every possible
    // point of contact before the CPU can evaluate sheets and droplets.
    if(direct)renderer.readRenderTargetPixels(state,0,0,side,side,water.shape);
    renderer.setRenderTarget(previous);
  }
  function pack(){
    const previous=renderer.getRenderTarget();
    uniforms.source.value=state.texture;
    // A new impact between ticks changes foam alone. Sending an unchanged
    // crest twice would forget which pixels to clear on the next tick.
    if(crestChanged){
      crest.send();
      crestChanged=false;
    }
    foam.send();
    renderer.setRenderTarget(field);
    renderer.render(shape,camera);
    renderer.setRenderTarget(previous);
  }
  // Zero initial height and zero velocity, including the fixed outer boundary.
  const previous=renderer.getRenderTarget();
  renderer.setRenderTarget(state);
  gl.clearBufferfv(gl.COLOR,0,new Float32Array(4));
  renderer.setRenderTarget(previous);
  function force(x,z,endX,endZ,air){
    kicks.include(x,z,endX,endZ);
    if(air)foam.include(x,z,endX,endZ);
  }
  function lip(x,z,endX,endZ){
    crest.include(x,z,endX,endZ);
    foam.include(x,z,endX,endZ);
  }
  return {field,advance,pack,force,lip,direct};
}

const propagate=`
uniform sampler2D source,retention,kicks;
uniform bool applyForces;
uniform float k;
float heightAt(ivec2 p){return texelFetch(source,p,0).r;}
void main(){
  ivec2 p=ivec2(gl_FragCoord.xy),last=textureSize(source,0)-1;
  if(p.x==0||p.y==0||p.x==last.x||p.y==last.y){gl_FragColor=vec4(0.);return;}
  vec2 pair=texelFetch(source,p,0).rg;
  if(applyForces)pair.y+=texelFetch(kicks,p,0).r;
  float sides=heightAt(p+ivec2(-1,0))+heightAt(p+ivec2(1,0))
             +heightAt(p+ivec2(0,-1))+heightAt(p+ivec2(0,1));
  float diagonal=heightAt(p+ivec2(-1,-1))+heightAt(p+ivec2(1,-1))
                +heightAt(p+ivec2(-1,1))+heightAt(p+ivec2(1,1));
  float laplace=(4.*sides+diagonal-20.*pair.x)/6.;
  float next=pair.x+texelFetch(retention,p,0).r*((pair.x-pair.y)+k*laplace);
  gl_FragColor=vec4(next,pair.x,0.,0.);
}`;

// Height limiting is visual only. Keep the raw time slices intact for the
// next tick. Add the collapsing splash lip before taking spatial derivatives.
const gradients=`
uniform sampler2D source,crest,foam;
uniform float diameter;
float heightAt(ivec2 p){
  float v=texelFetch(source,p,0).r;
  return v/(1.+abs(v)*2.8)+texelFetch(crest,p,0).r;
}
void main(){
  ivec2 p=ivec2(gl_FragCoord.xy),last=textureSize(source,0)-1;
  if(p.x==0||p.y==0||p.x==last.x||p.y==last.y){gl_FragColor=vec4(0.);return;}
  float dx=heightAt(p+ivec2(1,0))-heightAt(p-ivec2(1,0));
  float dz=heightAt(p+ivec2(0,1))-heightAt(p-ivec2(0,1));
  gl_FragColor=vec4(heightAt(p),texelFetch(foam,p,0).r,dx/diameter,dz/diameter);
}`;
