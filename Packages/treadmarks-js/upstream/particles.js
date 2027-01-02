import * as T from 'three';
import {particlePool} from './particle-pool.js';
export {materialKinds} from './particle-pool.js';

export function createGroundEffects(parent,options={}){
  return particlePool(parent,options,points);
}

function points(capacity){
  const geometry = new T.BufferGeometry();
  const attribute = (size) => new T.BufferAttribute(new Float32Array(capacity * size), size)
    .setUsage(T.DynamicDrawUsage);
  const positions = attribute(3), marks = attribute(4), velocities = attribute(3);
  geometry.setAttribute('position', positions);
  geometry.setAttribute('mark', marks);
  geometry.setAttribute('sprayVelocity', velocities);
  geometry.setDrawRange(0, 0);
  const material = new T.PointsMaterial({transparent: true, depthWrite: false, size: 1});
  material.onBeforeCompile = shader => {
    shader.vertexShader = shader.vertexShader
      .replace('#include <common>', '#include <common>\nattribute vec4 mark; attribute vec3 sprayVelocity; varying vec4 vMark; varying vec2 vFlow;')
      .replace('gl_PointSize = size;', 'vMark = mark; vFlow = (modelViewMatrix * vec4(sprayVelocity,0.)).xy; gl_PointSize = size * mark.x * (mark.z>=4. && isPerspectiveMatrix(projectionMatrix)?projectionMatrix[1][1]:1.);');
    shader.fragmentShader = shader.fragmentShader
      .replace('#include <common>', '#include <common>\nvarying vec4 vMark; varying vec2 vFlow;')
      .replace('#include <color_fragment>', `#include <color_fragment>
        vec2 p = gl_PointCoord * 2. - 1.;
        float shade = fract(vMark.w);
        if(vMark.z>6.5){
          vec2 vel=vec2(vFlow.x,-vFlow.y);
          vec2 dir=length(vel)>.01?normalize(vel):vec2(0.,1.);
          vec2 q=vec2(dot(p,vec2(dir.y,-dir.x))*(1.22+.23*length(vel)),dot(p,dir));
          float d=dot(q,q);
          float hi=(1.-smoothstep(.0,.061,dot(q-vec2(.23,-.33),q-vec2(.23,-.33))))*(.18+.82*shade);
          diffuseColor.rgb=mix(vec3(.067,.034,.016),vec3(.205,.12,.064),shade)*(.81-.26*q.y)+vec3(.32,.36,.41)*hi;
          diffuseColor.a*=1.-smoothstep(.42,.91,d);
        }else if(vMark.z>5.5){
          float r=dot(p,p);
          diffuseColor.rgb=mix(vec3(.24,.14,.065),vec3(.86,.64,.34),shade);
          if(vMark.x>.052){
            diffuseColor.rgb=mix(vec3(.29,.156,.064),vec3(.99,.74,.43),.5+.45*shade-.17*p.y);
            diffuseColor.a*=.29*pow(1.-smoothstep(.01,.97,r),2.);
          }else diffuseColor.a*=1.-smoothstep(.17,.95,r);
        }else if(vMark.z>4.5){
          float c=cos(vMark.w),s=sin(vMark.w);
          vec2 q=mat2(c,s,-s,c)*p;
          q.y*=1.+shade*.57;
          float d=max(abs(q.x+.19*q.y),max(abs(.47*q.x+q.y),abs(q.y-.61*q.x)*.91));
          d+=.09*sin(8.*q.x+5.*shade)*cos(q.y*7.);
          float facet=step(.02,q.x+.3*q.y);
          diffuseColor.rgb=mix(vec3(.12,.225,.4),vec3(.95,.97,1.),clamp(.27-.41*p.y+.28*facet+.16*shade,0.,1.));
          diffuseColor.a*=1.-smoothstep(.41,.84,d);
        }else if(vMark.z>3.5){
          vec2 shell=p+.083*vec2(cos(6.*p.y+vMark.w),sin(6.*p.x+vMark.w));
          float opacity=1.-smoothstep(.067,1.,dot(shell,shell));
          bool cloud=vMark.x>.082;
          diffuseColor.a*=cloud?opacity*opacity*.49:opacity;
          float sky=clamp(.24+.54*shade-.33*p.y,0.,1.);
          diffuseColor.rgb=mix(vec3(.14,.25,.44),vec3(.97,.99,1.),sky);
        }else if(vMark.z>1.5){
          if(vMark.z>2.5){
            // Short exposure along the projected ballistic velocity. A drop
            // catches sky and ground on opposite faces. Keep the centre
            // translucent and the bright glint much smaller than the drop.
            vec2 velocity=vec2(vFlow.x,-vFlow.y);
            float speed=length(velocity);
            vec2 along=speed>.012?velocity/speed:vec2(0.,1.);
            vec2 across=vec2(along.y,-along.x);
            vec2 q=vec2(dot(p,across)*(1.12+.40*min(speed,3.)),dot(p,along));
            q.x*=1.+q.y*.17;
            float radius=dot(q,q);
            float sparkle=smoothstep(.04,.31,shade);
            vec2 high=q-vec2(.17,-.37);
            float spec=(1.-smoothstep(.007,.106,dot(high,high)))*sparkle;
            float rim=smoothstep(.29,.83,radius);
            float sky=smoothstep(-.52,.46,p.y+.13*(shade-.5));
            vec3 tint=mix(vec3(.051,.045,.033),vec3(.23,.30,.39),sky);
            diffuseColor.rgb=tint*(.64+.5*shade)+vec3(.71,.81,.93)*(.158*rim+spec*.81);
            diffuseColor.a*= (1.-smoothstep(.48,1.,radius)) * (.43+.3*rim+.25*spec);
          }else{
            p.x+=p.y*(shade-.5)*.49;
            p.x*=1.04;
            float outline=dot(p,p)+.11*sin(p.y*8.+vMark.w);
            diffuseColor.a*=1.-smoothstep(.42,1.,outline);
            diffuseColor.rgb=mix(vec3(.042,.023,.011),vec3(.24,.153,.083),shade)*(.81-.26*p.y);
          }
        }else if (vMark.z > .5) {
          float c = cos(vMark.w), s = sin(vMark.w);
          vec2 leaf = mat2(c, -s, s, c) * p;
          float width = (1. - leaf.x*leaf.x) * (.22 + .24*abs(cos(vMark.w*1.72)));
          width*=.94+.08*cos(17.*leaf.x)+.05*cos(38.*leaf.x+.3);
          float edge = min(1. - abs(leaf.x), width - abs(leaf.y));
          diffuseColor.a *= smoothstep(-.035, .045, edge);
          diffuseColor.rgb = mix(vec3(.39,.115,.025), vec3(.78,.38,.09), .5+.5*sin(vMark.w*.35));
          diffuseColor.rgb *= .69 + .25*smoothstep(-.05,.05,leaf.y)
             +.19*(1.-smoothstep(.0,.043,abs(leaf.y)))+.11*s;
        } else {
          p.x += .14*sin(p.y*4. + vMark.w);
          p.y = p.y*1.21 + .11*cos(p.x*5. + vMark.w);
          float r = dot(p,p);
          diffuseColor.a *= (1.-smoothstep(0.,1.,r))*(.103+.042*sin(p.x*12.+p.y*7.+vMark.w));
          diffuseColor.rgb = mix(vec3(.167,.095,.044), vec3(.431,.297,.171), shade);
        }
        diffuseColor.a *= vMark.y;
        if (diffuseColor.a < .007) discard;`);
  };
  material.customProgramCacheKey=()=> 'ground-effect-particles-5';
  const cloud = new T.Points(geometry, material);
  function draw(count){
    geometry.setDrawRange(0, count);
    if(count)positions.needsUpdate = marks.needsUpdate = velocities.needsUpdate = true;
  }
  return {cloud,positions,marks,velocities,draw};
}
