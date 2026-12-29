// Perspective camera, right-handed view space, normal WebGL depth.
// clip = (near, far, P00/2, P11/2), range in metres along a unit ray.
// Returns pixel centre, travel and confidence. Use the fallback for w == 0.
// No camera matrices, colour input, mip chain or scene uniforms required.
export const reflectedRayGLSL=/*glsl*/`
float reflectedDepth(highp sampler2D scene,ivec2 cell,vec2 invClip){
  float z=texelFetch(scene,cell,0).r;
  return invClip.y+(1.-z)*(invClip.x-invClip.y);
}
vec4 reflectedRay(highp sampler2D scene,vec4 clip,vec3 start,vec3 ray,vec2 range,vec2 projectionOffset){
  float end=range.y;
  if(ray.z>0.)end=min(end,(-clip.x-start.z)/ray.z);
  if(ray.z<0.)end=min(end,(-clip.y-start.z)/ray.z);
  vec3 a=start+ray*range.x,b=start+ray*end;
  if(end<=range.x||-a.z<clip.x||-a.z>=clip.y)return vec4(0.);

  // Both 1/Z and travel/Z are affine in projected distance. A depth
  // comparison therefore needs no projection or division inside the walk.
  ivec2 size=textureSize(scene,0);
  vec2 invClip=1./clip.xy;
  float ka=-1./a.z,kb=-1./b.z,dk=kb-ka;
  vec2 p=(.5+projectionOffset+a.xy*ka*clip.zw)*vec2(size);
  vec2 d=(b.xy*kb-a.xy*ka)*clip.zw*vec2(size);
  if(any(lessThan(p,vec2(0.)))||any(greaterThanEqual(p,vec2(size))))return vec4(0.);
  vec2 side=step(vec2(0.),d),signs=side*2.-1.;
  vec2 span=1./max(abs(d),vec2(1e-7)),slope=signs*span;
  vec2 edge=(side*vec2(size)-p)*slope;
  float limit=min(1.,min(edge.x,edge.y));
  ivec2 cell=ivec2(p);
  ivec2 crossings=abs(ivec2(p+d*limit)-cell);
  bool compact=crossings.x+crossings.y<=20;
  vec2 next=(vec2(cell)+side-p)*slope;
  float surface=0.,clearTo=0.,front=0.;
  // At least one depth quantum, including at a distant grazing angle.
  float bias=1.2e-7*invClip.x;
  for(int i=0;i<21;i++){
    if(any(lessThan(cell,ivec2(0)))||any(greaterThanEqual(cell,size)))return vec4(0.);
    float leave=min(limit,min(next.x,next.y));
    float probe=reflectedDepth(scene,cell,invClip);
    float farSide=dk<=0.?leave:max(0.,max(next.x-span.x,next.y-span.y));
    if(probe>invClip.y&&probe+bias>=ka+dk*farSide){surface=probe;break;}
    if(leave>=limit)return vec4(0.);
    clearTo=leave;front=probe;
    if(compact){
      // Traverse both axes on a corner. Thin diagonal slivers count too.
      vec2 advance=step(next,next.yx);
      cell+=ivec2(signs*advance);
      next+=span*advance;
    }else{
      // Only a single depth layer is available. Bound long rays to 17
      // projected probes, then at most five refinements.
      if(i==16)return vec4(0.);
      float s=limit*float(i+1)/16.;
      // We may have just sampled a post above its reflection point.
      // Spend the next probe on its projected depth before stepping past.
      if(i<15&&dk<0.&&probe>=ka+dk*s)s=(probe-ka)/dk;
      cell=clamp(ivec2(p+d*s),ivec2(0),size-1);
      next=(vec2(cell)+side-p)*slope;
    }
  }
  if(surface==0.)return vec4(0.);
  for(int i=0;i<5;i++){
    float enter=max(next.x-span.x,next.y-span.y);
    if(compact||enter<=clearTo+1e-6)break;
    float s=.5*(clearTo+enter);
    // On wide captures a final midpoint can still miss a wall by several
    // pixels. Intersect the local reciprocal-depth slope, then verify the
    // predicted texel. Keep bisection across sky and discontinuities.
    if(i==4&&front>invClip.y){
      float outside=ka+dk*clearTo-front,inside=surface-(ka+dk*enter);
      if(outside>0.&&inside>0.)s=mix(clearTo,enter,outside/(outside+inside));
    }
    ivec2 mid=clamp(ivec2(p+d*s),ivec2(0),size-1);
    vec2 border=(vec2(mid)+side-p)*slope;
    float leave=min(limit,min(border.x,border.y));
    float probe=reflectedDepth(scene,mid,invClip);
    float farSide=dk<=0.?leave:max(0.,max(border.x-span.x,border.y-span.y));
    if(probe>invClip.y&&probe+bias>=ka+dk*farSide){
      cell=mid;next=border;surface=probe;
    }else{clearTo=leave;front=probe;}
  }

  // Validate only inside the actual pixel slab. A foreground depth jump
  // terminates the ray even when another reflection lies behind it.
  float enter=max(0.,max(next.x-span.x,next.y-span.y));
  float leave=min(limit,min(next.x,next.y));
  if(enter>=leave)return vec4(0.);
  float s=abs(dk)>1e-8?clamp((surface-ka)/dk,enter,leave):.5*(enter+leave);
  float z=1./(ka+dk*s);
  float travel=mix(ka*range.x,kb*end,s)*z;
  float gap=abs(z-1./surface),tolerance=.022+.0014*travel+.00045*z;
  return vec4(vec2(cell)+.5,travel,1.-smoothstep(.4*tolerance,tolerance,gap));
}
vec4 reflectedRay(highp sampler2D scene,vec4 clip,vec3 start,vec3 ray,vec2 range){
  return reflectedRay(scene,clip,start,ray,range,vec2(0.));
}
`;
