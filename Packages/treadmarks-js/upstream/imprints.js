import {MathUtils} from 'three';

// Kernel for a square RGBA8 tile, metres in the tangent frame and seconds.
// A one-pixel apron on each side supports filtering across tile seams.
const smooth=MathUtils.smoothstep;
export const waterLife=17,mudLife=76,snowLife=31;
const dry=(level,age,life)=>level*Math.max(0,1-age/life);

// Keep the caller's mapping from tile coordinates to contact space. Copy the
// event scalars before the next step reuses the borrowed contact object.
export function imprintFromContact(hit,mark={}){
  const tyre=!!hit.tyre;
  mark.age=hit.age??0;
  mark.pressure=hit.pressure??0;
  mark.water=hit.transferWater??0;
  mark.mud=hit.transferMud??0;
  mark.snow=hit.transferSnow??0;
  mark.leaves=hit.transferLeaves??0;
  mark.tyre=tyre;
  mark.side=hit.side<0?-1:1;
  mark.heel=tyre?0:((hit.id??0)*79%103)/103;
  mark.breadth=tyre?.5*hit.width:.065;
  mark.pitch=tyre?hit.pitch:0;
  mark.length=tyre?.5*(hit.pitch+.037):.15;
  mark.profile=!tyre?0:hit.kind==='bike'?1:hit.kind==='van'?2:
    hit.kind==='truck'||hit.kind==='unimog'?3:4;
  mark.wheelId=tyre?hit.id:0;
  mark.sector=tyre?hit.sector:0;
  mark.reverse=tyre&&!!hit.reverse;
  return mark;
}

// Sampler-free material function for any linear RGBA8 imprint atlas. The
// caller supplies the filtered texel, tile age in seconds and surface state.
// The return value is the coating height in metres.
export const imprintFilmGLSL=/*glsl*/`
float applyImprintFilm(inout vec3 colour,inout float roughness,vec4 ink,
                       float seconds,float surfaceWet,float opacity){
  float load=dot(ink.rgb,vec3(1.));
  if(load<=.006)return 0.;
  float age=clamp(1.-ink.a/load+seconds/${mudLife}.,0.,1.);
  vec3 timeScale=vec3(${(mudLife/waterLife).toFixed(6)},1.,${(mudLife/snowLife).toFixed(6)});
  vec3 marks=ink.rgb*max(vec3(0.),1.-age*timeScale)*opacity;
  float wet=marks.r,mud=marks.g,snow=marks.b;
  // Fresh silt is still saturated even on a sheltered, dry stone.
  // Its pigment lightens as the water evaporates, before the soil wears off.
  float damp=max(surfaceWet,1.-smoothstep(.0,.32,age));
  float paste=mud*(1.72-.72*mud);
  vec3 silt=mix(vec3(.132,.073,.028),vec3(.041,.019,.008),damp);
  colour*=1.-.56*wet;
  colour=mix(colour,silt,paste);
  colour=mix(colour,vec3(.601,.644,.649),.91*snow);
  roughness=mix(roughness,max(.105,roughness*.28),wet);
  roughness=mix(roughness,.81-.46*damp,paste);
  roughness=mix(roughness,.77,snow);
  return .0023*paste+.0047*snow;
}
`;

// RGB carries filtered coverage. A carries remaining time multiplied by
// that coverage. Thus bilinear filtering at a toe edge cannot make an old
// print look freshly wet. Only the tile clock changes as a print dries.
function deposit(pixels,n,mark,depth,age,fragment) {
  const film=mark.water,dirt=mark.mud+fragment,snow=mark.snow;
  const scale=255*depth/Math.max(1,film+dirt+snow);
  if(pixels[n+3]){
    const water=pixels[n],mud=pixels[n+1],frost=pixels[n+2];
    const elapsed=mudLife*(1-pixels[n+3]/(water+mud+frost));
    const old=dry(water,elapsed,waterLife)+dry(mud,elapsed,mudLife)+dry(frost,elapsed,snowLife);
    const fresh=dry(film,age,waterLife)+dry(dirt,age,mudLife)+dry(snow,age,snowLife);
    if(scale*fresh<old)return;
  }
  pixels[n]=Math.round(scale*film);
  pixels[n+1]=Math.round(scale*dirt);
  pixels[n+2]=Math.round(scale*snow);
  const sum=pixels[n]+pixels[n+1]+pixels[n+2];
  pixels[n+3]=Math.min(255,Math.round(sum*(1-age/mudLife)));
}

// Broken leaves transfer as small pieces of damp organic soil. Locate
// them in tread space, so the very same flecks thin out on later turns.
// The soil channel already supplies their pigment, relief and lifetime.
function shred(across,forward,seed){
  const u=(across+.51*forward)*17,v=(forward-.47*across)*12;
  const a=Math.floor(u),b=Math.floor(v);
  let bits=Math.imul(a,73856093)^Math.imul(b,19349663)^Math.imul(seed+31,83492791);
  bits=Math.imul(bits^(bits>>>16),0x7feb352d);
  const x=u-a-.35-(bits&255)*.0012;
  const y=v-b-.35-((bits>>>8)&255)*.0012;
  const taper=Math.abs(x+.23*y)+.73*Math.abs(y);
  return (1-smooth(taper,.19,.49))*(.55+.45*((bits>>>16)&255)/255);
}

// A shallow indentation has a darker trough and a slight lip of displaced
// material. Keep both weights independently so the normal can follow the
// imprint through the colour changes of the substrate.
export function imprintTile(tile,mark,film,edge,rate,traceDuration){
  imprintRegion(tile,mark,film,edge,rate,traceDuration,0,0);
}

// A page stores a window of the same tile. Keep all rounding and sample
// positions relative to the original chart, even at exact integer ties.
export function imprintRegion(tile,mark,film,edge,rate,traceDuration,firstX,firstZ){
  if(mark.age<0||mark.age>=(film?mudLife:traceDuration))return;
  const {pixels,x,z}=tile;
  const {u,v,ax,az,bx,bz,side:foot,breadth,heel,tyre}=mark;
  const direction=tyre&&mark.reverse?-1:1;
  const leaves=film?(mark.leaves??0):0;
  const seed=tyre?Math.imul(mark.wheelId??0,37)+(mark.sector??0):0;
  const scarce=film?1-smooth(mark.mud+mark.water+mark.snow+leaves,.04,.45):0;
  const reach=tyre?.46:.332,remaining=1-mark.age/traceDuration;
  const x0=Math.max(0,Math.floor((u-x-reach)*rate)-firstX),x1=Math.min(edge,Math.ceil((u-x+reach)*rate)+1-firstX);
  const z0=Math.max(0,Math.floor((v-z-reach)*rate)-firstZ),z1=Math.min(edge,Math.ceil((v-z+reach)*rate)+1-firstZ);
  for(let j=z0;j<z1;j++){
    const dy=(z+(j+firstZ)/rate-.5/rate)-v;
    for(let i=x0;i<x1;i++){
      const dx=(x+(i+firstX)/rate-.5/rate)-u;
      const across=direction*(dx*ax+dy*az),forward=direction*(dx*bx+dy*bz);
      let gap,tread;
      if(tyre){
        // Each section contains an integral number of lugs. The pitch
        // tracks the actual wheel circumference, including across tiles.
        const lateral=Math.abs(across),end=Math.abs(forward);
        gap=Math.max(lateral-breadth,end-mark.length);
        if(gap>(film?.016:.055))continue;
        const run=forward/mark.pitch;
        const shoulder=lateral/breadth;
        if(mark.profile===4){
          // Widely spaced chevrons, with a shallower centre channel.
          tread=.35+.61*smooth(Math.sin(12.56637*(run-.29*shoulder)), -.51,.48);
          tread*=.73+.27*smooth(shoulder,.05,.22);
        }else if(mark.profile===2){
          const rib=smooth(Math.abs(shoulder-.47),.02,.16);
          tread=(.43+.46*rib)*(.91+.09*Math.sin(31.41593*run));
        }else if(mark.profile===3){
          // Stagger the two banks of the farm truck's tread. At the terrain
          // atlas scale, three blocks per pitch leave a resolvable channel.
          const angle=18.849556*(run-.55*lateral/mark.pitch+(across<0?-.048:.048));
          tread=(.12+.85*smooth(Math.sin(angle),-.46,.14))*(.67+.33*smooth(shoulder,.02,.22));
        }else if(breadth>.07){
          const angle=(run-.69*lateral/mark.pitch)*25.13274;
          tread=.61+.37*smooth(Math.sin(angle),-.64,.27);
        }else tread=.82+.135*Math.cos(25.13274*run);
      }else{
        if(Math.abs(across)>.12||Math.abs(forward)>.207)continue;
        const run=forward+.005;
        const x=across*foot;
        const toe=Math.hypot((x-.004)*1.24,run-.065)-.082;
        const back=Math.hypot(x*1.17,run+.087)-.057;
        const instep=Math.hypot((x-.025)*1.71,run+.02)-.063;
        gap=Math.min(toe,back,instep);
        tread=.79+.145*Math.cos((run-.3*Math.abs(x))*92)+.065*heel;
      }
      if(gap>.055)continue;
      const shape=(1-smooth(gap,-.021,.016))*tread;
      const n=(j*edge+i)*4;
      if(film){
        if(!shape)continue;
        let contact=shape;
        // The narrow arch leaves less polish while the grooved ball and
        // worn heel leave distinct patches, mirrored between the boots.
        if(!tyre){
          const sole=1-.81*(1-smooth(Math.abs(forward+.031),.005,.028));
          const lug=.48+.52*smooth(Math.sin(115*(forward-.31*Math.abs(across))),-.78,.28);
          contact*=sole*lug;
        }
        contact*=1-scarce*(1-smooth(contact,.12,.76));
        const fragments=leaves?leaves*shred(tyre?across:across*foot,forward,seed):0;
        deposit(pixels,n,mark,contact,mark.age,fragments);
        continue;
      }
      const depth=shape*mark.pressure;
      const rim=(1-smooth(Math.abs(gap-.018),.002,.036))*(tyre?.78:.87)*smooth(gap,-.01,.016)*mark.pressure;
      if(depth*remaining*255>pixels[n+2]){
        pixels[n]=Math.round(255*depth);
        pixels[n+2]=Math.round(255*depth*remaining);
      }
      if(rim*remaining*255>pixels[n+3]){
        pixels[n+1]=Math.round(255*rim);
        pixels[n+3]=Math.round(255*rim*remaining);
      }
    }
  }
}
