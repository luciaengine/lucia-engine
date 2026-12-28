import * as T from 'three';

// The sunlight that simulated waves focus on the bed, as a grid with the same cells as
// the water. Each value is a brightness, and 1 is the light under flat water.
//
// This is the two-pass method from "Fast Real-time Caustics from Height Fields" by
// Cem Yuksel and John Keyser (2009). Every cell of the bed adds up the light it gets from
// a 7 × 7 patch of water. The first pass adds along x and keeps seven sums, one for each
// row the light can land on. The second pass collects those sums along z.
export function waveLight(renderer,field,{cellSize,toSun,depth}){
  const side=field.width;
  const target=(format,options)=>new T.WebGLRenderTarget(side,side,{format,type:T.HalfFloatType,depthBuffer:false,...options});
  const sums=target(T.RGBAFormat,{count:2,minFilter:T.NearestFilter,magFilter:T.NearestFilter});
  const light=target(T.RedFormat);
  const sunRay=toSun.clone().negate();
  // Metres that light moves sideways for each metre it sinks below flat water.
  const across=Math.hypot(sunRay.x,sunRay.z)/1.333;
  const slant=new T.Vector2(sunRay.x,sunRay.z).setLength(across/Math.sqrt(1-across*across));
  const camera=new T.Camera(),quad=new T.PlaneGeometry(2,2);
  function pass(name,fragmentShader,uniforms){
    const mesh=new T.Mesh(quad,new T.ShaderMaterial({
      glslVersion:T.GLSL3,uniforms,fragmentShader,
      vertexShader:'void main(){gl_Position=vec4(position.xy,0.,1.);}',
      depthTest:false,depthWrite:false,toneMapped:false
    }));
    mesh.name=name;
    mesh.frustumCulled=false;
    return mesh;
  }
  const alongX=pass('Wave light along x',addAlongX,{field:{value:field.texture},sunRay:{value:sunRay},
    slant:{value:slant},depth:{value:depth},cellSize:{value:cellSize}});
  const alongZ=pass('Wave light along z',addAlongZ,{behind:{value:sums.textures[0]},ahead:{value:sums.textures[1]}});
  function render(){
    const previous=renderer.getRenderTarget();
    renderer.setRenderTarget(sums);
    renderer.render(alongX,camera);
    renderer.setRenderTarget(light);
    renderer.render(alongZ,camera);
    renderer.setRenderTarget(previous);
  }
  return {texture:light.texture,span:side*cellSize,slant,depth,render};
}

// A cell's light lands as a square of the same size, so it is shared by the cells it
// overlaps. The grid's edge lies under the bank, where cells beyond it don't matter.
const addAlongX=`
uniform sampler2D field;
uniform vec3 sunRay;
uniform vec2 slant;
uniform float depth,cellSize;
layout(location=0) out vec4 behind;
layout(location=1) out vec4 ahead;
// How many cells a wave pushes its light aside, compared with flat water.
vec2 aside(ivec2 cell){
  vec4 wave=texelFetch(field,cell,0);
  vec3 ray=refract(sunRay,normalize(vec3(-wave.b,1.,-wave.a)),1./1.333);
  return (ray.xz/-ray.y-slant)*(depth+wave.r)/cellSize;
}
void main(){
  behind=vec4(0.);
  ahead=vec4(0.);
  for(int i=-3;i<=3;i++){
    vec2 moved=aside(ivec2(gl_FragCoord.xy)+ivec2(i,0));
    float overlap=max(0.,1.-abs(float(i)+moved.x));
    behind+=overlap*max(vec4(0.),1.-abs(vec4(-3.,-2.,-1.,0.)-moved.y));
    ahead.rgb+=overlap*max(vec3(0.),1.-abs(vec3(1.,2.,3.)-moved.y));
  }
}`;

const addAlongZ=`
uniform sampler2D behind,ahead;
out vec4 light;
vec4 row(sampler2D sums,int z){return texelFetch(sums,ivec2(gl_FragCoord.xy)+ivec2(0,z),0);}
void main(){
  light=vec4(row(behind,3).r+row(behind,2).g+row(behind,1).b+row(behind,0).a
            +row(ahead,-1).r+row(ahead,-2).g+row(ahead,-3).b,0.,0.,1.);
}`;
