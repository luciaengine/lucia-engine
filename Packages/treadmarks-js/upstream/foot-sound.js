// Heel, sole and a scatter of short contacts. All times are in seconds.
// Synthesize a few dry variants per surface, then reuse the audio buffers.
// No world dependencies, downloaded samples, audio worklet or private data.
const materials={
  // heel Hz, damping, grains, grain Hz, spread, rolling noise
  stone:   [174,42, 4,1850,.077,.105],
  asphalt: [142,57,12,1200,.093,.162],
  earth:   [107,63,18, 739,.131,.246],
  grass:   [ 92,65,21, 912,.154,.285],
  leaves:  [103,75,56,2570,.176,.39],
  mud:     [ 84,52,22, 428,.156,.34],
  snow:    [ 77,68,46,1310,.193,.49],
  sand:    [ 89,72,39,2040,.207,.28],
  wetSand: [ 81,54,23, 598,.127,.27],
  water:   [ 83,57,53, 858,.217,.34]
};
export const duration=.31;
export function fillStep(data,rate,key,variant,sinkDepth=0){
  if(!Object.hasOwn(materials,key))throw RangeError('Unknown contact sound');
  const [base,decay,count,hz,spread,noise]=materials[key];
  const deep=Math.max(0,Math.min(1,sinkDepth/.35));
  const damp=decay*(1-.28*deep),grains=count+Math.round(34*deep);
  const frequency=hz*(1-.22*deep),span=spread+deep*.046,roll=noise*(1+.25*deep);
  const liquid=key==='water'||key==='mud';
  const sand=key==='sand',snow=key==='snow';
  let s=0x5d1a42+37*variant+base*109;
  const random=()=>((s=Math.imul(s,1664525)+1013904223>>>0)>>>8)/16777216;
  const tau=Math.PI*2;
  const heel=tau*base*(.91+.165*random());
  const toe=.038+.033*random();
  const low=1-Math.exp(-tau*frequency*.4/rate);
  const mid=1-Math.exp(-tau*frequency*1.1/rate);
  let u=0,v=0;
  for(let i=0;i<data.length;i++){
    const t=i/rate,b=t-toe;
    const raw=random()*2-1;
    u+=low*(raw-u); v+=mid*(raw-v);
    const thud=Math.exp(-damp*t);
    const curve=Math.min(1,t*800);
    const body=(.118*Math.sin(heel*t*(1.17-.9*t))+.24*u)*thud;
    const land=b>0?(.076*Math.sin(.82*heel*b)+.16*u)*Math.exp(-1.32*damp*b)*Math.min(1,b*470):0;
    const brush=roll*(.44*thud+Math.exp(-17*Math.abs(b)))*(v-u);
    // A boot compresses a second layer of powder under the ball of the
    // foot. Loose grains instead scrape on past toe-off. A wet boot pulls
    // a short, rising suction sound as the seal around the heel breaks.
    let texture=0;
    if(snow){
      const crack=t-.093-.044*deep;
      texture=(.12+.086*deep)*u*Math.exp(-32*Math.abs(crack))+
        (.065+.067*deep)*(v-u)*Math.exp(-56*Math.abs(crack-.048));
    }else if(sand){
      texture=(raw-v)*.142*Math.min(1,t*13)*Math.exp(-5.4*t);
    }else if(key==='mud'){
      const lift=t-.124-.023*deep;
      if(lift>0)texture=(.037*Math.sin(tau*(112+384*lift)*lift+.42*raw)+.24*u)*
        Math.min(1,lift*157)*Math.exp(-24*lift);
    }
    data[i]=((body+land)*(sand?.61:1)+brush+texture)*curve;
  }
  for(let j=0;j<grains;j++){
    // The last droplets tick much more quietly and decay between the steps.
    const when=random(),a=.002+span*when*when;
    const start=Math.floor(a*rate);
    const gain=(sand?.54:1)*(.019+.077*random())*(1-.63*when)*(8/Math.sqrt(grains+3));
    const pitch=tau*frequency*(.35+random()*1.08);
    const life=liquid?.008+.024*random():.002+.012*random();
    const length=Math.min(Math.ceil(life*rate),data.length-start);
    for(let i=0;i<length;i++){
      const q=i/length,r=1-q;
      const grain=Math.sin(pitch*i/rate*(1+q*(liquid?.56:-.09)));
      const mixed=liquid?grain*.91+.09*(random()*2-1):.413*grain+.587*(random()*2-1);
      data[i+start]+=mixed*gain*r*r*Math.min(1,q*14);
    }
  }
  const fade=Math.min(data.length,Math.floor(rate*.015));
  for(let i=0;i<fade;i++)data[data.length-1-i]*=i/fade;
}

export function footSound(ctx,bus=ctx.destination,track=()=>{}){
  const clips=new Map(),voices=new Map();
  let disposed=false;
  function ended(){
    const amp=voices.get(this);
    if(!amp)return;
    this.disconnect();amp.disconnect();voices.delete(this);
  }
  function play(hit){
    if(disposed||hit.submerged||voices.size>=24)return;
    const pool=hit.material!=='snow'&&hit.material!=='mud'&&hit.depth>.00035;
    const key=pool?'water':hit.material;
    const variation=Math.floor(Math.abs(hit.id??0))%3;
    // Four bounded layers share PCM. Pitch and gain retain the full depth.
    const deep=Math.min(1,Math.max(0,(hit.sinkDepth??0)/.35)),layer=Math.round(3*deep);
    const index=key+variation+'-'+layer;
    let clip=clips.get(index);
    if(!clip){
      clip=ctx.createBuffer(1,Math.ceil(duration*ctx.sampleRate),ctx.sampleRate);
      fillStep(clip.getChannelData(0),ctx.sampleRate,key,variation,.35*layer/3);
      clips.set(index,clip);
    }
    const source=ctx.createBufferSource(),amp=ctx.createGain();
    const speed=Math.max(hit.speed??0,hit.spinSpeed??0);
    const strike=hit.tyre?.044+.068*Math.min(1,speed/8):hit.landing?.95:.23+.40*(hit.impact??.5);
    const liquid=hit.depth>.00035?.74+.38*Math.min(1,hit.depth/.016):1;
    source.buffer=clip;
    source.playbackRate.value=.984+.032*Math.sin(3.21*(hit.id??0))-(hit.landing?.083:0)-.155*deep+
      (hit.tyre?Math.min(.33,speed*.024):0);
    amp.gain.value=strike*liquid*(1+.24*deep);
    source.connect(amp).connect(bus);
    voices.set(source,amp);
    source.addEventListener('ended',ended,{once:true});
    track(source,[amp]);
    source.start(ctx.currentTime,Math.min(.012,Math.max(0,hit.age??0)));
  }
  play.dispose=()=>{
    if(disposed)return;
    disposed=true;
    for(const source of voices.keys()){source.stop();ended.call(source)}
    clips.clear();
  };
  return play;
}
