// Coordinates are attached to a port, not the camera. Local height drives
// entrainment and cooling. The warped fuel boundary emits the thin bright
// reaction sheet. Its folded surface and the interior share the same flow.
const common = `
  float h = localPos.y;
  vec2 xz = localPos.xz * 2.0;
  float history=floor(detail.x/128.0)*step(1.5,fyY.x);
  float phase=detail.x-history*128.0;
  float power = clamp(detail.y * fyTime.y, 0.0, 2.0);
  float t = fyTime.x + phase;
  float lift = clamp(h / (0.32 + 0.68 * sqrt(power)), 0.0, 1.3);
  float v = lift;
  float heat = 0.0;
  float density = 0.0;
  float flow = 0.0;
  float blue = 0.0;
  float veil = 0.0;
  float shell = 0.0;
  float offset = phase * 0.061;
`
const wick = `
  // A dark fuel-rich core and a hot sheath above the wick. The short
  // blue skirt travels with the foot. A gust can tear the tip of a match
  // whilst the chimney of a lamp keeps the lower contour almost still.
  xz=xz/(.39+.61*sqrt(min(1.0,power)));
  float rush=fyWind.z;
  float matchHead=smoothstep(.86,1.28,rush);
  float shield=1.0-smoothstep(.22,.31,rush);
  float lighter=smoothstep(.52,.74,rush)*(1.0-matchHead);
  float draft=length(fyWind.xy);
  // A match gives off a brief hot cloud as its head catches. After
  // ignition only a thin moving layer remains on the char line.
  float catchUp=fyX.x;
  float flare=catchUp*(.158+matchHead*.842);
  float intake=fyX.y;
  float wrinkle=sin(14.07*t-11.82*v+phase)*(.28+.72*matchHead);
  float slip=matchHead*(1.0-smoothstep(.04,.39,v));
  xz.x=xz.x-.158*slip;
  xz=xz/(1.0+.187*flare+.034*slip+.056*intake);
  vec3 center=vec3(offset+v*.061,(v*.29-t*.38),offset*.76+t*.056);
  vec4 surge=fieldAt(vec3(offset*.51,t*.169,offset*.32),0.0)-vec4(.5);
  vec4 rushes=fieldAt(center+vec3(xz.x*.093,.0,xz.y*.093),0.0)-vec4(.5);
  vec4 fold=fieldAt(center*1.95+vec3(xz.x*.266,.0,xz.y*.266)+rushes.yzx*.13,0.0)-vec4(.5);
  float head=clamp(v,.0,1.0);
  float pull=smoothstep(.12,.42,abs(surge.z));
  float flutter=(.192+.731*rush+.577*draft)*(.72+.529*pull+.279*flare);
  // A rising perturbation narrows the waist before lifting the tip. It
  // passes the sheltered blue foot of the flame with almost no lateral pull.
  float strain=(.28*fold.x+.84*rushes.z+.61*surge.w)*flutter;
  vec2 lean=(surge.xy*1.75+vec2(.17*sin(3.83*t),.096*sin(4.79*t)))*head*head*(.22+1.12*rush);
  float pulse=sin(t*5.31-v*6.66+1.4*surge.w);
  lean=lean+rushes.yx*flutter*head*1.672+fold.xy*.381*head*matchHead;
  lean=lean+vec2(.39*strain,.119*strain)*head*head;
  lean.x=lean.x+(.139*intake+.043*wrinkle-.167*slip)*head*head;
  lean.x=lean.x+(.057+.214*rush)*pulse*head*head+.036*rush*sin(t*11.31-v*15.46)*head;
  vec2 stretch=vec2(1.0-shield*.138,1.0+.45*shield+.11*matchHead);
  float r=length((xz-lean)*stretch);
  float y=v*(1.098+.016*sin(10.43*t)+.119*surge.w+strain*.466+.102*pull*matchHead-.061*intake-.139*flare);
  float cap=clamp(1.0-y,.0,1.0);
  float radius=sqrt(max(.0,1.0-pow(1.0-clamp(y/.336,.0,1.0),2.0)));
  float foot=radius*(.84+.027*matchHead+.096*shield-.131*lighter);
  float curl=(.52*fold.z+1.17*rushes.w)*flutter*(.038+.25*y);
  float undulation=.115*sin(y*7.39-.497)+.031*sin(t*7.639-y*8.14);
  float width=foot*pow(cap,1.43+.164*shield)+undulation*cap+curl;
  width=width*(1.0+.68*strain*smoothstep(.04,.37,y));
  width=width+matchHead*(.047*wrinkle+.195*fold.y+.122*rushes.z+.043*slip)*smoothstep(.0,.139,y)*cap;
  width=width+.057*shield*(1.0-smoothstep(.24,.51,y));
  width=width*(1.0+(.033+.223*matchHead)*sin(t*12.98-y*14.19+1.714*surge.w)*smoothstep(.21,.89,y));
  float skin=width-r;
  float mantle=smoothstep(.012,.097,y)*(1.0-smoothstep(.76,1.0,y))*(1.0-smoothstep(.77,1.0,length(xz)));
  float rich=.164+.073*lighter-.047*matchHead;
  float pocket=smoothstep(.015,.24,y)*(1.0-smoothstep(.247,.534,y+.316*r+.083*strain));
  float soot=.142*matchHead+.103*shield+.368*lighter;
  float dark=pocket*(1.0-smoothstep(.148,.381,r+.069*fold.z));
  float root=y+.238*r-.156+flutter*.147*fold.y+.064*rushes.x;
  float footShape=root-rich+.171*r+.149*y*y;
  float opening=1.0-smoothstep(.0,.267,r);
  float unburnt=opening*(.062+.069*(1.0-matchHead));
  float oxygen=smoothstep(-.032,.084,footShape-unburnt-.021+flare*.117);
  float hot=smoothstep(.0,.176,skin)*smoothstep(.068,.34,root+.24*r);
  float boundary=skin-.051-.079*rushes.y-.037*strain;
  shell=1.0-smoothstep(.003,.084,abs(boundary));
  float film=smoothstep(-.021,.096,skin);
  float bright=pow(clamp(1.0-abs(skin-.116)*4.84,.0,1.0),2.0);
  float core=.009+.113*oxygen+.186*bright;
  float crown=.887+.186*surge.x+.11*pull*matchHead;
  float blueJet=1.0-smoothstep(.018,.157,abs(skin-.077));
  float gap=1.0-smoothstep(.151,.418+soot*.187,y+.318*r+flare*.051);
  float gas=1.0-smoothstep(-.035,.037,footShape-.037-.148*opening);
  float contact=(1.0-smoothstep(.007,.094,abs(footShape+.086)))*shell;
  float edge=smoothstep(-.021,.18,skin);
  float tear=1.0-matchHead*smoothstep(.267,.695,y)*smoothstep(.098,.371,fold.x+2.25*rushes.z-.085);
  float burning=(film*core+shell*(.112+.558*oxygen)+bright*.154)*(.019+.981*oxygen)*crown;
  float oxygenBand=smoothstep(.071,.386,y+.26*rushes.z+.092*strain);
  density=mantle*tear*(burning*(.42+.47*oxygenBand)+blueJet*gas*(.159+.209*lighter+.024*shield)*(.56+.81*gap)+contact*.077);
  density=density*(1.0-.878*dark)*(1.0+.448*flare);
  density=density+mantle*tear*(.029+.108*lighter)*blueJet*(1.0-smoothstep(.08,.286,y));
  float taper=.116*smoothstep(.559,.936,y);
  heat=clamp(.035+.151*hot+.192*bright+.092*edge+.286*oxygen+.095*shell+
    .111*oxygenBand-taper+.158*fold.z*rush+.114*rushes.x+.137*surge.y,.0,1.0);
  // A near-tangential path passes through a much longer length of
  // luminous gas. The view along the axis sees a short path instead.
  // Resolve this thin, fuel-rich opening even below the slice spacing.
  float sinView=length(rayStep.xz);
  vec2 edgeAxis=vec2(rayStep.z,-rayStep.x)/max(.0001,sinView);
  float span=abs(dot((xz-lean)*stretch,edgeAxis));
  float notch=max(.0,(.36+.046*matchHead+.021*shield)*(1.0-smoothstep(.066,.396+.027*shield,y+.102*strain+.053*fold.z)));
  float oxygenGap=(1.0-smoothstep(notch*.089,notch+.136,span))*smoothstep(.067,.186,y)
    *(1.0-smoothstep(.38,.487,y))*smoothstep(.22,.96,sinView);
  float waist=smoothstep(.223,.45,y);
  heat=clamp(heat+.053*shell+.035*oxygen+.1*flare-.166*dark-(.219-.083*matchHead)*oxygenGap,0.0,1.0)*(1.0-.945*gap);
  density=density*(1.0-.347*gap)*(1.0-(.764-.272*matchHead)*oxygenGap)*(.88+.102*waist);
  blue=gas*(.988+.011*lighter);
  flow=1.0-r;
  veil=exp(-r*5.49)*mantle*.007;
`
const gas = `
  // Pressure first drives the jet out of the side of the burner. It
  // rounds the lip and turns upwards as the surrounding air is entrained.
  vec4 flowGas=fieldAt(vec3(offset,.44*v-t*.276,offset*.831+t*.046),0.0)-vec4(.5);
  vec4 jetRipple=fieldAt(vec3(phase*.142+xz.x*.2,.87*v-t*.525,offset+xz.y*.2),0.0)-vec4(.5);
  float surge=sin(t*7.77-v*6.67)*.035+flowGas.z*.227+.114*jetRipple.y+.026*sin(fyTime.x*5.13);
  float y=v*(1.027+surge+.041*sin(phase*6.419));
  vec2 lip=fyNozzle.xy*(.751*(1.0-exp(-14.17*v))*max(.0,1.0-v));
  vec2 lean=lip+flowGas.xy*v*(.284+.712*v)+jetRipple.zw*.369*v*v;
  vec2 crossJet=xz-lean;
  float opening=dot(crossJet,fyNozzle.xy);
  float r=sqrt(dot(crossJet,crossJet)+.86*opening*opening);
  float base=smoothstep(.003,.051,y-.019*abs(r-.225))*(1.0-smoothstep(.57,.991,y));
  // A rounded fuel-rich interior and a blue edge. The aperture has
  // little motion. Most of the flutter lives outside the primary cone.
  float neck=smoothstep(.007,.147,y);
  float cone=max(.0,.309+.097*neck-.955*y+.032*flowGas.x+.047*jetRipple.x);
  float diff=abs(r-cone);
  shell=(1.0-smoothstep(.003,.128,diff))*(1.0-smoothstep(.312,.449,y));
  float envelope=.523*max(.0,1.0-y)+.091+.089*flowGas.w+.173*jetRipple.x*y;
  float rim=1.0-smoothstep(.013,.158,abs(r-envelope*.741));
  float sheath=smoothstep(-.068,.217,envelope-r)*(1.0-smoothstep(.46,.961,y));
  float blueCore=smoothstep(.017,.341,y)*(1.0-smoothstep(.343,.696,y));
  float sinView=length(rayStep.xz);
  vec2 edgeAxis=vec2(rayStep.z,-rayStep.x)/max(.0001,sinView);
  float path=abs(dot(crossJet,edgeAxis));
  float grazing=smoothstep(.29,1.02,sinView)*smoothstep(.087,.994,path/(cone+.046));
  float feather=.5+.5*smoothstep(-.129,.226,flowGas.x+.117-jetRipple.z);
  float edge=shell*(.861+grazing*.886)*(.69+.31*neck);
  density=base*(edge+sheath*(.039+.173*blueCore)+rim*(.114+.111*jetRipple.z)*feather);
  heat=clamp(.104+.672*shell*(.661+.312*grazing)+.29*blueCore-.19*y+.198*flowGas.x+.163*jetRipple.w,0.0,1.0);
  flow=sheath;
`
const wood = `
  // Convect the fine folds with the same travel time as the fuel. The
  // two transverse coordinates mix faster than the long axis. Keep the
  // smallest eddies out of the vertical displacement at the tips.
  float age=(sqrt(.5329+5.0*max(.0,v))-.73)*.4;
  vec3 advect=vec3(xz.x*.391,(age-t)*.582,xz.y*.391);
  advect=advect+vec3(offset,.253*offset,offset*.831);
  vec4 roll=fieldAt(advect+vec3(t*.031,.0,-t*.023),0.0)-vec4(.5);
  vec4 curl=fieldAt(advect*vec3(2.417,1.72,2.417)+roll.zwy*.255,0.0)-vec4(.5);
  vec4 folds=fieldAt(advect*vec3(4.67,2.487,4.67)+curl.zyx*.149+roll.xyz*.28,0.0)-vec4(.5);
  // Radiative losses overtake fresh fuel near the top. Cooler pockets
  // open in the sheet before the last hot strands separate.
  float chimney=smoothstep(.204,.872,v);
  float shear=.428+1.049*smoothstep(.022,.49,v);
  vec3 q=vec3(.5+.5*xz.x,v,.5+.5*xz.y);
  vec3 warp=(roll.xyz*.341+curl.zxy*.139+folds.zxy*.041)*shear;
  q=q+warp*vec3(1.0,.613,1.0);
  q.x=q.x+sin(phase*3.1+age*7.61-t*7.61)*v*.042;
  q.z=q.z+cos(phase*1.72+age*6.37-t*6.37)*v*.043;
  q.y=max(.008,q.y);
  q.z=(history+clamp(q.z,fyY.y,1.0-fyY.y))/fyY.x;
  vec2 parcel=fuelAt(q,0.0).rg;
  float mixture=parcel.r*(1.0+.937*curl.w+.519*folds.w+.47*roll.w);
  float oxygen=parcel.g+.257*roll.w+.126*curl.y+.071*folds.x;
  float bottom=smoothstep(.0,.072,v+.027*curl.x);
  // Expose separate vent tips before the sheet fills out.
  float catchUp=1.0-smoothstep(.08,.94,fyY.w);
  bottom=bottom*(1.0-catchUp*(1.0-smoothstep(-.17,.23,curl.w+roll.y+.42*folds.z)));
  float gate=bottom*(1.0-smoothstep(.786,.985,v))*(1.0-smoothstep(.729,.989,length(xz)));
  // Integrate a narrow reaction layer between consecutive scalar
  // samples. The difference of the antiderivatives also covers crossings
  // entirely between samples. No jitter, staircase or camera history.
  float gas=mixture;
  float shallow=smoothstep(-.19,.25,.78*curl.w+.31*folds.w-.74*roll.y);
  float surface=.155+.093*v+.059*roll.z+chimney*(.071-.054*shallow);
  float front=gas-surface;
  float band=.019+.007*smoothstep(.076,.65,v);
  float here=front*inversesqrt(front*front+band*band);
  float old=prev.x;
  vec4 last=prev;
  prev=vec4(front,here,gas,oxygen);
  if(i==0){continue;}
  float diff=abs(front-old);
  float sheet=band*abs(here-last.y)/max(.00001,diff);
  float tangent=1.0/(1.0+front*front/(band*band));
  sheet=mix(tangent*sqrt(tangent),sheet,smoothstep(.0,.002,diff));
  // Suppress the small analytic tail in empty voxels. Without this
  // gate the integral colours the whole bounding box behind a flame.
  sheet=sheet*smoothstep(.002,.059,max(gas,last.z));
  float localGas=.5*(gas+last.z);
  float fresh=.5*(oxygen+last.w);
  float flash=smoothstep(.478,.957,fresh+.582*curl.x+.47*roll.w+.097*folds.x-.064*v-.092*chimney);
  float reactive=smoothstep(.023,.224,localGas-.11*v);
  float rich=smoothstep(.25,.579,localGas);
  float corona=1.0-smoothstep(.013,.133,abs(localGas-.39-.11*roll.y));
  float oxygenDebt=smoothstep(.541,.749,localGas);
  float mantle=reactive*(1.0-.71*oxygenDebt);
  shell=sheet;
  float bright=mantle*(.011+.107*flash)+corona*(.043+.078*flash);
  density=gate*(sheet*(1.29+4.76*flash)+bright)*(1.0-chimney*(.719-.339*shallow));
  heat=clamp(.063+.153*reactive+.171*rich+.215*sheet+.187*corona+.589*flash-.229*v+.371*curl.z-.115*chimney,0.0,1.0);
  flow=mixture;
  veil=gate*reactive*.004;
  blue=(1.0-smoothstep(.016,.099,v))*(1.0-rich)*smoothstep(.0,.24,roll.w+.172)*.37;
`
// At city-block scale a crown and its lee-side plume must read as one
// advancing front. Share the low-frequency gust across cells and reserve
// fine folds for close-range wood. The wider reaction band is deliberate.
const front = `
  // Contract the footprint of a weak, short-lived tongue with its
  // height. This keeps small ignitions attached to one opening or limb.
  xz=xz/(.446+.554*sqrt(min(1.0,power)));
  float lag=(sqrt(.4225+3.976*max(.0,v))-.65)*.697;
  float gust=fyTime.x*2.081-lag*3.59;
  float loft=smoothstep(.058,.746,v);
  // A pair of lobes competes for the same fuel. Bend the contact sheet
  // around the hotter one and let the next pulse break through elsewhere.
  float release=t-lag;
  vec3 q=vec3(xz.x*.297,-release*.592,xz.y*.297)+vec3(offset,.0,offset*.66);
  vec4 a=fieldAt(q*.565+vec3(.039*t,.0,.026*t),0.0)-vec4(.5);
  vec4 b=fieldAt(q*vec3(1.34,1.05,1.34)+a.zxy*.213,0.0)-vec4(.5);
  vec4 c=fieldAt(q*vec3(2.94,1.88,2.94)+a.wyx*.251+b.xyz*.166,0.0)-vec4(.5);
  vec2 deflect=vec2(sin(gust),cos(.861*gust))*v*.22+a.xy*(.421+v*1.398)+b.xz*(.244+.348*loft);
  vec2 u=xz+deflect+c.zw*.138;
  vec2 axis=vec2(cos(phase),sin(phase));
  vec2 p=vec2(dot(u,axis),dot(u,vec2(-axis.y,axis.x)));
  float swell=.489*sin(phase*1.38+5.011*release)+.354*sin(phase+9.13*release)+1.146*a.z;
  float thick=.837+.997*fract(phase*.927);
  float span=.279-.091*v+.15*a.z;
  float billow=.147*swell+.163*b.z;
  float core=.347-length((p+vec2(span,.081))*vec2(.746,thick))-.452*v+billow;
  float wing=.316-length((p-vec2(span,.047))*vec2(.793,1.027))-.49*v-billow*.814;
  float seam=.271-abs(p.y+.181*sin(5.8*p.x+4.17*release+phase)-a.x*.33)-abs(p.x)*.529-.443*v;
  // A crest rolls out and pinches off as the air between gusts rises.
  // Leave quiet gaps on the lee side instead of a forest of sharp peaks.
  float pulse=.51*sin(phase*3.746+8.381*release)+.36*cos(3.43*release+phase)-a.x;
  float neck=loft*(.135*pulse+.421*b.w-.169*max(.0,v-.33));
  float body=max(seam,max(core,wing))+a.w*.361+b.y*.384+c.x*.219+neck;
  float base=smoothstep(.001,.131,v+.054*b.w);
  float mask=(1.0-smoothstep(.667,.992,length(xz)))*(1.0-smoothstep(.694,.99,v))*base;
  float tongue=smoothstep(-.041,.103,body);
  shell=1.0-smoothstep(.006,.057,abs(body-.027+b.w*.136));
  float luminance=smoothstep(-.125,.214,a.z+b.w*.84+c.y*.57-.044*v);
  float foldLight=1.0-smoothstep(.009,.058,abs(body-.129+c.z*.239));
  float rich=smoothstep(.138,.336,body);
  density=mask*(tongue*(.049+.149*luminance)*(1.0-.71*rich)+shell*(.226+1.021*luminance)+foldLight*.466);
  heat=clamp(.065+smoothstep(-.09,.24,body)*.528+.177*shell+.171*foldLight+.222*luminance+a.z*.387+c.y*.171-v*.221,0.0,1.0);
  flow=.5+body;
  veil=mask*tongue*.022;
`
const jet = `
  // A pair of relatively steady burner jets and a much larger,
  // intermittent breath. A faster centre entrains cooler air along
  // its boundary. Torn sheets lag behind the pressure pulse.
  float blast=fyWind.z;
  float radius=length(xz);
  float shear=(.63+.37*blast)*smoothstep(.06,.68,radius);
  // Reconstruct the fuel column from four successive valve readings.
  // The leading flame curls back at the rim. At cutoff the detached
  // sleeve travels onward even after the inlet is dark.
  float transit=clamp(h*(.783+.301*h+.357*shear),0.0,1.0)*3.0;
  float supply=mix(fyX.x,fyX.y,smoothstep(.0,1.0,transit));
  supply=mix(supply,fyX.z,smoothstep(1.0,2.0,transit));
  supply=mix(supply,fyX.w,smoothstep(2.0,3.0,transit));
  float pilot=(1.0-blast)*(1.0-smoothstep(.096,.548,power*supply));
  v=v/((.69+.31*sqrt(power))*(1.0-.842*pilot));
  power=power*(supply+.086*pilot);
  float delay=(.681*v+.27*v*v)*(1.0+.61*shear);
  float convect=t-delay;
  float pulse=sin(7.31*convect+.53*sin(convect*4.316))+.437*sin(12.74*convect+offset);
  float knot=.48+.34*sin(11.13*convect+sin(2.71*convect))+.18*sin(5.36*convect);
  vec3 q=vec3(xz.x*.625,delay-t*.84,xz.y*.624)+vec3(offset);
  vec4 eddy=fieldAt(q*.56,0.0)-vec4(.5);
  vec4 tendril=fieldAt(q*1.182+eddy.yzx*.391,0.0)-vec4(.5);
  vec4 detailJet=fieldAt(q*vec3(3.84,2.38,3.84)+tendril.xzy*.16+eddy.zyx*.41,0.0)-vec4(.5);
  float micro=detailJet.g;
  vec2 section=xz+eddy.xy*v*.83+tendril.zy*.26*v+vec2(blast*v*v*.394,.0);
  section=section+vec2(.107*sin(7.13*convect),.076*cos(4.73*convect))*blast*v;
  float d=length(section);
  float mouth=mix(.161,.122,blast)+smoothstep(.001,.69,v)*(.33+.154*blast)+pulse*(.012+.113*v)*blast;
  mouth=mouth*(.869+.242*knot)*(.72+.286*supply);
  float noise=eddy.w+.581*tendril.z+.232*micro;
  float f=mouth-d+(.079+v*1.49)*noise;
  f=f+blast*(.056+.291*v)*(tendril.x+.53*detailJet.w)*knot;
  float tail=1.0-smoothstep(.355,1.04,v+noise*.145);
  float base=(1.0-smoothstep(.681,.991,radius))*smoothstep(.0,.027,v);
  float layer=f-.029;
  float primitive=layer*inversesqrt(layer*layer+.001764);
  vec4 last=prev;
  prev=vec4(layer,primitive,.0,.0);
  if(i==0){continue;}
  float diff=abs(layer-last.x);
  float area=.042*abs(primitive-last.y)/max(.00001,diff);
  float tangent=1.0/(1.0+566.89*layer*layer);
  shell=mix(tangent*sqrt(tangent),area,smoothstep(.0,.002,diff))*smoothstep(-.097,-.02,f);
  float seam=1.0-smoothstep(.008,.127,abs(f-.193));
  float ignition=eddy.w+tendril.y*.78+micro*.482+.26*detailJet.w;
  float entrainment=smoothstep(-.184,.257,ignition+.076*pulse);
  float lean=smoothstep(.011,.214,f)*(1.0-.84*smoothstep(.21,.57,f));
  float core=(1.0-smoothstep(.04,.19,d))*(1.0-smoothstep(.091,.54,v));
  density=(lean*(.294+.437*entrainment)+shell*(1.421+.66*knot)+seam*.441+core*.386);
  density=density*tail*base*(1.0-.951*blast*(1.0-entrainment)*smoothstep(.021,.186,v));
  heat=clamp(.128+.11*knot+core*.427+shell*.251+.413*tail+micro*.24+.49*tendril.y+.221*entrainment-v*.644-blast*.16,0.0,1.0);
  blue=(1.0-smoothstep(.022,.294-.18*blast+eddy.w*.081,v))*(.968-.749*blast);
  density=density*mix(1.0,2.4,pilot)*(1.0-pilot*smoothstep(.039,.213,d));
  blue=mix(blue,.98,pilot);
  veil=core*base*.008;
  flow=eddy.w+.5;
`
const magic = `
  // A crest travels up each braid from the lens. One arm narrows as
  // the other opens. Both share the timing of the turning armillary.
  float born=fyTime.x-v*(.624+.213*v);
  float crest=sin(born*4.673+.783*sin(1.389*born));
  float charge=.5+.5*crest;
  float angle=t*3.86-v*10.51+.65*sin(5.3*v-t*2.7)+.573*crest;
  float arm=(.096+sin(v*3.14159)*(.332+.102*crest))*(1.0-v*.72);
  vec2 orbit=vec2(cos(angle),sin(angle))*arm;
  vec3 q=vec3(xz.x*.423,v*.75-t*.419,xz.y*.427)+vec3(offset);
  vec4 curl=fieldAt(q,0.0)-vec4(.5);
  vec4 fil=fieldAt(q*2.62+curl.xyz*.291,0.0)-vec4(.5);
  vec2 p=xz+curl.xz*.529+fil.zy*.142;
  float sideA=length(p-orbit)+.046*crest;
  float sideB=length(p+orbit)-.046*crest;
  float dist=min(sideA,sideB);
  float radius=length(p);
  float f=dist+v*.214-.256+curl.w*.241+fil.y*.094;
  float fade=smoothstep(.0,.136,v)*(1.0-smoothstep(.69,.999,v))*(1.0-smoothstep(.762,.989,length(xz)));
  float primitive=f*inversesqrt(f*f+.001089);
  vec4 last=prev;
  prev=vec4(f,primitive,.0,.0);
  if(i==0){continue;}
  float diff=abs(f-last.x);
  float area=.033*abs(primitive-last.y)/max(.00001,diff);
  float tangent=1.0/(1.0+918.27*f*f);
  shell=mix(tangent*sqrt(tangent),area,smoothstep(.0,.002,diff))*fade;
  float spark=smoothstep(-.214,.192,curl.x+.76*fil.z);
  float filament=1.0-smoothstep(.02,.076,abs(f+.063));
  density=shell*(.52+.71*spark+.259*charge)+(1.0-smoothstep(-.166,.021,f))*.118*fade;
  density=density+filament*fade*pow(charge,3.0)*.463;
  heat=clamp(.006+shell*.378+curl.y*.69+(1.0-radius)*.528-v*.48+.297*spark+.151*charge,0.0,1.0);
  veil=exp(-radius*4.32)*fade*.068;
  flow=curl.y+.5;
`
const arc = `
  // The white point of contact is at the surface. The surrounding
  // violet-blue lobe is wider and runs only part way to the nozzle.
  float pulse=.93+.057*sin(t*16.19)+.047*cos(t*9.21);
  vec2 p=xz+vec2(.062-.336*h,.016*sin(t*21.27));
  float r=length(vec3(p.x,(h-.079)*2.87,p.y));
  float pool=exp(-r*r*16.7);
  float discharge=exp(-r*5.49);
  float haze=exp(-r*2.98)*(1.0-smoothstep(.57,.981,length(xz)));
  density=(pool*3.47+discharge*1.54+haze*.47)*pulse;
  heat=smoothstep(.012,.769,discharge+.739*pool)*pulse;
  shell=haze;
  flow=density;
`
const finish = kind=>`
  float influence = smoothstep(0.0,0.36,power) * (0.69 + power*0.31);
  if(fyY.z>-.2 || fyY.w<1.09){
    float roll=h+.061*(flow-.4)+.036*(heat-.51);
    influence=influence*smoothstep(fyY.z-.09,fyY.z+.105,roll)*(1.0-smoothstep(fyY.w-.15,fyY.w+.09,roll));
  }
  vec3 tint = mix(fyEdge.rgb, fyBody.rgb, smoothstep(0.0,0.55,heat));
  tint = mix(tint, fyCore.rgb, pow(smoothstep(0.47,1.0,heat),1.6));
  ${kind==='wick'?
    'tint = mix(tint * mix(vec3(1.0),vec3(.978,1.067,1.23),fyWind.w*heat),vec3(.027,.37,2.79),blue);':
    'tint = mix(tint, vec3(0.051,0.22,1.76), blue);'}
  float alpha = 1.0 - exp(-fyTime.z * (density + veil) * influence);
  vec3 radiance = tint * (0.58 + heat*0.77) * (0.7 + power*0.3);
  if (fyTime.w == 1.0) { radiance = vec3(density); }
  if (fyTime.w == 2.0) { radiance = vec3(heat,heat*heat,1.0-heat); }
  if (fyTime.w == 3.0) { radiance = vec3(flow,0.13,1.0-flow); }
  if (fyTime.w == 4.0) { radiance = vec3(shell,0.22*shell,0.045); }
  if (fyTime.w == 5.0) { radiance = vec3(0.05,0.64,1.0); alpha = fyTime.z*0.045; }
  return vec4(radiance,alpha);
`
const ash = `
  vec3 voxel=localPos.xyz+vec3(.5,.0,.5);
  vec4 field=fuelAt(voxel,.0);
  vec3 pos=voxel*fySpan.xyz;
  vec3 source=fyHead.xyz;
  vec3 offset=fyOffset.xyz;
  vec2 heading=fyZ.xy;
  vec3 viewDir=normalize(rayStep*fySpan.xyz);
  float thickness=fyTime.z*length(normalize(rayStep)*fySpan.xyz);
  float t=fyTime.x;
  vec3 pigment=fyEdge.rgb;
  float dust=.0;
  float light=.0;
  float base=.0;
  vec4 billows=vec4(.0);
  if(field.r>.005){
    // Curl backwards at the top of the head. Lower material is moving
    // with the path. Entrained ash rises through the slower wake.
    vec3 delta=pos-source;
    float along=dot(delta.xz,heading);
    float nose=smoothstep(-1.21,.08,along);
    float roll=exp(-4.38*dot(delta.xz,delta.xz));
    float lift=field.a/max(.144,field.r);
    float loft=clamp(.546*lift+.68*(1.0-nose),.0,1.0);
    float scoop=sin(5.62*along+.72*t)*.061*nose;
    vec3 moving=pos+offset-(source+offset)*.623;
    vec2 shift=heading*(.292*delta.y-.107*roll+.049*sin(t*1.41+4.3*delta.y))*nose;
    vec3 wake=pos+offset-vec3(.039*t,.139*t,.0);
    vec3 coord=moving+vec3(shift.x,scoop-.106*t,shift.y);
    vec4 dry=fieldAt(wake*.544,.0)-vec4(.5);
    vec4 wet=fieldAt(coord*.579,.0)-vec4(.5);
    billows=mix(wet,dry,loft);
    vec3 swirl=billows.xxy*vec3(.154,-.118,.039);
    vec4 folds=mix(fieldAt(coord*1.498+swirl,.0),fieldAt(wake*1.635+swirl,.0),loft)-vec4(.5);
    vec4 grit=fieldAt((pos+offset)*2.718+folds.zxy*.091+vec3(.0,-t*.217,.0),.0)-vec4(.5);
    vec3 foldOffset=(.258*billows.xyx+.119*folds.yzx+.043*grit.yxz)/fySpan.xyz;
    vec3 folded=voxel+foldOffset;
    vec4 lobe=fuelAt(folded,.0);
    float erosion=1.018*billows.r+.694*folds.r+.251*grit.r;
    float media=mix(field.r,lobe.r,.556)-.393+erosion;
    dust=smoothstep(-.042,.142,media)*smoothstep(.0,.251,field.r);
    float depth=max(.0,media);
    float rim=1.0-smoothstep(.04,.561,depth);
    vec3 sun=vec3(-.571,.774,-.266);
    vec4 occluder=fuelAt(folded+sun*.163/fySpan.xyz,.0);
    vec3 facets=billows.gba*1.237+1.31*folds.gba+.606*grit.gba;
    float gradient=clamp(.267+(lobe.r-occluder.r)*1.738+.97*dot(facets,sun),.0,1.0);
    float direct=clamp(field.g*.213+lobe.g*.602+occluder.g*.185,.0,1.0);
    float phase=pow(max(.0,-dot(viewDir,sun)),3.0);
    float scatter=direct*(.11+.513*gradient+phase*.18+.05*rim);
    float diffuse=.06+.238*sqrt(direct)+.052*loft-.082*field.b;
    light=clamp(diffuse+scatter+.072*billows.r+.18*folds.r+.099*grit.r,.0,1.0);
    pigment=mix(fyEdge.rgb,fyBody.rgb,smoothstep(.056,.657,light));
    pigment=mix(pigment,fyCore.rgb,smoothstep(.49,1.0,light)*.971);
    base=smoothstep(.116,.522,field.b)*smoothstep(-.032,.384,.691*folds.x+.397*grit.r+.391*billows.r);
    pigment=pigment+vec3(.531,.069,.009)*base*fyTime.y*(1.0-.846*direct);
  }
  if(fyTime.w==1.0){pigment=vec3(dust);}
  if(fyTime.w==2.0){pigment=vec3(base,.03,.35*light);}
  if(fyTime.w==3.0){pigment=vec3(.5)+billows.xyz;}
  if(fyTime.w==4.0){pigment=vec3(light);}
  if(fyTime.w==5.0){pigment=vec3(.06,.41,.69);dust=.24;}
  return vec4(pigment,1.0-exp(-dust*thickness*detail.y*1.74*fyTime.y));
`
// A host with an opaque depth texture can draw the *rear* surface of
// each volume once. Recover the front point on this same view ray, clip
// the far limit to the first opaque receiver, then march towards it.
// The ray is in the inverse, sheared port frame. This works from inside
// too, and never requires a sample from the active render attachment.
function chord(kind,kernel,integrate,count){
  const dense=count>=38
  // Ash covers an entire valley. Keep optical spacing constant in
  // multiples of the current's width. Tying the interval to the far box
  // face produces visible bands as the camera descends over the trees.
  const ashPitch=count>73?'.0109':count<34?'.0279':'.0172'
  const steps=kind==='ash'?(count>73?831:count<34?368:633):kind==='front'?(dense?60:39):kind==='arc'?28:
    kind==='wood'||kind==='jet'||kind==='magic'?(dense?118:76):dense?128:86
  const transfer=kernel.replaceAll('localPos.', 'atCell.')
    .replaceAll('detail.x','localPos.w').replaceAll('detail.y','detail.w')
    .replace('return vec4(','vec4 transfer=vec4(')
  return `
  float eyeLength=max(.00001,length(detail.xyz));
  vec3 rayStep=-detail.xyz/eyeLength;
  vec3 q=localPos.xyz+vec3(.5,.0,.5);
  vec3 way=step(vec3(.0),rayStep);
  vec3 hit=mix(q,vec3(1.0)-q,way)/max(abs(rayStep),vec3(.0000001));
  float span=min(hit.x,min(hit.y,hit.z));
  float nearClip=fyClip.x;
  float farClip=fyClip.y;
  float receiver=nearClip/(1.0-fyDepth.x*(1.0-nearClip/farClip));
  float scale=eyeLength/max(.000001,fyDepth.y);
  if(fyEye.w>.5){
    receiver=mix(nearClip,farClip,fyDepth.x);
    scale=eyeLength;
  }
  float lost=max(.0,(fyDepth.y-receiver)*scale);
  span=min(span,(fyDepth.y-nearClip)*scale);
  float travel=span-lost;
  if(travel<.00002){return vec4(.0);}
  vec3 entrance=localPos.xyz+span*rayStep;
  vec3 direction=-rayStep;
  // Skip the empty corners of the proxy. The effect masks already go to
  // zero at the outer edge, except for the slice diagnostic.
  float a=dot(direction.xz,direction.xz);
  if(${kind==='ash'?'false':'true'} && a>.000001 && fyTime.w!=5.0){
    float b=dot(entrance.xz,direction.xz);
    float disc=b*b-a*(dot(entrance.xz,entrance.xz)-.25);
    if(disc<=.0){return vec4(.0);}
    float skip=max(.0,(-b-sqrt(disc))/a);
    travel=min(travel,(-b+sqrt(disc))/a)-skip;
    if(travel<.00002){return vec4(.0);}
    entrance=entrance+direction*skip;
  }
  vec3 integrated=vec3(.0);
  float transmit=1.0;
  float segment=${kind==='ash'?`max(span/${steps}.0,${ashPitch}/length(rayStep*fySpan.xyz))`:`travel/${steps}.0`};
  ${kind==='ash'?'float fromEye=.0;':''}
  float opticalStep=segment*fyTime.z;
  ${integrate?'vec4 prev=vec4(.0);':''}
  for(int i=0;i<${integrate?steps+1:steps};i++){
    ${kind==='ash'?`
    if(fromEye>=travel){break;}
    float lastStep=min(travel-fromEye,segment);
    vec3 atCell=entrance+direction*(fromEye+.5*lastStep);
    opticalStep=lastStep*fyTime.z;
    fromEye=fromEye+segment;`:`
    vec3 atCell=entrance+direction*(segment*(float(i)+${integrate?'0.0':'.5'}));`}
    ${transfer}
    ${kind==='ash'?'if(field.r<.0003){fromEye=fromEye+segment*4.0;}':''}
    integrated=integrated+transfer.rgb*(transmit*transfer.a);
    transmit=transmit*(1.0-transfer.a);
    if(transmit<.004){break;}
  }
  return vec4(integrated/max(.00001,1.0-transmit),1.0-transmit);
  `
}

// Keep the outer geometry depth-tested against the scene. Within a slab,
// integrate along the actual camera ray. Thin silhouettes seen obliquely
// then remain continuous without accumulating a temporal ghost trail.
export function flameBody(kind,samples=1,chordCount=0) {
  const swing=kind==='wood'||kind==='front'||kind==='wick'?
    '  xz=xz-fyZ.xy*(h*(1.0-h));\n':''
  const source=kind==='ash'?ash:common+swing+({wood,front,wick,gas,jet,magic,arc})[kind]+finish(kind)
  const kernel=source.replaceAll('fyTime.z','opticalStep')
  const ray='vec3 rayStep=vec3(localPos.w,detail.zw); float opticalStep=fyTime.z*min(1.73,length(rayStep));'
  const integrate=kind==='wood'||kind==='jet'||kind==='magic'
  if(chordCount)return chord(kind,kernel,integrate,chordCount)
  if(samples===1&&!integrate)return ray+kernel
  const body=kernel.replaceAll('localPos.', 'atCell.').replace('return vec4(','vec4 transfer=vec4(')
  return `
  ${ray}
  vec3 direction=rayStep*fyZ.w;
  vec3 integrated=vec3(0.0);
  float opacity=0.0;
  ${integrate?'vec4 prev=vec4(0.0);':''}
  for(int i=0;i<${integrate?samples+1:samples};i++){
    vec3 atCell=localPos.xyz+direction*((float(i)+${integrate?'0.0':'.5'})/${samples}.0-.5);
    ${integrate?'':'if(atCell.y<0.0 || atCell.y>1.0 || dot(atCell.xz,atCell.xz)>'+(kind==='ash'?'.512':'.272')+'){continue;}'}
    ${body}
    integrated=mix(integrated,transfer.rgb,transfer.a);
    opacity=opacity+(1.0-opacity)*transfer.a;
  }
  return vec4(integrated/max(.00001,opacity),opacity);
  `
}
