import {
  BufferGeometry, DynamicDrawUsage, Float32BufferAttribute, Vector4
} from 'three'
import { clamp, mix, periodic, random, smooth } from './math.js'

// The surface follows the bend. Its transverse coordinate is a fraction
// of the changing width, so a moving plate cannot slide through a bank.
// Two lips stretch the material along the stream, opening hot tears.
// Integrating the inverse speed along z gives a drift-free travel frame.
// A second, slower skin sticks to the wall. Neither velocity stretches
// texture coordinates in proportion to the total running time.
const path=z=>.92*Math.sin(z*.59)+.39*Math.cos(z*.91)-.074*z
const width=z=>1.51+.301*Math.cos(z*.96)+.126*Math.sin(z*1.72)
const high=z=>smooth(-3.78,-1.81,z)
const low=z=>smooth(.31,2.14,z)
const transit=z=>z+.17*Math.sin(z*.96)-.10*Math.cos(z*1.72)-.46*high(z)-.492*low(z)

// A broken bank is a single height field. Each jointed shelf is the
// intersection of an inclined cap and steep cut faces. Take the upper
// envelope with the bank so pieces can never float above the bed.
function levees(seed){
  const rand=random(seed^17816),cells=new Map()
  for(const sign of [-1,1]){
    for(let z=-42;z<42;z+=.51+rand()*.93){
      const size=.27+.71*rand(),run=.79+rand()
      const bedX=path(z)+sign*(width(z)+.34+rand()*.51)
      for(let j=0;j<6;j++){
        const s=j===0?size:size*(.115+rand()*.581)
        const x=bedX+(j===0?0:(rand()-.5)*size*2.39)
        const w=z+(j===0?0:(rand()-.5)*run*size*2.176)
        const angle=.36*sign+Math.sin(z*.7)*.4+(rand()-.5)*1.32
        const reach=s*(run+.38)
        const plate={x,z:w,c:Math.cos(angle)/s,r:Math.sin(angle)/s,run,
          h:s*(.414+rand()*.481),lean:sign*(.104+rand()*.39),tip:rand()*.392-.199}
        for(let i=Math.floor(w-reach);i<=Math.floor(w+reach);i++){
          if(!cells.has(i))cells.set(i,[])
          cells.get(i).push(plate)
        }
      }
    }
  }
  return (x,z,base,noise)=>{
    const row=cells.get(Math.floor(z))
    if(!row)return base
    let value=base
    for(let i=0;i<row.length;i++){
      const a=row[i],u=x-a.x,v=z-a.z
      const dx=u*a.c-v*a.r,dz=(u*a.r+v*a.c)/a.run
      const edge=Math.min(.91-Math.abs(dx),1-Math.abs(dz),1.149-Math.abs(.874*dx-dz))
      if(edge<-.025)continue
      const level=a.h*Math.min(3.49*edge,.857+dx*a.lean+dz*a.tip)+noise*.092
      value=Math.max(value,level)
    }
    return value
  }
}

export function createChannel({seed,scale,quality}){
  const [nx,nz]=({preview:[94,148],balanced:[180,244],high:[256,344]})[quality]
  const count=(nx+1)*(nz+1),stride=nx+1
  const rest=new Float32Array(count*3),band=new Float32Array(count*4)
  const indices=[],rows=[]
  const edge=new Float32Array(count)
  const lateral=i=>(2*i/nx-1)*2.061
  const bank=levees(seed)
  const drag=Float32Array.from({length:stride},(_,i)=>smooth(.48,.91,Math.abs(lateral(i))))
  const noise=periodic(256,seed+641)
  const grain=periodic(128,seed+701)
  function bed(x,z,out){
    const dx=x-path(z),across=dx/width(z),radius=Math.abs(dx)
    const a=noise(.43*x,.36*z),b=noise(.96*x+5,z*1.32),c=noise(x*3.94,z*3.47+18)
    const rim=width(z)-radius+.42*(a-.5)+.284*(b-.5)+.123*(c-.5)
    const stream=clamp(rim*.957+.143,-1.52,1.27)
    const shelf=smooth(.13,-.237,rim)
    const flank=smooth(2.84,10.66,radius)*(1.23+3.33*a+.93*b)
    // Raised, broken levees with a spill face toward the channel.
    const rib=1-Math.abs(2*b-1)
    // Slabs of accreted clinker break the edge of each levee. Intersect
    // sloped faces and bevel their crest. All remain part of the bed.
    const fault=noise(.8*x+.27*z,z*1.013)*.34
    const cut=Math.abs(noise(x*1.576+fault,1.14*z-.34*x)-.49)
    const plate=Math.min(.91,2.4*cut,1.18-1.48*Math.abs(c-.45),.734+fault*1.15)
    const scab=smooth(-.04,.61,plate)*(.039+.339*noise(1.33*x,z*2.15+.37))
    const ledge=shelf*(.017+.143*a+.098*rib+.159*c+scab*.986)
    const scree=smooth(.05,1.39,-rim)*(.017+.503*a+.173*noise(x*5,z*6)+.258*b+.224*c+.125*rib)
    const descent=.714-.074*z+.619*(1-high(z)-low(z))
    const lip=smooth(-3.52,-2.62,z)*(1-smooth(-2.61,-1.68,z))+
      smooth(.44,1.31,z)*(1-smooth(1.34,2.34,z))
    const crown=smooth(-.04,.927,stream)*(.096+.045*a-.066*lip)
    const rock=stream<.121?bank(x,z,ledge+scree,c-.44):0
    out.y=descent+flank+mix(ledge+scree,rock,smooth(.121,-.117,stream))+crown+.041*(b-.46)
    out.stream=stream
    out.cross=dx
    out.v=across
    out.s=transit(z)
    out.rapid=lip
    return out
  }
  // Evaluate new cross sections as they enter the channel. The ring
  // is a bounded cache, never a repeated loop. A seek regenerates only
  // the addressed rows. Interpolate both velocities before folding.
  const rate=quality==='preview'?12:quality==='balanced'?18:23
  const center=[],side=[]
  function section(key,slow){
    const cache=slow?side:center
    const row=cache[key&2047]??=new Float32Array(2*stride)
    if(row.key===key)return row
    row.key=key
    const s=key/rate
    for(let i=0;i<stride;i++){
      const v=lateral(i),x=v*3.351
      if(slow){
        const c=grain(x*3.81+.266,s*3.158)
        const shoulder=grain(x+.495,s*1.274-.738*v)
        row[i]=.614*shoulder+.386*c+.097
        row[i+stride]=c
      }else{
        const lean=.165*Math.sin(s*1.43+v*1.27)
        const a=grain(x+lean,s*1.371+v*v*.536)
        const b=grain(x*2.24-.544*a,s*3.151+.592*a)
        row[i]=.693*a+.307*b
        row[i+stride]=b
      }
    }
    return row
  }
  const sample={}
  for(let j=0;j<=nz;j++){
    const q=j/nz*2-1
    const z=8.91*q+7.82*q**3+25*q**9
    let first=nx,last=0
    for(let i=0;i<=nx;i++){
      const u=i/nx*2-1
      const reach=Math.max(0,Math.abs(u)-.615)/.385
      const x=path(z)+width(z)*lateral(i)+Math.sign(u)*reach*reach*(2.41+reach**8*26)
      bed(x,z,sample)
      const k=j*stride+i
      rest[3*k]=x*scale;rest[3*k+1]=sample.y*scale;rest[3*k+2]=z*scale
      band[4*k]=sample.stream;band[4*k+1]=sample.v
      if(sample.stream>0){
        first=Math.min(first,i);last=i
        edge[k]=smooth(.002,.49,sample.stream)*scale
      }
      if(i<nx&&j<nz)indices.push(k,k+stride,k+1,k+1,k+stride,k+stride+1)
    }
    if(j&&j<nz)rows.push({offset:j*stride,first,last,s:sample.s,lip:sample.rapid})
  }
  const geometry=new BufferGeometry()
  const position=new Float32BufferAttribute(rest,3)
  geometry.setAttribute('position',position)
  geometry.setIndex(indices)
  geometry.computeVertexNormals()
  const normals=geometry.attributes.normal
  for(let k=0;k<count;k++){
    const up=Math.max(.083,normals.getY(k))
    band[4*k+2]=normals.getX(k)/up
    band[4*k+3]=normals.getZ(k)/up
  }
  geometry.deleteAttribute('normal')
  const skin=new Float32BufferAttribute(new Float32Array(count),1)
  // Evaluate the skyline from the hot centre of each cross section.
  // A low shelf in the lee of a ridge only receives indirect light.
  for(let j=0;j<=nz;j++)for(const side of [-1,1]){
    const center=j*stride+nx/2
    let horizon=-2
    for(let i=1;i<=nx/2;i++){
      const k=center+side*i
      if(band[k*4]>.0)continue
      const slope=(rest[k*3+1]-rest[center*3+1]-.116*scale)/Math.abs(rest[k*3]-rest[center*3])
      skin.setX(k,-smooth(-.412,.041,slope-horizon))
      horizon=Math.max(horizon,slope)
    }
  }
  const data=new Float32BufferAttribute(band,4)
  geometry.setAttribute('lavaBand',data)
  geometry.setAttribute('lavaSkin',skin)
  for(const a of [position,data,skin])a.setUsage(DynamicDrawUsage)
  geometry.computeBoundingSphere()
  let last=-1
  function move(t){
    if(last===t)return
    last=t
    const p=position.array
    for(let j=0;j<rows.length;j++){
      const {offset,first,last,s,lip}=rows[j]
      const main=s-1.837*t
      const qa=main*rate,qb=(s-.723*t)*rate
      const iA=Math.floor(qa),iB=Math.floor(qb)
      const a=section(iA,false),b=section(iA+1,false)
      const c=section(iB,true),d=section(iB+1,true)
      const fa=qa-iA,fb=qb-iB
      for(let i=first;i<=last;i++){
        const k=offset+i,v=lateral(i),m=i+stride
        const pack=mix(mix(a[i],b[i],fa),mix(c[i],d[i],fb),drag[i])
        const breakup=mix(mix(a[m],b[m],fa),mix(c[m],d[m],fb),drag[i])
        const cap=smooth(.318,.67,pack-.047*lip)
        const crest=.019*Math.sin(main*3.88+v*2.97+.594*pack)+.035*(breakup-.5)
        const fold=cap*(.036+.089*breakup+.059*cap*cap)
        const toe=lip?.036*lip*(.581+.419*Math.cos(main*5.2+v*3.351)):0
        p[k*3+1]=rest[k*3+1]+edge[k]*(fold+crest+toe)
        skin.array[k]=cap
      }
    }
    // Centred differences follow the curving grid. Correct for the x
    // displacement between rows before computing longitudinal slope.
    for(let j=0;j<rows.length;j++){
      const {offset,first,last}=rows[j]
      for(let i=first;i<=last;i++){
        const k=offset+i,m=3*k,l=m-stride*3,r=m+stride*3
        const dx=(p[m+4]-p[m-2])/(p[m+3]-p[m-3])
        const dz=(p[r+1]-p[l+1]-dx*(p[r]-p[l]))/(p[r+2]-p[l+2])
        data.setZ(k,-dx);data.setW(k,-dz)
      }
    }
    position.needsUpdate=data.needsUpdate=skin.needsUpdate=true
  }
  // Locate the actual rendered triangle. Columns fan in a bend. Their
  // interpolated edges locate x, then the diagonal selects the half.
  function sampleAt(x,z,t,out){
    move(t)
    bed(x/scale,z/scale,out)
    out.cross*=scale
    out.y*=scale
    out.cap=0
    return sampleBed(x,z,out,nx,nz,position,data,skin)
  }
  return {geometry,move,sampleAt,path,jets:new Vector4()}
}

// Read the actual triangle, including at a warped bank. The same
// interpolation places splashes and host contacts on both surfaces.
export function sampleBed(x,z,out,nx,nz,position,data,skin){
  const stride=nx+1
  const p=position.array
  if(z<p[2]||z>p[p.length-1])return out
  let l=0,r=nz
  while(r-l>1){
    const j=(l+r)>>1
    if(p[3*j*stride+2]<=z)l=j
    else r=j
  }
  const a=3*l*stride,b=3*r*stride
  const f=(z-p[a+2])/(p[b+2]-p[a+2])
  if(x<mix(p[a],p[b],f)||x>mix(p[a+3*nx],p[b+3*nx],f))return out
  let left=0,right=nx
  while(right-left>1){
    const i=(right+left)>>1
    if(mix(p[a+i*3],p[b+i*3],f)<=x)left=i
    else right=i
  }
  const base=l*stride+left,k=base*3
  const diagonal=mix(p[k+3],p[k+stride*3],f)
  const row=x<=diagonal?k:k+stride*3
  const w=clamp(1-f+(x-diagonal)/(p[row+3]-p[row]))
  const corner=x<=diagonal?base:base+stride+1
  const h=x<=diagonal?1-f-w:w+f-1
  const u=1-w-(x<=diagonal?h:0),v=w-(x<=diagonal?0:h)
  out.y=p[corner*3+1]*h+p[(base+stride)*3+1]*u+p[k+4]*v
  if(skin)out.cap=Math.max(0,skin.getX(corner)*h+skin.getX(base+stride)*u+skin.getX(base+1)*v)
  out.stream=data.getX(corner)*h+data.getX(base+stride)*u+data.getX(base+1)*v
  return out
}

// The hot bed, floating skin and bank are parts of one opaque surface.
// localPos.w is the plate thickness used by the geometry. The two
// longitudinal samples move with the midstream and marginal velocities.
export const channelShader=`
  vec3 p=localPos.xyz;
  float thick=max(.0,localPos.w);
  float sky=mix(max(.0,-localPos.w),.81,smoothstep(-.24,.017,detail.x));
  float stream=detail.x;
  float v=detail.y;
  float flow=fyLava.x;
  float heat=fyLava.y;
  float liquid=fyLava.z;
  float crust=fyLava.w;
  float salt=fySite.x;
  float scale=fySite.y;
  float debug=fySite.w;
  vec3 world=p/scale;
  vec3 vx=dFdx(world);
  vec3 vy=dFdy(world);
  float footprint=max(.0001,max(length(vx),length(vy)));
  float sharp=1.0-smoothstep(.002,.021,footprint);
  float bands=1.0-smoothstep(.014,.071,footprint);
  float z=world.z;
  float transit=z+.17*sin(z*.96)-.10*cos(z*1.72)-.46*smoothstep(-3.78,-1.81,z)-.492*smoothstep(.31,2.14,z);
  float chute=smoothstep(-3.52,-2.62,z)*(1.0-smoothstep(-2.61,-1.68,z))+smoothstep(.44,1.31,z)*(1.0-smoothstep(1.34,2.34,z));
  float along=transit-1.837*flow;
  float lag=transit-.723*flow;
  float drag=smoothstep(.48,.91,abs(v));
  vec3 center=vec3(.317*v,.155*along,salt);
  vec3 margin=vec3(v*.412,lag*.184,salt+2.67);
  vec4 a=fieldAt(center,0.0)-vec4(.5);
  vec4 b=fieldAt(margin,0.0)-vec4(.5);
  vec4 curl=mix(a,b,drag);
  vec3 warp=curl.xzy*vec3(.094,.166,.094);
  vec4 plates=fieldAt(center*2.52+warp,.0)-vec4(.5);
  vec4 clinker=fieldAt(margin*2.87+warp,.0)-vec4(.5);
  vec4 folds=mix(plates,clinker,drag);
  vec3 frame=vec3(v*2.83,along*.817,salt);
  vec3 wall=vec3(v*2.84,lag*.843,salt);
  vec4 ridge=mix(fieldAt(frame+folds.xyz*.48,.0),fieldAt(wall+folds.xyz*.51,.0),drag)-vec4(.5);
  vec4 grit=mix(fieldAt(frame*4.29+ridge.xyz*.46,.0),fieldAt(wall*4.26+ridge.zxy*.67,.0),drag)-vec4(.5);
  // A stiff lobe buckles into compressed ropes. The stretched mantle
  // is thinnest at a drop, in the slip lane and at a plate's leading rim.
  float bend=.597*v*v+.514*curl.x+.136*folds.b+.025*ridge.w*bands;
  float crease=mix(sin((along+bend)*30.43),sin((lag+bend)*34.87),drag);
  float rope=pow(max(.0,.5+.5*crease),2.0)*bands*(.72-.421*chute)*smoothstep(-.285,.176,folds.z+ridge.g);
  float split=abs(mix(plates.r,clinker.r,drag)+curl.g*.41+ridge.x*.136);
  float shear=1.0-smoothstep(.017,.117,split);
  float bank=smoothstep(.53,1.017,abs(v));
  float slip=1.0-smoothstep(.016,.145,abs(abs(v+.168*curl.z)-.707));
  float torn=abs(curl.b*.629+folds.x*.517+.24*ridge.b*bands+.071*grit.y*sharp);
  float vein=(1.0-smoothstep(.003,.026+footprint*.171,torn))*bands;
  float thread=1.0-smoothstep(.0,.035,abs(ridge.b+.39*folds.w+.274*grit.x));
  float wet=smoothstep(-.046,.237,stream+.052*clinker.a+.047*ridge.g);
  float freshFold=smoothstep(.04,.331,.894*folds.b+.68*curl.g+.362*ridge.x);
  float furrow=abs(.745*ridge.g-.33*ridge.w+.144*grit.g-.36*folds.b);
  float skinChip=smoothstep(.01,.17,furrow)*(.44+.56*freshFold);
  float temp=.056+thick*.476+curl.r*.248+folds.g*.337+.202*ridge.r*bands+.104*grit.g*sharp+.091*bank+.073*rope+.198*skinChip;
  float rim=1.0-smoothstep(.0,.139,abs(temp-.34));
  float openSkin=smoothstep(.14,.686,temp);
  float ragged=vein*(.73+.27*thread)+thread*.178*sharp;
  float weakness=.039*chute+.149*slip+.104*rim*ragged+.069*shear;
  float riverGlass=smoothstep(-.046,.204,.628*curl.a+.645*folds.a+.531*ridge.w*bands+.201*grit.b*sharp);
  float creaseHeat=1.0-smoothstep(.004,.069+.214*footprint,abs(curl.a*.73+folds.a*.575+.147*ridge.r));
  float cap=temp-weakness+crust*.273+(1.0-liquid)*.175+.121*riverGlass;
  float breach=1.0-smoothstep(.073,.428,cap);
  float under=clamp(.19+.967*(1.0-openSkin)+.139*ridge.b,.146,1.0);
  float crack=(.465*ragged+.124*shear+.34*creaseHeat)*smoothstep(.25,.637,temp);
  float fresh=clamp(.776*breach+.887*crack+(.186*shear+.191*creaseHeat)*under,.0,1.0);
  // A broken, opaque film rides on the exposed melt. Parallel tears
  // open at each shoulder, then close as the velocities converge.
  float skinEdge=abs(.214*grit.y+.482*ridge.y+.783*folds.r-.172*curl.b);
  float peel=smoothstep(.011,.09,skinEdge)*smoothstep(.0,.251,.49*curl.z+.858*ridge.x+.629*folds.a+grit.z*.283);
  float flake=smoothstep(.031,.153,grit.x*.49+folds.z*.376+.856*ridge.y+curl.g*.531-.059);
  float foil=clamp(.948*peel+.477*flake,.0,1.0)*bands*(.85-.24*chute);
  float m=clamp((.057+fresh*.912+slip*.218+rim*.084)*(1.0-.565*foil)+.107*creaseHeat*under,.0,1.0);
  float energy=wet*m*smoothstep(.09,.753,heat)*(1.0-.235*crust);
  float skinCut=.854+.628*ridge.z*bands+.491*grit.r*sharp-.443*rope;
  float radiance=energy*(.816+.184*skinCut);
  float hot=clamp(.379+.039*chute+.124*slip-.297*temp+.523*curl.z+.499*folds.b+.416*ridge.y*bands+.223*grit.r*sharp+.182*shear-.113*rope-.148*skinChip-.227*foil+.176*fresh+.198*creaseHeat,.0,1.0);
  vec3 mantle=mix(vec3(1.134,.009,.0015),vec3(3.16,.192,.007),smoothstep(.087,.635,hot));
  mantle=mix(mantle,vec3(7.13,1.893,.122),pow(smoothstep(.441,.984,hot),1.71));
  mantle=mantle*vec3(1.0,smoothstep(.36,.976,heat)*(.27+.73*energy),liquid);
  vec3 emit=mantle*radiance*radiance*(.814+.186*fresh);
  // Fixed, glassy basalt on the ledges. The relief on the mobile skin
  // uses different coordinates so surface fragments follow their raft.
  vec3 rockPos=world*vec3(.147,.179,.146)+vec3(1.4,salt,.19);
  vec4 cliff=fieldAt(rockPos,.0)-vec4(.5);
  vec4 scoria=fieldAt(rockPos*3.79+cliff.xyz*.16,.0)-vec4(.5);
  vec4 chip=fieldAt(rockPos*13.364+scoria.xyz*.24,.0)-vec4(.5);
  vec4 ash=fieldAt(rockPos*48.22+scoria.xzy*.38,.0)-vec4(.5);
  float breaks=abs(cliff.y+.48*scoria.x+.189*chip.z*bands+.039*ash.x*sharp);
  float block=smoothstep(.017,.194,breaks);
  float cinder=cliff.w*.037+scoria.z*.043+chip.y*.009*bands+ash.z*.0025*sharp+block*.019;
  float skin=(.027*curl.g+.058*folds.g+.013*ridge.r*bands+.009*rope-.002*vein)*(.482+.654*openSkin);
  float elevation=mix(cinder,skin,wet);
  float dx=dFdx(elevation);
  float dy=dFdy(elevation);
  vec3 normal=normalize(vec3(detail.z,1.0,detail.w));
  vec3 bx=cross(vy,normal);
  vec3 by=cross(normal,vx);
  float det=dot(vx,bx);
  vec3 gradient=(bx*dx+by*dy)*(sign(det)/max(abs(det),.00000000001));
  // Crinkled basalt flashes along the flow. Carry the finer tilt with
  // its plate instead of taking screen derivatives of broken seams.
  vec3 tilt=vec3(1.184*ridge.y+.748*grit.y*sharp,.0,1.046*ridge.w+.695*grit.w*sharp);
  vec3 n=normalize(normal-gradient*mix(.527+.203*sharp,.174+.21*sharp,wet)+tilt*wet*bands);
  vec3 eye=normalize(fyEye.xyz-p*fyEye.w);
  vec3 sun=normalize(vec3(-.69,.314,-.548));
  float diffuse=max(.0,dot(n,sun));
  float glint=pow(max(.0,dot(n,normalize(sun+eye))),16.0)*.694;
  float charcoal=max(.16,.526+cliff.g*.73+scoria.r*.39+chip.x*.369*bands+ash.y*.268*sharp);
  float ashColor=mix(charcoal*(.41+.59*block),.312+openSkin*.44+ridge.g*.46+grit.x*.49*sharp,wet);
  vec3 rock=(vec3(.011,.013,.024)+vec3(.063,.074,.102)*diffuse)*ashColor;
  rock=rock+vec3(.095,.106,.157)*glint*(.264+.647*wet)*ashColor;
  float pulse=.823+.129*sin(z*1.73-flow*3.186+cliff.y*.99)+.26*curl.w;
  float warmth=smoothstep(-1.39,.113,stream)*heat*(1.0-.886*crust)*pulse;
  float face=clamp(.191-.743*sign(v)*mix(normal.x,n.x,.48)+.097*n.y,.0,1.0);
  float scatter=mix((.143+face*.95)*(.419+.581*block+chip.z*.347*bands)*(.239+.761*sky),(.173+.54*rim+.239*ragged)*(.48+.354*abs(n.z)),wet);
  rock=rock+vec3(.316,.038,.007)*warmth*scatter;
  vec3 average=normalize(normal+.463*n);
  float grazing=1.0-clamp(dot(average,eye),.0,1.0);
  float reflectSky=pow(grazing,3.98)*(.21+.79*max(.0,average.y));
  vec3 sheen=vec3(.082,.097,.113)*reflectSky*wet*(.183+.817*openSkin+.52*foil);
  vec3 color=rock*(1.0-energy*.757)+emit+sheen;
  float haze=smoothstep(9.0,36.0,distance(fyEye.xyz,p)/scale);
  color=mix(color,vec3(.069,.049,.062),haze*.914*fyEye.w);
  if(debug==1.0){color=vec3(wet,breach,crack);}
  if(debug==2.0){color=vec3(energy,heat*energy*energy,crust);}
  if(debug==3.0){color=vec3(.5+curl.r,.5+folds.g,.5+ridge.b);}
  if(debug==4.0){color=n*.5+vec3(.5);}
  if(debug==5.0){color=vec3(crust,liquid,clamp(stream,0.0,1.0));}
  return vec4(color,1.0);
`
