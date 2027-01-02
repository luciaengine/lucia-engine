// The same advected fracture field opens glowing seams, displaces the
// crust normal and controls roughness. The current stalls as the pool
// freezes. Geological relief remains in the stationary object frame.
export const lavaShader=`
  vec3 p = localPos.xyz;
  float stream = detail.x;
  float flow = fyLava.x;
  float heat = fyLava.y;
  float liquid = fyLava.z;
  float crust = fyLava.w;
  float salt = fySite.x;
  float siteScale = fySite.y;
  float debug = fySite.w;
  vec2 ground = p.xz / siteScale;

  float cracked=0.0;
  float crown=0.0;
  float sink=0.0;
  // Trace backwards through the rising cell, turn into a returning
  // eddy, then tear a hole in the plate as the cap collapses.
  vec2 convection=ground+vec2(sin(flow*.726+ground.y*.91),cos(flow*.59+ground.x*1.24))*.247;
  for(int i=0;i<3;i++){
    float turn=2.0943951*float(i)+.48;
    vec2 fromVent=ground-vec2(cos(turn)*1.42,sin(turn)*1.27);
    float u=fyJets[i];
    float radius=length(fromVent);
    float r2=dot(fromVent,fromVent);
    float rise=smoothstep(.04,.44,u)*(1.0-smoothstep(.46,.79,u));
    float wash=smoothstep(.431,.521,u)*(1.0-smoothstep(.55,.938,u));
    float drift=radius-(u-.442)*2.39;
    float hoop=exp(-19.0*drift*drift)*wash;
    float bulge=exp(-r2*1.31)*rise;
    vec2 twist=vec2(-fromVent.y,fromVent.x);
    float roll=sin(6.2831853*u+turn*.47)*.34;
    convection=convection-fromVent*(.593*bulge+.326*hoop)+twist*exp(-r2*.75)*roll;
    cracked=cracked+hoop*.697+bulge*.384;
    crown=crown+exp(-r2*3.67)*wash;
    sink=sink+exp(-r2*9.16)*smoothstep(.504,.59,u)*(1.0-smoothstep(.597,.761,u));
  }
  // A slow circulating skin is pulled apart locally by the three vents.
  // Advect coarse and fine channels with that skin, including its glints.
  float turnSkin=.158*flow;
  vec2 sheet=vec2(dot(convection,vec2(cos(turnSkin),sin(turnSkin))),
    dot(convection,vec2(-sin(turnSkin),cos(turnSkin))));
  vec3 coord=vec3(sheet*vec2(.121,.108),salt+flow*.019);
  vec4 curl=fieldAt(coord,.0)-vec4(.5);
  vec3 foldCoord=coord*1.94+curl.zxy*.213;
  vec4 plates=fieldAt(foldCoord,.0)-vec4(.5);
  vec4 ridges=fieldAt(foldCoord*2.35+plates.yzx*.167,.0)-vec4(.5);
  vec4 fine=fieldAt(foldCoord*7.42+ridges.xwz*.368,.0)-vec4(.5);
  vec4 ash=fieldAt(foldCoord*25.8+fine.xyz*.28,.0)-vec4(.5);
  vec3 vx=dFdx(p);
  vec3 vy=dFdy(p);
  float footprint=max(.0001,max(length(vx),length(vy))/siteScale);
  float sharp=1.0-smoothstep(.002,.021,footprint);
  float bands=1.0-smoothstep(.011,.074,footprint);
  float waterline=stream+.051*ridges.g+.073*plates.r+.032*fine.z*bands;
  float shape=smoothstep(.091,.314,waterline);
  float coast=1.0-smoothstep(.147,.827,waterline);
  float contact=1.0-smoothstep(.048,.19,abs(waterline-.139));
  float rise=clamp(.801*crown+.575*cracked-.374*sink,.0,1.0);
  float slips=abs(curl.b*.978-plates.g*.81+ridges.b*.317+fine.y*.209*bands+ash.r*.045*sharp);
  float split=1.0-smoothstep(.014,.106,slips);
  float fold=abs(plates.r*.74+.48*curl.r-.268*ridges.g-.119*fine.z*bands-.037*ash.z*sharp);
  float trace=1.0-smoothstep(.002,.036+footprint*.157,fold);
  float ripple=abs(.69*ridges.x+.713*fine.y+.19*ash.w*sharp);
  float fineLine=1.0-smoothstep(.0,.049,ripple);
  float weak=split*(.601+.399*smoothstep(-.17,.23,plates.w+.33*ridges.w));
  // Thin, torn film over a glowing liquid base. Thicker rafts survive
  // a pressure pulse. Their tips close earlier than their channels.
  float mass=.057+.992*curl.g+.765*plates.z+.328*ridges.w+.139*fine.r*bands+.057*ash.w*sharp;
  float shelf=mass-.097*split-.217*rise+.144*coast;
  float rough=smoothstep(.041,.20,abs(.533*plates.a+.678*ridges.b+.419*fine.y*bands+.166*ash.x*sharp));
  float scum=smoothstep(-.021,.116,.374*curl.x-.521*plates.g+.432*ridges.g+.581*fine.z*bands+.252*ash.r*sharp);
  float islands=clamp(.796*rough*scum+.223*fineLine*rough,.0,1.0)*bands;
  float freeze=.287*crust+(1.0-liquid)*.178;
  float cap=smoothstep(-.243,.167,shelf+freeze+.118*islands);
  float torn=.465*trace+.216*fineLine*bands+.513*weak;
  float shear=clamp(.828*torn+.233*contact,.0,1.0);
  float peel=clamp(.591*islands+.367*cap*rough+.11*scum,.0,.946);
  float lead=smoothstep(-.082,.041,.832*plates.g+.691*curl.b-.433*ridges.w+.169*fine.x*bands);
  float scar=abs(.932*plates.y+.82*curl.b-.463*ridges.w+.059*fine.x*bands);
  float seam=1.0-smoothstep(.008,.045+.141*footprint,scar);
  float flake=smoothstep(.029,.193,scar)*lead;
  float cracks=clamp(shear*(.41+liquid*.36)+rise*liquid*.38+.397*seam,.0,1.0);
  float fresh=clamp(1.0-cap+.601*rise*liquid+.193*weak+.131*contact,.0,1.0);
  float fluid=clamp(.032+.919*fresh+.616*cracks,.0,1.0)*(1.0-.539*peel)*(1.0-.43*flake);
  float red=smoothstep(.087,.684,heat);
  float ochre=smoothstep(.29,.963,heat);
  float glow=shape*fluid*red*(1.0-.247*crust);
  float bright=clamp(.192+.279*fresh+.473*curl.b-.511*plates.a+.64*ridges.b+.331*fine.y*bands+
    .263*ash.x*sharp+.268*weak+.163*trace+.235*seam+.489*rise-.416*peel-.151*sink,.0,1.0);
  vec3 molten=mix(vec3(1.337,.011,.0008),vec3(3.683,.209,.009),smoothstep(.085,.629,bright));
  molten=mix(molten,vec3(7.29,1.976,.139),pow(smoothstep(.44,.983,bright),1.82));
  float warmth=glow*glow;
  vec3 emission=molten*vec3(1.0,ochre*(.287+.713*glow),liquid)*warmth;
  // Rock stays fixed in world space. A dark contact undercut separates
  // the glass on the lip from its softly lit faces higher on the shore.
  vec3 wallPos=p/siteScale*vec3(.143,.174,.141)+vec3(1.4,salt,.19);
  vec4 cliff=fieldAt(wallPos,.0)-vec4(.5);
  vec4 scoria=fieldAt(wallPos*3.727+cliff.xyz*.16,.0)-vec4(.5);
  vec4 chip=fieldAt(wallPos*12.297+scoria.xyz*.217,.0)-vec4(.5);
  vec4 cinder=fieldAt(wallPos*44.84+scoria.xzy*.38,.0)-vec4(.5);
  float fault=abs(cliff.y+.521*scoria.x+.167*chip.z*bands+.045*cinder.x*sharp);
  float block=smoothstep(.021,.182,fault);
  float stone=cliff.w*.044+scoria.z*.061+chip.y*.012*bands+cinder.z*.0025*sharp+block*.021;
  float skin=.021*curl.z+.037*plates.z+.012*ridges.w+.003*fine.r*bands;
  float relief=mix(stone,skin,shape);
  float dx=dFdx(relief);
  float dy=dFdy(relief);
  vec3 baseN=normalize(vec3(detail.z,1.0,detail.w));
  vec3 bx=cross(vy,baseN);
  vec3 by=cross(baseN,vx);
  float det=dot(vx,bx);
  vec3 grad=(bx*dx+by*dy)*(sign(det)*siteScale/max(abs(det),.00000000001));
  vec3 tilt=vec3(ridges.y+fine.y*.729*bands,.0,ridges.w+fine.w*.746*bands);
  vec3 n=normalize(baseN-grad*mix(.591+.152*sharp,.324,shape)+tilt*shape*mix(.45,1.06,cap)*bands);
  vec3 eye=normalize(fyEye.xyz-p*fyEye.w);
  vec3 sun=normalize(vec3(-.72,.383,-.41));
  float diffuse=max(.0,dot(n,sun));
  float glint=pow(max(.0,dot(n,normalize(sun+eye))),17.0);
  float soot=max(.12,.55+cliff.g*.766+scoria.r*.411+chip.x*.337*bands+cinder.y*.251*sharp);
  float ashColor=mix(soot*(.416+.584*block),.239+.236*cap-.113*flake+.498*ridges.y+.411*fine.w*bands,shape);
  vec3 rock=(vec3(.009,.011,.022)+vec3(.056,.067,.097)*diffuse)*ashColor;
  rock=rock+vec3(.099,.112,.156)*glint*(.246+.558*shape)*ashColor;
  vec3 aim=normalize(vec3(.12,.49,-.138)-p/siteScale);
  float facing=max(.0,dot(aim,normalize(mix(baseN,n,.384))));
  float shade=(.079+.921*detail.y)*(.63+.37*block+chip.x*.322*bands);
  float edge=smoothstep(-2.01,.31,stream);
  float flicker=.76+.162*cliff.w+.213*curl.y+.116*sin(flow*2.35+ground.y+ground.x*1.656)+(fyJets.w-.29)*.57;
  float spill=edge*red*(1.0-.914*crust)*flicker;
  float scatter=mix((.091+facing*.873)*shade,(.044+.292*cracks+.191*rise)*(.65+.44*rough),shape);
  float spec=pow(max(.0,dot(n,normalize(aim+eye))),13.1);
  rock=rock+vec3(.367,.042,.006)*spill*(scatter+.41*spec*shade);
  vec3 average=normalize(baseN+.428*n);
  float grazing=1.0-clamp(dot(average,eye),.0,1.0);
  vec3 sheen=vec3(.052,.064,.079)*pow(grazing,3.8)*shape*(.236+.591*cap+.294*islands+.477*flake);
  vec3 color=rock*(1.0-.743*glow)+emission+sheen;
  float haze=smoothstep(8.0,24.0,distance(fyEye.xyz,p)/siteScale);
  color=mix(color,vec3(.014,.012,.02)+vec3(.081,.017,.007)*red,haze*.31*fyEye.w);
  if(debug==1.0){color=vec3(shape,fresh,cracks);}
  if(debug==2.0){color=vec3(heat*glow,heat*fluid*fluid,crust);}
  if(debug==3.0){color=vec3(.5+curl.r,.5+plates.g,.5+fine.b);}
  if(debug==4.0){color=n*.5+vec3(.5);}
  if(debug==5.0){color=vec3(crust,liquid,clamp(stream,0.0,1.0));}
  return vec4(color,1.0);
`
