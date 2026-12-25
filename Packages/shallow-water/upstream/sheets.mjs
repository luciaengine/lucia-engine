import * as T from 'three';

// Each column follows a portion of the expanding rim. Rows leave the pool
// in order, so the leading edge can fall outside, or behind, its own base.
const around=192, rows=17, stride=9, maxSheets=6;
const points=around*rows;
const tau=2*Math.PI;
const gravity=9.81;
const index=(row,col)=>row*around+(col+around)%around;

function castSheet(hit){
  const {entry,p,phase,bow}=hit;
  const cols=[];
  const strength=Math.sqrt(p);
  const duration=strength*(entry?.16:.131);
  for(let i=0;i<around;i++){
    const angle=tau*i/around+phase;
    const b=angle+.11*Math.cos(4*angle+phase);
    const arc=.44*Math.sin(3*b+phase)+.27*Math.cos(5*b-phase)+.18*Math.sin(8*b-3*phase);
    const finger=.52*Math.cos(12*angle-phase)+.33*Math.sin(19*angle+phase)+.24*Math.cos(31*angle+2*phase);
    const lift=strength*(entry?2.16:1.99)*(1.055+.33*arc+.136*finger);
    const side=.18*Math.cos(6*b-phase)+.052*Math.sin(18*angle+phase);
    const spread=(entry?1.68:1.56)+.32*Math.cos(4*b-2*phase)+.26*arc+.091*finger;
    const start=.004+.009*(1-arc);
    const c={nx:Math.cos(angle),nz:Math.sin(angle),lift,side,spread,start,
      end:start+duration*(.93+.14*arc),offset:.018*arc+.007*finger,arc,finger};
    if(bow){
      // The flanks of a fast-moving ball shed two smaller fans. Scale
      // their height continuously to zero behind the moving waterline.
      const front=c.nx*bow.nx+c.nz*bow.nz;
      const lobe=Math.max(0,1-((front-.54)/.5)**2);
      c.lift*=lobe*.91;
      c.spread*=.79;
      c.active=lobe>.03;
    }else c.active=true;
    cols.push(c);
  }
  // Thin spots in material space stay attached to the moving liquid.
  const strengthAt=new Float32Array(points);
  for(let j=0;j<rows;j++)for(let i=0;i<around;i++){
    const t=tau*i/around+phase,u=j/(rows-1),c=cols[i];
    const spots=.41*Math.sin(11*t+u*11+phase)+.33*Math.sin(17*t-u*14-phase)
      +.28*Math.cos(t*24+u*9)+.15*Math.cos(38*t-u*23-phase);
    if(c.active)strengthAt[index(j,i)]=strength*(.145+.021*c.arc+.017*c.finger+.053*spots+.045*u+(entry?.017:0));
  }
  return {hit,age:0,cols,strengthAt,edge:new Float32Array(points).fill(1),
    // Position at release, velocity and state of each material point.
    origin:new Float32Array(points*6),born:new Uint8Array(points)};
}

export function createSheets(water,detach,opacity){
  const live=[];
  const geometry=new T.BufferGeometry();
  const buffer=new T.InterleavedBuffer(new Float32Array(points*maxSheets*stride),stride).setUsage(T.StreamDrawUsage);
  const data=buffer.array;
  // The mesh connectivity never needs a GPU readback. Clip each tear
  // with its interpolated margin and stream only the moving vertices.
  const perSheet=around*(rows-1)*6;
  const indices=new Uint16Array(maxSheets*perSheet);
  let cursor=0;
  for(let n=0;n<maxSheets;n++)for(let j=0;j<rows-1;j++)for(let i=0;i<around;i++){
    const a=n*points+index(j,i),b=n*points+index(j,i+1);
    indices[cursor++]=a;indices[cursor++]=b;indices[cursor++]=a+around;
    indices[cursor++]=a+around;indices[cursor++]=b;indices[cursor++]=b+around;
  }
  geometry.setAttribute('position',new T.InterleavedBufferAttribute(buffer,3,0));
  geometry.setAttribute('normal',new T.InterleavedBufferAttribute(buffer,3,3));
  geometry.setAttribute('film',new T.InterleavedBufferAttribute(buffer,3,6));
  geometry.setIndex(new T.BufferAttribute(indices,1));
  const mesh=new T.Mesh(geometry,filmMaterial(opacity));
  mesh.name='Breaking water';mesh.frustumCulled=false;mesh.visible=false;
  function impact(hit){
    if(live.length===maxSheets)live.shift();
    live.push(castSheet(hit));
  }
  function position(s,offset,dt){
    const {cols,age,hit,origin,born}=s;
    const vx=hit.bow?.vx??0,vz=hit.bow?.vz??0;
    for(let i=0;i<around;i++){
      const c=cols[i],{nx,nz}=c;
      const d=hit.radius+age*hit.speed+c.offset;
      const x=hit.x+d*nx+vx*age,z=hit.z+d*nz+vz*age;
      const y=water.sample(x,z);
      const lastHeight=c.height??y;
      c.height=y;
      for(let j=0;j<rows;j++){
        const k=index(j,i),v=(offset+k)*stride,o=k*6,u=j/(rows-1);
        const a=age-c.start-u*(c.end-c.start);
        if(a<=0||j===rows-1||!c.active){
          data[v]=x;data[v+1]=y-.012;data[v+2]=z;
          continue;
        }
        if(!born[k]){
          born[k]=1;
          // Roll the leading lip out and down. The patch just inside it
          // reaches the apex first, so the free surface can double back.
          const roll=Math.exp(-u*9);
          const spread=c.spread*(1-.28*Math.sin(Math.PI*u))+.255*roll+
            .077*Math.sin(11*u+hit.phase+3*c.arc)+.051*Math.sin(15*u+2*c.finger);
          const side=c.side*(1.0-.9*u)+.075*Math.sin(12*u+6*c.arc);
          origin[o]=x-(nx*hit.speed+vx)*a;
          origin[o+1]=y+(lastHeight-y)*a/dt-.004;
          origin[o+2]=z-(nz*hit.speed+vz)*a;
          origin[o+3]=nx*spread-nz*side+vx*.76;
          origin[o+4]=c.lift*(1-.65*u-.155*roll)+.085*Math.sin(8*u+c.arc*3)+.036*Math.cos(19*u+4*c.finger);
          origin[o+5]=nz*spread+nx*side+vz*.76;
        }
        data[v]=origin[o]+a*origin[o+3];
        data[v+1]=origin[o+1]+a*(origin[o+4]-gravity*a*.5);
        data[v+2]=origin[o+2]+a*origin[o+5];
      }
    }
  }

  function strain(s,offset,dt){
    let remains=false;
    const {hit,cols,age,strengthAt,edge,origin,born}=s;
    for(let j=0;j<rows;j++)for(let i=0;i<around;i++){
      const k=index(j,i),v=stride*(offset+k),c=cols[i],u=j/(rows-1);
      // Tangents across the rim and down the curtain determine the current
      // local surface area. An expanding patch thins and ruptures sooner.
      const l=stride*(offset+index(j,i-1)),r=stride*(offset+index(j,i+1));
      const top=j===0?v:v-stride*around,base=j===rows-1?v:v+stride*around;
      const ax=data[r]-data[l],ay=data[r+1]-data[l+1],az=data[r+2]-data[l+2];
      const bx=data[base]-data[top],by=data[base+1]-data[top+1],bz=data[base+2]-data[top+2];
      const nx=ay*bz-az*by,ny=az*bx-ax*bz,nz=ax*by-ay*bx;
      const area=Math.sqrt(nx*nx+ny*ny+nz*nz);
      const inv=1/Math.max(.0000001,area);
      data[v+3]=nx*inv;data[v+4]=ny*inv;data[v+5]=nz*inv;
      const stretch=Math.min(4,area/(.000065+.002*hit.radius));
      const left=strengthAt[k]-age-.008*stretch;
      const old=edge[k];
      const margin=edge[k]=Math.min(left,old-dt*.58);
      const release=age-c.start-u*(c.end-c.start);
      data[v+6]=Math.min(margin/.024,release/.022+.25);
      if(margin>0)remains=true;
      data[v+7]=u;data[v+8]=stretch;
      const beading=j===1&&i%3===0&&release>=.031&&release<.031+dt&&margin>0;
      if((beading||old>0&&margin<=0)&&born[k]&&release>.005){
        const o=k*6;
        detach(data[v],data[v+1],data[v+2],origin[o+3],origin[o+4]-gravity*release,origin[o+5],stretch,j===0||beading,dt,beading);
      }
    }
    return remains;
  }
  function step(dt){
    if(!live.length&&!mesh.visible)return;
    let n=0;
    for(const s of live){
      s.age+=dt;
      if(s.age>.36||s.hit.expired)continue;
      const offset=n*points;
      position(s,offset,dt);
      if(strain(s,offset,dt))live[n++]=s;
    }
    live.length=n;
    mesh.visible=n>0;
    geometry.setDrawRange(0,n*perSheet);
    if(n){
      buffer.clearUpdateRanges();buffer.addUpdateRange(0,n*points*stride);buffer.needsUpdate=true;
    }
  }
  function background(image,reflection,env){
    const u=mesh.material.uniforms;
    u.back.value=image;u.mirrored.value=reflection;u.canopy.value=env;
  }
  return {mesh,impact,step,background};
}

// The two sides share one draw. Sample the already rendered pond through the
// film, and the same forest lighting as the lake for reflected directions.
function filmMaterial(opacity){
  return new T.ShaderMaterial({
    uniforms:{back:{value:null},canopy:{value:null},mirrored:{value:false},opacity},
    side:T.DoubleSide,transparent:true,forceSinglePass:true,depthWrite:true,
    vertexShader:`
      attribute vec3 film;
      varying vec3 worldPoint,n,materialData;
      varying vec4 projected;
      void main(){
        worldPoint=position;n=normal;materialData=film;
        projected=projectionMatrix*viewMatrix*vec4(position,1.);
        gl_Position=projected;
      }`,
    fragmentShader:`
      varying vec3 worldPoint,n,materialData;
      varying vec4 projected;
      uniform sampler2D back,canopy;
      uniform bool mirrored;
      uniform float opacity;
      void main(){
        float edge=min(materialData.x,materialData.y*12.);
        float width=max(.015,fwidth(edge));
        float rim=1.-smoothstep(.025,.30+width*1.08,edge);
        vec3 eye=normalize(cameraPosition-worldPoint);
        vec3 normal=n/max(.002,length(n));
        if(dot(normal,eye)<0.)normal=-normal;
        // Surface tension rounds the wet edge of a tear. Tilt toward the
        // local gradient in screen space to catch the thin bright line.
        vec2 g=vec2(dFdx(edge),dFdy(edge));
        vec3 bevel=vec3(g/max(.0001,length(g)),0.)*mat3(viewMatrix);
        if(edge<=0.)discard;
        vec3 p=worldPoint;
        vec3 wrinkle=sin(p.yzx*126.+p.zxy*37.)+.53*sin(p.zxy*214.-p.xyz*67.);
        normal=normalize(normal+.166*wrinkle-1.33*rim*bevel);
        float f=clamp(abs(dot(normal,eye)),0.,1.);
        vec3 ray=reflect(-eye,normal);
        vec2 sampleAt=vec2(atan(ray.z,ray.x)*.15915494+.5,asin(clamp(ray.y,-1.,1.))*.31830989+.5);
        vec3 light=min(vec3(3.4),texture2D(canopy,sampleAt).rgb*.63);
        light=mix(vec3(.007,.047,.044),light,smoothstep(-.62,.12,ray.y));
        float bend=(.038+.052*rim+.019*(1.-f))/(1.+.27*materialData.z);
        vec2 uv=.5+.5*projected.xy/projected.w;
        vec2 offset=(mat3(viewMatrix)*normal).xy*bend;
        vec3 through=texture2D(back,clamp(uv-offset,vec2(.002),vec2(.998))).rgb;
        if(mirrored)through=vec3(.017,.08,.074);
        float sky=smoothstep(-.17,.92,ray.y);
        light+=vec3(.37,.51,.58)*sky*sky;
        float fresnel=.09+.73*pow(1.-f,2.9);
        vec3 color=mix(through*vec3(.93,1.,1.)+vec3(.002,.008,.009),light,fresnel+.15*rim);
        float sun=max(0.,dot(ray,normalize(vec3(-4.,7.,-5.))));
        color+=vec3(1.,.9,.72)*(.44*pow(sun,41.)+4.5*pow(sun,420.));
        // Backlight through the folds, plus a narrow glint on the rolled lip.
        float facing=abs(dot(normal,normalize(vec3(-4.,7.,-5.))));
        color+=vec3(.46,.69,.71)*(.024+.13*facing*facing)*(.34+.66*sky);
        color+=vec3(.75,.94,1.)*(.42*pow(sky,5.)+(.092+.58*sky)*rim*rim);
        gl_FragColor=vec4(color,mix(.58,.93,min(1.,fresnel+rim))*smoothstep(0.,width*.48,edge)*opacity);
      }`
  });
}
