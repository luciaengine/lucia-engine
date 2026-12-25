import * as T from 'three';
import {createSheets} from './sheets.mjs';

const capacity=1900;
const gravity=9.81;
const tau=2*Math.PI;
const clamp=(v,a,b)=>Math.max(a,Math.min(b,v));

export function createSpray(water,opacity){
  const group=new T.Group();
  const flight=makeDrops(opacity);
  const sheets=createSheets(water,detach,opacity);
  group.add(sheets.mesh,flight);
  flight.renderOrder=1;
  const transform=new T.Object3D(),direction=new T.Vector3(),vertical=new T.Vector3(0,1,0);
  const drops=[],requests=[];
  let seed=20293,trailCount=0,nextBow=0;
  const random=()=>((seed=(Math.imul(seed,1664525)+1013904223)>>>0)/4294967296);
  const signed=()=>2*random()-1;

  function launch(x,z,vx,vy,vz,r,light,age,y=water.sample(x,z)+r*.48){
    if(drops.length===capacity)return;
    drops.push({x,y,z,vx,vy,vz,r,light,age});
  }
  function detach(x,y,z,vx,vy,vz,stretch,lip,dt,beading){
    if(drops.length===capacity||random()>(lip?.76:.079)||y<water.sample(x,z)+.006)return;
    const r=(.0047+.0045*random())/(1+stretch*.113);
    if(beading)vy+=.09+.56*random();
    // Fragments inherit the torn patch's actual position and velocity.
    launch(x,z,vx+.17*signed(),vy+.24*signed(),vz+.17*signed(),r,.7+.3*random(),-dt,y);
    if(random()<.61)launch(x,z,vx+.36*signed(),vy+.57*signed(),vz+.36*signed(),r*.48,.83,-dt,y);
  }
  function impact(a){
    sheets.impact(a);
    // Fast fine spray escapes before the thicker film starts to rupture.
    const count=Math.ceil((a.entry?21:14)*a.p);
    for(let i=0;i<count;i++){
      const theta=tau*(i+.43*signed())/count+a.phase;
      requests.push({a,time:.022+.048*random(),theta,lift:1.84+random(),spread:1.24+.73*random(),count:7,center:false});
    }
    if(!a.entry)for(let i=0;i<5;i++){
      requests.push({a,time:.135+.033*random(),theta:tau*random(),lift:1.21+.69*random(),
        spread:.23+.48*random(),count:7,center:true});
    }
  }
  function shed(q){
    const {a,theta}=q;
    const nx=Math.cos(theta),nz=Math.sin(theta);
    // Search along the ray for the moving high point. Adjacent fragments
    // inherit the same direction, then separate under drag and gravity.
    const target=q.center?0:a.radius+a.speed*a.age;
    let level=-Infinity,r=0;
    for(let j=-4;j<=4;j++){
      const d=Math.max(0,target+j*.013);
      const h=water.sample(a.x+d*nx,a.z+d*nz);
      if(h>level){level=h;r=d}
    }
    if(level<.002)return;
    const energy=Math.sqrt(a.p)*clamp(.76+level*4.6,.72,1.38);
    const outward=q.spread*energy;
    for(let j=0;j<q.count;j++){
      const mist=!q.center||j>3;
      const side=(mist?.028:.013)*signed();
      const radius=mist?.0014+.0022*random():.00245+.0037*random();
      const tangent=(mist?.48:.135)*signed();
      const speed=outward+(mist?.62:.21)*signed();
      const vy=clamp(q.lift*energy+(mist?.93:.38)*signed(),.33,2.8);
      const ox=r+.018*signed();
      launch(a.x+ox*nx-side*nz,a.z+ox*nz+side*nx,
        speed*nx-tangent*nz,vy,speed*nz+tangent*nx,radius*Math.sqrt(a.p),
        .67+.33*random(),-.015*random());
    }
  }
  function trail(x,z,r,vx,vz,vy){
    const speed=Math.hypot(vx,vz);
    const drive=Math.min(2.65,Math.max(0,speed-.38)+Math.abs(vy)*.39);
    if(drive<.025)return;
    trailCount+=(8+drive*95)/60;
    const heading=Math.atan2(vz,vx);
    if(speed>1.28&&water.time>=nextBow){
      nextBow=water.time+.105;
      sheets.impact({x,z,radius:r+.007,speed:.26,p:.14*speed,phase:heading+random()*tau,
        bow:{nx:vx/speed,nz:vz/speed,vx,vz}});
    }
    while(trailCount>=1){
      trailCount--;
      const angle=heading+Math.sign(signed())*(.66+.72*random());
      const nx=Math.cos(angle),nz=Math.sin(angle);
      const kick=.17+drive*(.16+random()*.32);
      launch(x+nx*(r+.012),z+nz*(r+.012),vx*.62+nx*kick,
        .12+random()*(.24+.52*drive),vz*.62+nz*kick,.0018+.0048*random(),.83,0);
    }
  }
  function step(dt,ball){
    sheets.step(dt);
    let delayed=0;
    for(const q of requests){
      if(q.a.expired)continue;
      if(q.a.age>=q.time)shed(q);
      else requests[delayed++]=q;
    }
    requests.length=delayed;
    let live=0;
    for(const d of drops){
      d.age+=dt;
      const interval=Math.min(dt,d.age);
      const damping=Math.exp(-.00185*interval/d.r);
      const oldY=d.y;
      d.x+=interval*d.vx;d.z+=interval*d.vz;
      d.y+=interval*(d.vy-.5*gravity*interval);
      d.vx*=damping;d.vz*=damping;d.vy=(d.vy-interval*gravity)*damping;
      if((d.x-ball.x)**2+(d.y-ball.y)**2+(d.z-ball.z)**2<.245**2)continue;
      const h=water.sample(d.x,d.z);
      if((d.y<h&&d.age>.024)||d.age>1.4){
        if(d.r>.0039&&d.vy<-.2&&oldY>=h-.016){
          const force=clamp((d.r/.009)**2*(-d.vy)*.28,.047,.52);
          water.push(d.x,d.z,.028+d.r*3.9,-force,force*.82);
        }
        continue;
      }
      drops[live]=d;
      transform.position.set(d.x,d.y,d.z);
      direction.set(d.vx,d.vy,d.vz);
      const speed=direction.length();
      // A fresh ligament contracts to a nearly round drop on the upward arc.
      const stretch=1+.15*speed+1.48*Math.exp(-32*d.age)+.08*Math.sin(64*d.age+d.light*56);
      const width=d.r/Math.sqrt(stretch);
      transform.scale.set(width,d.r*stretch,width);
      transform.quaternion.setFromUnitVectors(vertical,direction.normalize());transform.updateMatrix();
      flight.setMatrixAt(live,transform.matrix);
      flight.geometry.attributes.lustre.setX(live,d.light);
      live++;
    }
    drops.length=live;flight.count=live;
    if(live){
      flight.instanceMatrix.needsUpdate=true;
      flight.geometry.attributes.lustre.needsUpdate=true;
    }
  }
  function background(image,reflection,env){
    sheets.background(image,reflection,env);
    flight.material.uniforms.back.value=image;
    flight.material.uniforms.mirrored.value=reflection;
  }
  return {group,impact,trail,step,background,visible:()=>opacity.value>0&&(flight.count>0||sheets.mesh.visible)};
}

function makeDrops(opacity){
  const geometry=new T.SphereGeometry(1,9,7);
  const p=geometry.attributes.position;
  for(let i=0;i<p.count;i++){
    const y=p.getY(i),taper=1+.15*y-.08*y*y;
    p.setXYZ(i,taper*p.getX(i),y,taper*p.getZ(i));
  }
  geometry.computeVertexNormals();
  geometry.setAttribute('lustre',new T.InstancedBufferAttribute(new Float32Array(capacity),1).setUsage(T.DynamicDrawUsage));
  const mat=new T.ShaderMaterial({
    uniforms:{back:{value:null},mirrored:{value:false},opacity},
    depthTest:true,depthWrite:true,transparent:true,
    vertexShader:`
    attribute float lustre;
    varying vec3 worldPoint,n;
    varying float shine;
    varying vec4 projected;
    void main(){
      mat3 basis=mat3(instanceMatrix);
      vec3 invScale=1./vec3(dot(basis[0],basis[0]),dot(basis[1],basis[1]),dot(basis[2],basis[2]));
      n=normalize(basis*(normal*invScale));
      worldPoint=(instanceMatrix*vec4(position,1.)).xyz;
      projected=projectionMatrix*viewMatrix*vec4(worldPoint,1.);
      gl_Position=projected;shine=lustre;
    }`,
    fragmentShader:`
    uniform sampler2D back;
    uniform bool mirrored;
    uniform float opacity;
    varying vec4 projected;
    varying vec3 worldPoint,n;
    varying float shine;
    void main(){
      vec3 eye=normalize(cameraPosition-worldPoint),normal=normalize(n);
      float facing=clamp(dot(eye,normal),0.,1.);
      vec3 bounce=reflect(-eye,normal);
      vec3 sun=normalize(vec3(-4.,7.,-5.));
      vec3 rim=vec3(.026,.102,.089);
      float sky=smoothstep(.06,.76,bounce.y);
      vec3 reflectance=mix(rim,vec3(.43,.62,.75),sky);
      vec2 uv=.5+.5*projected.xy/projected.w;
      vec2 bend=(mat3(viewMatrix)*normal).xy;
      vec3 behind=texture2D(back,clamp(uv-bend*.021,.002,.998)).rgb;
      vec3 liquid=mirrored?rim:mix(behind,vec3(.008,.05,.047),.24);
      vec3 inside=refract(-eye,normal,.751);
      vec3 farSide=normal-2.*dot(inside,normal)*inside;
      vec3 leaving=refract(inside,-farSide,1.331);
      float transmitted=smoothstep(.2,.82,leaving.y);
      float fresnel=.035+.9*pow(1.-facing,4.);
      float spot=pow(max(0.,dot(bounce,sun)),91.);
      float glint=pow(max(0.,dot(leaving,sun)),20.);
      vec3 color=mix(liquid*.88+vec3(.12,.24,.28)*transmitted,reflectance,fresnel);
      color+=vec3(1.,.94,.81)*(6.4*spot+1.04*glint);
      color+=vec3(.88,1.,1.14)*(.47*pow(sky,8.)+.22*pow(max(0.,normal.y),11.));
      gl_FragColor=vec4(color,clamp(shine*(.73+.23*sky+.35*glint+.72*spot),.0,.96)*opacity);
    }`
  });
  const mesh=new T.InstancedMesh(geometry,mat,capacity);
  mesh.frustumCulled=false;mesh.count=0;
  mesh.instanceMatrix.setUsage(T.DynamicDrawUsage);
  return mesh;
}
