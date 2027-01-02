import { Color } from 'three'
import { signs, paintOf } from '../geometry.js'
import { TAU, mix, path, limit, smooth, rnd, noise, curve } from '../skin.js'
import { tone, sheet, cord, hemp } from '../craft.js'
import { arc, flow, dressed, spun, loft, slab, pad, band, pleat, spiral, quads, lettering, stitches, rod, wire, ring, placed, crispCuts } from '../still.js'

const {sin,cos,abs,PI,hypot,exp}=Math,brass=0xb8934e,iron=0x3d3e40,cotton=0xd9d2bf
const quiet={wear:0,dirt:0},polished={wear:.14,dirt:.10}

const emitters={
  corkJacket(w,b,m) {
    const canvas=tone(w,1,[0xd8cfb8,0xcfc4a6]),[bx,by,bz]=m.block,cols=[-.140,.140],yb=.036,yf=.106,n=w.detail(26,14,8),o={wear:0,dirt:(x,y)=>.10+.18*exp(-y/.03)}
    const pillow=k=>([x,y,z],u,v)=>[x,y*(1+.10*noise(u,v,7,5,w.seed+k)-.10*exp(-((x/bx)**2+(z/bz)**2)*9)*0),z]
    for (const [k,y0] of [['back',yb],['front',yf]]) {
      cols.forEach((x,i)=>m.rows.forEach((z,j)=>{
        const dy=k==='front'?.003*(rnd(w.seed,i*3+j)-.5):0
        pad(w,k+'.cork.'+i+'.'+j,'cloth',canvas,[x,y0+dy,z],[bx,by*.99,bz],{edge:.30,flat:.46,n:w.detail(34,20,10),m:w.detail(16,10,6),shape:pillow(i*7+j+(k==='front'?30:0)),light:([px,py,pz])=>.86+.16*limit(.5+py/by*.5)-.10*exp(-(1-Math.max(abs(px)/bx,abs(pz)/bz))/.06),...o})
        // Seams beside every pocket.
        if (w.lod==='near'&&k==='front') quads(w,'seam.'+i+'.'+j,'cloth',0x9d9177,signs.flatMap(s=>stitches([[x+s*(bx-.012),y0+by*.80,z-bz*.72],[x+s*(bx-.012),y0+by*.80,z+bz*.72]],[0,1,0],{pitch:.010,width:.0013})))
      }))
      // Canvas that carries the pockets and closes the gaps.
      for (const s of k==='front'?signs:[0]) sheet(w,k+'.canvas.'+s,canvas,w.detail(20,10,4),w.detail(24,12,5),(u,v)=>{
        const x=mix(-.236,.236,u),z=mix(m.rows[0]-bz+.02,m.rows[2]+bz-.018,v)
        return [s<0?-mix(.236,.045,u):s>0?mix(.045,.236,u):x,y0-(k==='front'?.012:.010)+.003*sin(z*40+x*9),z]
      },{size:[.24,.5],light:()=>.74,...o})
    }
    // Shoulder yokes run from the back over the fold to the front.
    for (const s of signs) {
      const fold=curve([[.030,m.rows[0]-bz+.03,0],[.022,-.205,0],[.036,-.262,0],[.072,-.288,0],[.108,-.262,0],[.124,-.205,0],[.112,m.rows[0]-bz+.03,0]],w.detail(30,16,9)).map(([y,z])=>[z,y])
      band(w,'yoke.'+s,'cloth',canvas,fold,.011,[-.056,.056],{nz:w.detail(8,4,2),light:(t,q)=>.94-.10*abs(2*q-1)**6,warp:([z,y,x])=>[s*.150+x+(s*.018)*smooth(-.20,-.28,z),y+.004*sin(x*60),z],...o})
      if (w.lod==='near') for (const q of signs) quads(w,'yoke.seam.'+s+'.'+q,'cloth',0x9d9177,stitches(path(8,t=>{const i=Math.round(mix(.62,.95,t)*(fold.length-1)),[z,y]=fold[i];return [s*.150+q*.046+(s*.018)*smooth(-.20,-.28,z),y+.0068+.004*sin(q*.046*60),z]}),[0,.95,-.25],{pitch:.010,width:.0013}))
    }
    // White tapes tie the front and go round the body.
    const flat=t=>[.0009,.0090]
    for (const [j,z] of [[0,.010],[1,.180]]) {
      wire(w,'tape.'+j,'cloth',0xe9e4d6,[[-.262,.103,z],[-.18,.112,z],[-.06,.110,z],[0,.121,z],[.06,.110,z],[.18,.112,z],[.262,.103,z]],flat,{steps:w.detail(26,14,7),n:w.detail(6,5,4),normal:[0,1,0],...quiet})
      if (w.lod==='far') continue
      for (const s of signs) {
        wire(w,'bow.'+j+'.'+s,'cloth',0xe9e4d6,[[0,.123,z],[s*.030,.136,z+.006],[s*.056,.128,z+.014],[s*.036,.124,z+.018],[s*.004,.126,z+.004]],flat,{steps:w.detail(16,9,5),n:5,normal:[0,1,0],...quiet})
        wire(w,'end.'+j+'.'+s,'cloth',0xe9e4d6,[[0,.125,z],[s*.012,.122,z+.034],[s*.030,.118,z+.060],[s*.038,.112,z+.085]],flat,{steps:w.detail(12,7,4),n:5,normal:[0,1,0],...quiet})
      }
      pad(w,'tie.'+j,'cloth',0xe4decd,[0,.126,z+.003],[.0085,.0055,.0095],{edge:.8,n:w.detail(12,8,5),...quiet})
    }
    for (const s of signs) wire(w,'side.'+s,'cloth',0xe9e4d6,[[s*.255,.040,.180],[s*.274,.050,.182],[s*.280,.072,.181],[s*.274,.092,.180],[s*.256,.103,.180]],flat,{steps:w.detail(10,6,4),n:5,normal:[1,0,0],...quiet})
  },
  ringBuoy(w,b,m) {
    const R=m.radius,r=m.tube,color=new Color(paintOf(b.plan)),white=new Color(0xe9e6dc),half=.20,n=w.detail(112,56,28),k=w.detail(24,14,8)
    const at=q=>((q*4+.5)%1+1)%1-.5,edges=[0]
    for (let i=0;i<4;i++) {const c=i/4,h=half/TAU*1.55;edges.push(...i?[c-h,c+h]:[c+h])}
    edges.push(1-half/TAU*1.55,1);edges.sort((a,c)=>a-c)
    const cuts=crispCuts(edges,Math.max(2,Math.round(n/9)))
    w.skin('ring','lacquer',0xffffff,cuts.length-1,k,(_,v,i)=>{
      const u=cuts[i],a=u*TAU,g=v*TAU,left=cuts[i-1],mid=left===u?u+1e-4:left===undefined?u:u-1e-4,isBand=abs(at(mid))<half/TAU*1.55*4*.999
      const seam=1-.05*exp(-(((abs(at(u))-half/TAU*6.2)/.02)**2)),swell=r*(1+.012*sin(a*9+w.seed)*sin(g*2))*(isBand?1.012:1)
      const q=R+swell*cos(g),y=r+swell*.985*sin(g)
      return [q*sin(a),Math.max(0,y),q*cos(a),a*R/.28,g*r/.28,seam*(.93+.07*sin(g)),0,isBand?color:white]
    },{seam:true,loop:true,reverse:false,wear:.06,dirt:(x,y)=>.08+.3*exp(-y/.03)})
    // Grab line, seized under four canvas beckets and slack between them.
    const line=path(w.detail(120,60,28),t=>{const a=t*TAU,s=abs(sin(2*a)),q=R+r+.006+.038*s**1.3+.003*sin(a*7+w.seed);return [q*sin(a),r*(1-.80*s**.8)-.0008+.0030*s,q*cos(a)]})
    cord(w,'line',line,.0062,{closed:true,color:0xcdbf9a,lay:.03,n:w.detail(8,6,4),...quiet})
    for (let i=0;i<4;i++) {
      const a=i*PI/2
      placed(w,[0,0,0],[0,a,0],()=>{
        for (const e of w.lod==='far'?[0]:[-1,1]) w.sweep('becket.'+i+'.'+e,'cloth',0xd9d2bf,path(w.detail(22,12,8),t=>{const g=mix(-1.1,1.1,t),q=r*1.03+(abs(g)<.3?.0105*cos(g/.3*PI/2):0);return [e*.034,r+q*sin(g),R+q*cos(g)]}),[.0016,.0085],{normal:[0,1,0],n:w.detail(6,5,4),...quiet})
      })
    }
  },
  handLantern(w,b,m) {
    const metal=tone(w,19,[brass,0x987143,0xb78242]),n=w.detail(48,26,14),o=polished
    spun(w,'font','brass',metal,[[0,.004],[.060,.004],[.076,0],[.080,.003],[.081,.010],[.074,.016],[.0745,.046],[.066,.058],[.036,.064],[.034,.072],[.046,.074],[.046,.078],[0,.079]],{n,...o,dirt:(x,y)=>.1+.35*exp(-y/.012)})
    for (const y of [.024,.040]) ring(w,'bead.'+y,'brass',metal,[0,y,0],.0745,.0014,{n,sides:w.detail(6,5,4),...o})
    if (b.near) for (const s of signs) {
      ring(w,'lid.roll.'+s,'brass',metal,[0,.242+s*.002,0],.052,.0012,{n,...o})
    }
    // Filler cap and wick wheel.
    spun(w,'filler','brass',metal,[[.0105,.050],[.0105,.0665],[.0085,.069],[0,.069]],{at:[.052,0,.0],n:w.detail(20,12,7),...o,light:u=>.9+.1*cos(u*TAU*16)})
    rod(w,'spindle','brass',metal,[0,.0715,.030],[0,.0715,.066],.0018,{n:w.detail(8,6,4)})
    spun(w,'wheel','brass',metal,[[0,.064],[.0085,.0645],[.0085,.0685],[0,.069]],{axis:'z',at:[0,.0715,0],n:w.detail(24,14,8),light:u=>.85+.15*cos(u*TAU*20)})
    spun(w,'burner','brass',0xa07c3c,[[.020,.078],[.022,.088],[.014,.100],[.006,.104],[.0048,.104],[.0048,.100]],{n:w.detail(28,16,9),light:(u,r,y)=>y>.084&&y<.097&&cos(u*TAU*12)>.3?.45:1,...o})
    b.box('wick','cloth',[0,.106,0],[.010,.010,.0022],{color:0xd8cba8,radius:.0004})
    if (w.lod!=='far') b.box('wick.char','cloth',[0,.1105,0],[.0098,.004,.0024],{color:0x1d1916,radius:.0004})
    // Blown globe between two seats.
    const glass=[[.044,.078],[.053,.092],[.061,.120],[.061,.142],[.052,.175],[.040,.200],[.037,.206]],globe=flow(glass,w.detail(22,12,6))
    spun(w,'globe','window',0xdde6e2,globe,{n,...quiet})
    spun(w,'globe.in','window',0xdde6e2,globe.map(([r,y])=>[r-.0018,y]).reverse(),{n,...quiet})
    // Cap with a ring of vents, gallery and finial.
    spun(w,'cap','brass',metal,[[.036,.200],[.046,.202],[.047,.210],[.040,.213],[.040,.236],[.052,.240],[.0525,.244],[.030,.262],[.014,.268],[.012,.276],[.006,.281],[0,.282]],{n,...o})
    if (w.lod!=='far') for (let i=0;i<w.detail(16,10,0);i++) {const a=i/w.detail(16,10,1)*TAU;placed(w,[.03948*sin(a),.2245,.03948*cos(a)],[0,a,0],()=>slabDisc(w,'vent.'+i,0x17130f,.0042,true))}
    // Guard: four bowed wires and two hoops.
    for (let i=0;i<4;i++) {const a=(i+.5)*PI/2;wire(w,'guard.'+i,'brass',metal,[[.070,.054,0],[.0755,.090,0],[.0765,.135,0],[.068,.180,0],[.045,.206,0]].map(([r,y])=>[r*sin(a),y,r*cos(a)]),.0016,{steps:w.detail(16,9,5),n:w.detail(7,5,4),...o})}
    for (const [y,r] of [[.105,.0763],[.160,.0728]]) ring(w,'hoop.'+y,'brass',metal,[0,y,0],r,.0015,{n,sides:w.detail(7,5,4),...o})
    for (const s of signs) {b.rod('lug.'+s,'brass',[s*.040,m.pivot-.028,0],[s*.060,m.pivot,0],.0028,{color:metal,n:b.detail(8,6,4)});b.ball('pin.'+s,'brass',[s*.061,m.pivot,0],[.0045,.0045,.0045],{color:metal,n:b.detail(12,8,6)})}
    w.rig='bail'
    wire(w,'bail','brass',metal,[[-.062,0,0],[-.070,.030,0],[-.066,.090,0],[-.042,.140,0],[0,m.rise,0],[.042,.140,0],[.066,.090,0],[.070,.030,0],[.062,0,0]],.0021,{steps:w.detail(44,22,12),n:w.detail(8,6,4),...o})
    w.sweep('grip','wood',0x3a281c,arc(0,.081,.077,PI*.34,PI*.66,w.detail(14,8,4)).map(p=>[...p,0]),t=>.0068*(1-.35*(2*t-1)**4),{n:w.detail(14,8,5),wear:.2})
  },
  binoculars(w,b,m) {
    const hide=0x1f1b19,metal=tone(w,1,[0x25262a,brass]),n=w.detail(40,22,12),leather={wear:(x,y)=>.10+.25*exp(-abs(y-.012)/.01),dirt:.06}
    for (const s of signs) {
      const x=s*m.gap,o={at:[x,0,0],n}
      spun(w,'object.'+s,'brass',metal,[[.0245,.004],[.0265,0],[.0288,.0005],[.0292,.004],[.0290,.014],[.0278,.016]],{...o,...polished})
      spun(w,'object.glass.'+s,'glass',0x33424a,[[0,.0075],[.0250,.0045]],{...o,...quiet})
      spun(w,'barrel.'+s,'paint',hide,flow([[.0278,.015],[.0268,.035],[.0225,.066],[.0190,.094]],w.detail(12,7,4)),{...o,...leather})
      spun(w,'neck.'+s,'brass',metal,[[.0190,.094],[.0200,.0945],[.0200,.099],[.0165,.100],[.0160,.103]],{...o,...polished})
      w.rig='eyes'
      spun(w,'draw.'+s,'brass',brass,[[.0145,.090],[.0145,.124]],{...o,...polished})
      spun(w,'eyecup.'+s,'rubber',0x181719,[[.0145,.122],[.0165,.124],[.0195,.136],[.0200,.142],[.0185,.1425],[.0120,.1385],[.0095,.137]],{...o,...quiet})
      spun(w,'eye.glass.'+s,'glass',0x2b3940,[[.0096,.137],[0,.1378]],{...o,...quiet})
      w.rig='fixed'
      b.rod('lug.'+s,'brass',[s*.050,.092,0],[s*.058,.092,0],.0028,{color:metal,n:b.detail(8,6,4)})
      ring(w,'eyelet.'+s,'brass',metal,[s*.0610,.0905,0],.0045,.0010,{axis:'z',n:w.detail(18,10,7),sides:w.detail(6,5,4)})
    }
    // Bridges, spindle and the milled wheel between the barrels.
    for (const [y,hx] of [[.022,.013],[.095,.018]]) loft(w,'bridge.'+y,'brass',metal,[[y,hx,.0085,.003],[y+.0045,hx,.0085,.003]],{...polished})
    rod(w,'spindle','brass',brass,[0,.024,0],[0,.124,0],.0042,{n:w.detail(14,9,6)})
    w.rig='eyes'
    loft(w,'bridge.eyes','brass',metal,[[.1175,.022,.0062,.003],[.1215,.022,.0062,.003]],polished)
    w.rig='wheel'
    spun(w,'focus','brass',metal,[[.004,-.0065],[.0105,-.0065],[.0118,-.0050],[.0118,.0050],[.0105,.0065],[.004,.0065]],{n:w.detail(60,24,10),light:u=>.70+.30*cos(u*TAU*30),...polished})
    w.rig='fixed'
    // Neck strap laid on the table.
    const strap=curve([[.0605,.086,.0],[.074,.050,.012],[.088,.006,.035],[.110,.0022,.085],[.070,.0022,.170],[-.02,.0022,.195],[-.110,.0022,.170],[-.165,.0022,.110],[-.150,.0022,.050],[-.100,.0040,.020],[-.074,.046,.006],[-.0605,.086,0]],w.detail(84,40,20))
    w.sweep('strap','paint',0x4a2f1e,strap,t=>[.0013,.0052],{normal:[0,1,0],n:w.detail(7,5,4),rest:true,wear:.25,dirt:.1})
    b.box('buckle','brass',[-.02,.0028,.1955],[.013,.0040,.017],{color:brass,radius:.001})
  },
  sextant(w,b,m) {
    const [px,py,pz]=m.pivot,R=m.arc,dark=tone(w,1,[0x26282b,0x2b2620]),lacq=polished,A=.60
    const P=(a,r,y=0)=>[px+r*sin(a),py+y,pz+r*cos(a)]
    // Limb, two radii and the pierced bracing of the frame.
    const limb=(id,name,color,r0,r1,y0,y1,a)=>{
      const n=w.detail(48,24,12),q=[[r0,y0],[r1,y0],[r1,y0],[r1,y1],[r1,y1],[r0,y1],[r0,y1],[r0,y0]]
      w.skin(id,name,color,n,7,(u,v,i,j)=>{const p=P(mix(-a,a,u),...q[j]);return [...p,u*2,j*.05,1]},lacq)
      for (const e of [0,1]) w.skin(id+'.end.'+e,name,color,1,1,(u,v)=>[...P(e?a:-a,mix(r0,r1,u),mix(y0,y1,v)),u,v,1],{reverse:e===1,...lacq})
    }
    limb('limb','brass',dark,R-.013,R+.007,-.006,.003,A+.05)
    limb('scale','brass',0xd2cfc3,R-.006,R+.0055,.003,.0036,A)
    if (w.lod!=='far') {
      const marks=[],k=w.lod==='near'?120:24
      for (let i=0;i<=k;i++) {const a=mix(.52,-.52,i/k),deg=i/k*120,l=deg%10===0?.0068:deg%5===0?.0048:.0030,h=.00013*(w.lod==='near'?1:2);marks.push([[a-h/R,R+.0052],[a+h/R,R+.0052],[a+h/R,R+.0052-l],[a-h/R,R+.0052-l]].map(([g,r])=>P(g,r,.0039)))}
      quads(w,'graduation','paint',0x1b1b1b,marks)
      if (w.lod==='near') quads(w,'figures','paint',0x1b1b1b,path(12,(_,i)=>lettering(String(i*10),.0030,{map:(x,y)=>P(mix(.52,-.52,i/12)+x/(R-.010),R-.0052-y,.0039),weight:.16})).flat())
    }
    for (const s of signs) w.sweep('radius.'+s,'brass',dark,[P(s*.10,-.004,-.0015),P(s*(A-.02),R-.006,-.0015)],[.0045,.0065],{normal:[0,1,0],n:w.detail(8,6,4),...lacq})
    for (const [i,[a,c]] of [[[-.52,.085],[.52,.085]],[[-.56,.150],[0,.093]],[[.56,.150],[0,.093]]].entries()) w.sweep('brace.'+i,'brass',dark,[P(...a,-.0015),P(...c,-.0015)],[.0040,.0045],{normal:[0,1,0],n:w.detail(8,6,4),...lacq})
    ring(w,'brace.ring','brass',dark,P(0,.093,-.0015),.022,.0042,{n:w.detail(36,20,12),sides:w.detail(8,6,4),...lacq})
    spun(w,'hub','brass',brass,[[0,-.010],[.013,-.010],[.014,-.008],[.014,.004],[.010,.0055],[0,.0055]],{at:[px,py,pz],n:w.detail(30,18,10),...lacq})
    // Legs and the pear-wood handle under the frame.
    for (const [i,[x,z]] of [[0,pz],[-.100,pz+R-.030],[.100,pz+R-.030]].entries()) spun(w,'leg.'+i,'brass',brass,[[0,0],[.0035,0],[.0048,.004],[.0030,.008],[.0030,py-.012],[.0045,py-.008],[.0045,py-.003]],{at:[x,0,z],n:w.detail(14,9,6),...lacq})
    wire(w,'handle','wood',tone(w,3,[0x6a3f22,0x3c281b]),[[.050,py-.026,-.052],[.050,py-.027,-.020],[.050,py-.027,.015],[.050,py-.026,.048]],t=>.0098*(.72+.30*sin(PI*t)**.7),{steps:w.detail(14,8,4),n:w.detail(16,10,6),wear:.25})
    for (const z of [-.050,.046]) rod(w,'handle.post.'+z,'brass',brass,[.050,py-.026,z],[.050+(z>0?0:-.004),py-.001,z],.0030,{n:w.detail(10,7,5)})
    // Telescope in its rising collar, looking across to the horizon glass.
    const ty=py+.030,tz=-.052
    spun(w,'scope','brass',brass,[[.0085,-.030],[.0125,-.030],[.0130,-.027],[.0118,-.022],[.0105,-.021],[.0105,.030],[.0116,.031],[.0116,.036],[.0088,.037],[.0088,.058],[.0112,.059],[.0118,.066],[.0100,.0675],[.0045,.0665]],{axis:'x',at:[.044,ty,tz],n:w.detail(28,16,9),...lacq})
    spun(w,'scope.lens','glass',0x38464c,[[0,-.0285],[.0087,-.0290]].reverse(),{axis:'x',at:[.044,ty,tz],n:w.detail(20,12,8),reverse:true,...quiet})
    spun(w,'scope.eye','glass',0x22292d,[[.0046,.0664],[0,.0660]],{axis:'x',at:[.044,ty,tz],n:w.detail(14,9,6),...quiet})
    ring(w,'collar','brass',dark,[.050,ty,tz],.0125,.0028,{axis:'x',n:w.detail(28,16,10),sides:w.detail(7,5,4),...lacq})
    rod(w,'collar.post','brass',dark,[.050,py-.002,tz],[.050,ty-.012,tz],.0038,{n:w.detail(10,7,5)})
    // Horizon glass, half silvered, and two sets of tinted shades.
    const plate=(id,x,z,turn,hw,y0,y1,color,slot='glass',back=true)=>placed(w,[x,0,z],[0,turn,0],()=>{
      if (back) loft(w,id+'.frame','brass',dark,[[y0-.003,hw+.0018,.0022,.0005,0,-.0014],[y1,hw+.0018,.0022,.0005,0,-.0014]],lacq)
      w.skin(id+'.glass',slot,color,1,1,(u,v)=>[mix(-hw,hw,u),mix(y0,y1-.001,v),back?.0012:0,u,v,1],quiet)
      if (!back) w.skin(id+'.glass.rear',slot,color,1,1,(u,v)=>[mix(hw,-hw,u),mix(y0,y1-.001,v),-.0012,u,v,1],quiet)
    })
    plate('horizon',-.062,tz,PI*.38,.0125,py+.004,py+.044,0xaebabd,'brass')
    const disc=(id,x,z,turn,color,y=py+.026)=>placed(w,[x,y,z],[0,turn,0],()=>{
      ring(w,id+'.rim','brass',dark,[0,0,0],.0118,.0015,{axis:'z',n:w.detail(26,14,8),sides:w.detail(6,5,4),...lacq})
      for (const e of signs) w.skin(id+'.glass.'+e,'glass',color,w.detail(20,12,8),1,(u,v)=>[.011*v*cos(u*TAU),.011*v*sin(u*TAU),e*.0008,u,v,1],{seam:true,centre:true,reverse:e>0,...quiet})
      rod(w,id+'.arm','brass',dark,[0,-.0125,0],[0,py-y,0],.0016,{n:w.detail(7,5,4)})
    })
    ;[0x7a3126,0x39523c,0x20242b].slice(0,w.detail(3,3,1)).forEach((c,i)=>{disc('shade.'+i,-.028+i*.0062,-.078+i*.0025,PI*.42,c);disc('horizon.shade.'+i,-.074-i*.0060,-.028+i*.004,PI*.22,c,py+.022)})
    for (const [i,[a,c]] of [[[-.030,-.050],[-.094,-.024]],[[-.012,-.080],[-.032,-.076]]].entries()) w.sweep('bracket.'+i,'brass',dark,[[a[0],py-.0015,a[1]],[c[0],py-.0015,c[1]]],[.0030,.0060],{normal:[0,1,0],n:w.detail(8,6,4),...lacq})
    w.rig='arm'
    w.sweep('index','brass',brass,[[0,.0062,-.012],[0,.0062,R-.022]],t=>[.0016,mix(.0115,.0080,t)],{normal:[0,1,0],n:w.detail(8,6,4),...lacq})
    slab(w,'vernier','brass',brass,[.021,.013],[.0040,.0066],{at:[0,R-.012],r:.003,ease:.0004,...lacq})
    slab(w,'vernier.scale','brass',0xd8d5ca,[.0165,.0030],[.0066,.0070],{at:[0,R-.0025],r:.0004,ease:0,...quiet})
    if (w.lod==='near') quads(w,'vernier.marks','paint',0x1b1b1b,path(20,t=>{const x=mix(-.0155,.0155,t);return [[x-.00012,.00725,R-.0002],[x+.00012,.00725,R-.0002],[x+.00012,.00725,R-.0040],[x-.00012,.00725,R-.0040]]}))
    slab(w,'clamp','brass',brass,[.010,.0058],[-.0085,.0062],{at:[0,R+.0135],r:.002,ease:.0008,...lacq})
    spun(w,'tangent','brass',brass,[[0,.010],[.0052,.0105],[.0058,.012],[.0058,.019],[.0052,.0205],[0,.021]],{axis:'x',at:[0,.000,R+.0135],n:w.detail(28,14,8),light:u=>.75+.25*cos(u*TAU*14),...lacq})
    // Index mirror over the pivot, folding magnifier over the vernier.
    loft(w,'mirror.foot','brass',brass,[[.0075,.017,.0075,.002],[.0098,.017,.0075,.002]],lacq)
    placed(w,[0,0,0],[0,.10,0],()=>{loft(w,'mirror.frame','brass',dark,[[.0098,.0165,.0022,.0004,0,-.002],[.047,.0165,.0022,.0004,0,-.002]],lacq);w.skin('mirror','brass',0xb9c4c6,1,1,(u,v)=>[mix(-.0150,.0150,u),mix(.0112,.0457,v),.0006,u,v,1],quiet)})
    if (w.lod!=='far') {
      wire(w,'lens.arm','brass',brass,[[.012,.007,R-.050],[.014,.022,R-.036],[.006,.032,R-.016]],.0013,{steps:w.detail(12,7,4),n:w.detail(7,5,4),...lacq})
      ring(w,'lens.rim','brass',brass,[0,.033,R-.007],.0090,.0014,{n:w.detail(26,15,9),sides:w.detail(6,5,4),...lacq})
      for (const e of signs) w.skin('lens.'+e,'window',0xdfe8e6,w.detail(24,14,8),1,(u,v)=>[.0085*v*sin(u*TAU),.033+e*.0014*(1-v),R-.007+.0085*v*cos(u*TAU),u,v,1],{seam:true,centre:true,reverse:e>0,...quiet})
    }
    w.rig='fixed'
  },
  chartSet(w,b,m) {
    const paper=new Color(0xe9dfc2),land=0xcdb98a,inkC=0x39352f,X0=-.318,q=.228,t=.0007,ripple=(x,z)=>.0008+.0022*smooth(.27,.335,x)*(.6+.4*sin(z*9+1))
    // The west end stays rolled up.
    const roll=spiral(.0295,.012,.0286,3.3,w.detail(76,40,22)).map(([x,y])=>[X0+x,y])
    const flat=path(w.detail(20,10,6),f=>{const x=mix(X0,.335,f);return [x,.0008]}).slice(1)
    band(w,'chart','paper',paper.getHex(),[...roll,...flat],t,[-q,q],{nz:w.detail(10,5,2),warp:([x,y,z])=>[x,y+(x>.0&&y<.002?ripple(x,z)-.0008:0),z],light:(s,v,e)=>e===0?.7:.97,...quiet})
    const y=(x,z)=>ripple(x,z)+t*.5+(w.lod==='near'?.00025:.0004),A=-.272,B=.325,C=.215,P=(x,z,l=0)=>[x,y(x,z)+l,z]
    const line=(a,c,h=.0003,l=0)=>{const d=[c[0]-a[0],c[1]-a[1]],L=hypot(...d)||1,n=[-d[1]/L*h,d[0]/L*h];return [P(a[0]+n[0],a[1]+n[1],l),P(c[0]+n[0],c[1]+n[1],l),P(c[0]-n[0],c[1]-n[1],l),P(a[0]-n[0],a[1]-n[1],l)]}
    // Coast: land fills the north-west and an island lies off it.
    const coast=f=>[mix(A+.005,.150,f),mix(.105,-C+.005,f**.75)+.020*sin(f*13+w.seed%7)+.009*sin(f*31+1)+.005*sin(f*67)],nc=w.detail(90,40,12)
    const cp=path(nc,coast).map(([x,z])=>[x,Math.min(C-.006,Math.max(-C+.006,z))])
    quads(w,'land','paper',land,cp.slice(1).map((c,i)=>{const a=cp[i];return [P(a[0],-C+.005),P(a[0],a[1]),P(c[0],c[1]),P(c[0],-C+.005)]}))
    const isle=path(w.detail(28,16,8),f=>{const a=f*TAU,r=.030*(1+.22*sin(3*a+1)+.12*sin(5*a));return [.205+r*1.3*cos(a),-.02+r*sin(a)]})
    quads(w,'isle','paper',land,isle.slice(1).map((c,i)=>{const a=isle[i];return [P(...c),P(...a),P(.205,-.02),P(.205,-.02)]}))
    const h=w.lod==='near'?.00030:.0006,ink=[...cp.slice(1).map((c,i)=>line(cp[i],c,h,.0001)),...isle.slice(1).map((c,i)=>line(isle[i],c,h,.0001))]
    for (const [d,g] of [[0,h],[.005,h*2.2]]) for (const [a,c] of [[[A+d,-C+d],[B-d,-C+d]],[[B-d,-C+d],[B-d,C-d]],[[B-d,C-d],[A+d,C-d]],[[A+d,C-d],[A+d,-C+d]]]) {const k=w.detail(8,4,2);for (let i=0;i<k;i++) ink.push(line([mix(a[0],c[0],i/k),mix(a[1],c[1],i/k)],[mix(a[0],c[0],(i+1)/k),mix(a[1],c[1],(i+1)/k)],g))}
    if (w.lod!=='far') {
      for (let i=1;i<5;i++) {const x=mix(A,B,i/5);for (let j=0;j<4;j++) ink.push(line([x,mix(-C+.005,C-.005,j/4)],[x,mix(-C+.005,C-.005,(j+1)/4)],h*.55))}
      for (let i=1;i<4;i++) {const z=mix(-C,C,i/4);for (let j=0;j<8;j++) ink.push(line([mix(A+.005,B-.005,j/8),z],[mix(A+.005,B-.005,(j+1)/8),z],h*.55))}
      // Compass rose with its thirty-two rays.
      const ox=-.185,oz=.150
      for (const r of [.030,.042]) for (let i=0;i<w.detail(40,20,1);i++) {const N=w.detail(40,20,1),a=i/N*TAU,c=(i+1)/N*TAU;ink.push(line([ox+r*cos(a),oz+r*sin(a)],[ox+r*cos(c),oz+r*sin(c)],h*.8))}
      for (let i=0;i<w.detail(72,16,0);i++) {const a=i/w.detail(72,16,1)*TAU;ink.push(line([ox+.042*cos(a),oz+.042*sin(a)],[ox+(i%3?.0395:.036)*cos(a),oz+(i%3?.0395:.036)*sin(a)],h*.6))}
      for (let i=0;i<8;i++) {const a=i*PI/4,L=i%2?.022:.034,g=i%2?.0030:.0044;ink.push([[ox,oz],[ox+g*cos(a+.785),oz+g*sin(a+.785)],[ox+L*cos(a),oz+L*sin(a)],[ox,oz]].map(p=>P(...p)))}
    }
    if (w.lod==='near') {
      // Soundings only where there is water.
      for (let i=0;i<150;i++) {
        const x=mix(A+.02,B-.02,rnd(w.seed,i*2+300)),z=mix(-C+.02,C-.02,rnd(w.seed,i*2+301)),f=limit((x-A-.005)/(.150-A-.005)),cz=x>.150?-1:coast(f)[1]
        if (z<cz+.016||hypot((x-.205)/1.3,z+.02)<.046||hypot(x+.185,z-.150)<.052||x>.055&&z>.150) continue
        ink.push(...lettering(String(2+Math.floor(60*rnd(w.seed,i+900))),.0040,{at:P(x,z),weight:.14}))
      }
      const land2=[]
      for (let i=0;i<26;i++) {const f=.10+.8*rnd(w.seed,i+50),[x,z]=coast(f),d=.012+.08*rnd(w.seed,i+80);if (z-d<-C+.012) continue;for (let k=0;k<7;k++) {const a=k/7*TAU;land2.push(line([x+.0022*cos(a),z-d+.0018*sin(a)],[x+.0050*cos(a),z-d+.0040*sin(a)],.00022))}}
      ink.push(...land2,...lettering('NORTH CHANNEL',.0085,{at:P(.19,.172),weight:.13,gap:2.2}),...lettering('SOUNDINGS IN FATHOMS',.0045,{at:P(.19,.188),weight:.13,gap:1.8}))
      // Pencilled course.
      quads(w,'course','paint',0x4a4d58,path(9,t=>line([mix(-.10,.27,t),mix(.165,.045,t)],[mix(-.10,.27,t+.108),mix(.165,.045,t+.108)],.00022,.0002)).slice(0,9))
    }
    quads(w,'engraving','paint',inkC,ink)
    // Parallel rulers of ebony on brass links.
    const [rx,ry,rz]=m.ruler,L=.30,W=.0155,wood=tone(w,1,[0x1f1a18,0x6b3f22]),ruler=(id,x,z)=>{
      slab(w,id,'wood',wood,[L/2,W],[-.0018,.0022],{at:[x,z],r:.001,ease:.0008,wear:.15,dirt:.05})
      for (const s of signs) spun(w,id+'.knob.'+s,'brass',brass,[[.0032,.0022],[.0028,.0050],[.0052,.0070],[.0052,.0085],[0,.0095]],{at:[x+s*.125,0,z],n:w.detail(16,10,6),...polished})
      if (w.lod==='near') quads(w,id+'.scale','brass',brass,path(60,t=>{const px=x+mix(-.145,.145,t),k=Math.round(t*60)%5?.0035:.0060,e=id==='ruler.free'?-1:1;return [[px-.0001,.0023,z+e*W*.96],[px+.0001,.0023,z+e*W*.96],[px+.0001,.0023,z+e*(W*.96-k)],[px-.0001,.0023,z+e*(W*.96-k)]].slice()}).map((g,i)=>id==='ruler.free'?g.reverse():g))
    }
    placed(w,[rx,ry,rz],[0,0,0],()=>ruler('ruler.fixed',.095,.0085))
    w.rig='ruler';ruler('ruler.free',.095,-.0085-.0085)
    for (const [i,rig] of ['link','linkB'].entries()) {
      w.rig=rig
      w.sweep('link.'+i,'brass',brass,[[-.005,.0031,0],[m.link+.005,.0031,0]],[.0008,.0052],{normal:[0,1,0],n:w.detail(8,6,4),...polished})
      for (const e of [0,1]) spun(w,'rivet.'+i+'.'+e,'brass',0x8d6f38,[[.0026,.0036],[.0022,.0047],[0,.0051]],{at:[e*m.link,0,0],n:w.detail(12,8,5)})
    }
    w.rig='fixed'
    // Brass dividers with steel points.
    const D=[.262,.0062,-.150]
    for (const s of signs) {
      const e=[D[0]+(s>0?.030:-.052),.0042,D[2]+(s>0?.118:.108)],k=[0,1,2].map(i=>mix(D[i],e[i],.56))
      w.sweep('divider.'+s,'brass',brass,[D,k],t=>[.0024,mix(.0050,.0032,t)],{normal:[0,1,0],n:w.detail(10,7,4),...polished})
      w.sweep('point.'+s,'steel',0x9ea1a0,[k,e],t=>mix(.0022,.0004,t),{n:w.detail(8,6,4)})
    }
    spun(w,'divider.joint','brass',brass,[[0,-.0035],[.0070,-.0032],[.0074,0],[.0070,.0032],[.0030,.0040],[.0026,.0062],[0,.0066]],{at:D,n:w.detail(24,14,8),...polished})
  },
  speakingTrumpet(w,b,m) {
    const metal=tone(w,1,[brass,0xc0a066]),n=w.detail(56,30,16),H=m.height
    const out=flow([[.0905,.0015],[.0760,.014],[.0560,.050],[.0400,.120],[.0290,.220],[.0200,.340],[.0150,.425]],w.detail(30,16,9)),inner=out.map(([r,y])=>[r-.0012,y+.0002])
    spun(w,'horn','brass',metal,out,{n,...polished})
    spun(w,'horn.in','brass',0x9c7a3c,inner.reverse(),{n,...polished,light:(u,r,y)=>mix(1,.45,limit(y/.1))})
    ring(w,'rim','brass',metal,[0,.0024,0],.0902,.0024,{n,sides:w.detail(8,6,4),...polished})
    for (const [y,r] of [[.120,.0400],[.300,.0230],[.420,.0152]]) spun(w,'band.'+y,'brass',metal,[[r-.0006,y-.006],[r+.0022,y-.004],[r+.0018,y+.003],[r-.0010,y+.005]],{n,...polished})
    spun(w,'mouth','brass',metal,[[.0148,.424],[.0160,.430],[.0250,.450],[.0285,.458],[.0275,H],[.0255,.4595],[.0110,.438],[.0100,.428]],{n,...polished})
    wire(w,'handle','brass',metal,[[.032,.190,0],[.052,.196,0],[.068,.216,0],[.072,.255,0],[.064,.292,0],[.044,.308,0],[.0225,.310,0]],t=>[.0030,.0062],{normal:[0,0,1],steps:w.detail(26,14,7),n:w.detail(10,7,5),...polished})
    for (const [x,y] of [[.0325,.190],[.0225,.310]]) pad(w,'foot.'+y,'brass',metal,[x,y,0],[.0040,.012,.0085],{edge:.8,n:w.detail(16,10,6),...polished})
    ring(w,'eye','brass',metal,[-.0305,.232,0],.0065,.0013,{axis:'z',n:w.detail(20,12,8),sides:w.detail(6,5,4),...polished})
  },
  boatswainsCall(w,b,m) {
    const metal=tone(w,1,[0xc4c3bb,0xb9b2a0]),z=-.045,y=.0098,n=w.detail(20,12,7),o=polished
    // Gun, bowl, keel and shackle, lying on the side.
    w.sweep('gun','brass',metal,curve([[.060,y-.0035,z+.004],[.030,y-.0025,z+.0005],[0,y,z-.001],[-.030,y+.0010,z-.002],[-.039,y+.0010,z-.004]],w.detail(26,14,7)),t=>mix(.0052,.0036,smooth(0,.8,t)),{n,...o})
    ring(w,'mouth','brass',metal,[.0600,y-.0035,z+.004],.0052,.0010,{axis:'x',n:w.detail(22,12,8),sides:w.detail(6,5,4),...o})
    spun(w,'bore','paint',0x15130f,[[.0042,0],[0,0]],{axis:'x',at:[.0607,y-.0035,z+.004],n:w.detail(16,10,7),...quiet})
    pad(w,'bowl','brass',metal,[-.0485,.0100,z-.001],[.0098,.0098,.0098],{edge:1,n:w.detail(28,16,9),...o})
    placed(w,[-.0444,.0193,z-.001],[-PI/2,.418,0],()=>slabDisc(w,'bowl.hole',0x15130f,.0026))
    slab(w,'keel','brass',metal,[.034,.0085],[y-.0032,y-.0014],{at:[-.004,z+.0125],r:.006,ease:.0004,...o})
    ring(w,'shackle','brass',metal,[.004,y-.0010,z+.0250],.0058,.0010,{n:w.detail(24,14,8),sides:w.detail(6,5,4),...o})
    // Plaited white lanyard in a loose loop.
    const r=.0026,line=curve([[.004,.0070,z+.0300],[.010,.0030,.004],[.040,r,.022],[.078,r,.052],[.070,r,.084],[.010,r,.096],[-.058,r,.088],[-.092,r,.054],[-.068,r,.020],[-.020,r,.008],[.002,.0050,z+.0300]],w.detail(90,44,22))
    cord(w,'lanyard',line,r,{color:0xe4dfd0,lay:.010,n:w.detail(8,6,4),...quiet})
    pad(w,'lanyard.knot','cloth',0xe4dfd0,[.0035,.0062,z+.0385],[.0050,.0050,.0080],{edge:1,n:w.detail(14,9,6),...quiet})
  },
  signalFlag(w,b,m) {
    const pal=[[0xe4dfd0,0x2f4a80],[0xc4a23c,0x26272a],[0xb23a32,0xe4dfd0],[0xe4dfd0,0xb23a32]][Math.floor(rnd(w.seed,1)*4)].map(c=>new Color(c)),L=m.layers,p=.0082,t=.0072,k=w.detail(5,3,2),X=.140
    const line=pleat(X,t/2,p,L,k),fine=[line[0]]
    for (let i=1;i<line.length;i++) {const a=line[i-1],c=line[i],n=hypot(c[0]-a[0],c[1]-a[1])>.05?w.detail(8,4,1):1;for (let j=1;j<=n;j++) fine.push([mix(a[0],c[0],j/n),mix(a[1],c[1],j/n)])}
    const q=.112,edge=.037,cuts=w.lod==='far'?undefined:crispCuts([0,(q-edge)/(2*q),(q+edge)/(2*q),1],w.detail(5,3,1))
    band(w,'flag','cloth',pal[0].getHex(),fine,t,[-q,q],{cuts,nz:2,...quiet,dirt:.08,light:(s,v,e)=>(e===0?.82:.95)+.03*sin(s*280),
      warp:([x,y,z])=>{const h=y/(L*p);return [x*(1+.018*sin(y*420+z*8)),Math.max(0,y+.0036*h*sin(x*21+z*13+w.seed)+.0020*h*sin(z*47)),z*(1+.016*sin(y*330+1))]},
      own:w.lod==='far'?()=>pal[0].clone().lerp(pal[1],.33):(s,z,e,i,j)=>abs(z+(j===undefined?0:(j%2&&0)))<edge-1e-5||(abs(abs(z)-edge)<1e-4&&j!==undefined&&(j===w.detail(5,3,1)+1||j===2*w.detail(5,3,1)+1))?pal[1]:pal[0]})
    // Roped heading with a wooden toggle and the tail for the next hoist.
    cord(w,'heading',curve([[-.146,.030,-.108],[-.150,.028,-.04],[-.149,.030,.04],[-.147,.030,.104]],w.detail(24,12,6)),.0048,{color:hemp,lay:.024,...quiet})
    const tail=curve([[-.147,.030,.104],[-.152,.020,.120],[-.160,.0050,.126],[-.170,.0048,.100],[-.168,.0048,.050],[-.172,.0048,.0],[-.166,.0048,-.05]],w.detail(30,16,9))
    cord(w,'tail',tail,.0042,{color:hemp,lay:.022,...quiet})
    cord(w,'toggle.loop',curve([[-.146,.030,-.108],[-.152,.030,-.118],[-.158,.030,-.110],[-.158,.030,-.088]],w.detail(14,8,5)),.0040,{color:hemp,lay:.020,...quiet})
    w.sweep('toggle','wood',tone(w,4,[0xa9824f,0x8c6539]),path(w.detail(14,8,5),f=>[-.158,mix(.004,.058,f),-.086]),f=>.0046+.0030*sin(PI*f)-.0022*exp(-(((f-.5)/.07)**2)),{n:w.detail(14,9,6),wear:.25})
  },
  deckMop(w,b,m) {
    const ash=tone(w,1,[0xb08f5f,0xa0804f]),n=w.detail(14,9,6),yarn=[0xd3c8ac,0xc3b797,0xb5aa8c]
    w.sweep('handle','wood',ash,path(w.detail(12,6,3),t=>[.003*sin(PI*t*1.4),mix(.150,m.top-.008,t),.002*sin(PI*t*2)]),t=>mix(.0148,.0132,t),{n,wear:.3,dirt:(x,y)=>.10+.3*exp(-abs(y-1.0)/.2)})
    pad(w,'handle.top','wood',ash,[.003*sin(PI*1.4),m.top-.012,0],[.0134,.012,.0134],{edge:1,n,...quiet})
    spun(w,'socket','steel',0x8b8d8b,[[.0165,.225],[.0175,.218],[.0230,.175],[.0400,.150],[.0415,.142],[.0385,.140]].reverse(),{n:w.detail(24,14,8),dirt:.4})
    if (w.lod!=='far') rod(w,'rivet','steel',0x6d6f6e,[-.0215,.198,0],[.0215,.198,0],.0032,{n:w.detail(8,6,4)})
    // Strands fall from the socket, spread over the deck and end in cut yarn.
    const count=w.detail(84,40,16),steps=w.detail(18,10,6)
    pad(w,'core','cloth',0xa59a7d,[0,.075,0],[.085,.074,.085],{edge:1,n:w.detail(24,14,8),...quiet,light:([x,y])=>.45+.3*limit(.5+y/.15)})
    for (let i=0;i<count;i++) {
      const ringNo=i%3,a=(i+.6*rnd(w.seed,i))/count*TAU*3.02,r0=.018+.007*ringNo,L=w.lod==='far'?.183:[.150,.172,.186][ringNo]*(.975+.025*rnd(w.seed,i+100)),da=.7*(rnd(w.seed,i+200)-.5),R=(w.lod==='near'?.0062:w.lod==='mid'?.0085:.0165),gy=R*(1-.1)+(2-ringNo)*R*.55,k=.055+.030*ringNo
      const pts=[[r0,.146,0],[k*.75,.128-.010*ringNo,.1],[k+.024,.078,.3],[k+.050,.030+gy*.5,.55],[mix(k+.05,L,.5),gy,.8],[L,gy,1]].map(([r,y,f])=>{const g=a+da*f;return [r*sin(g),y,r*cos(g)]})
      w.sweep('yarn.'+i,'cloth',yarn[i%3],curve(pts,steps),t=>R*(1-.25*(1-t)**4)*(t>.985?.7:1),{n:w.detail(6,5,4),lay:w.lod==='near'?.03:0,wear:0,dirt:(x,y)=>.15+.4*exp(-y/.025)})
    }
    if (w.lod==='near') for (const y of [.1335,.1395]) ring(w,'lashing.'+y,'cloth',hemp,[0,y,0],.0405,.0030,{n:30,sides:6,...quiet})
  },
  holystone(w,b,m) {
    const [x,h,z]=m.stone,stone=tone(w,1,[0xc6b48e,0xb8a888,0xcbbd9c]),[,py]=m.pivot,n=w.detail(14,9,6)
    const k=w.detail(30,16,8)
    // Worn sandstone: hollow flanks and rounded arrises.
    pad(w,'stone','earth',stone,[0,h/2,0],[x,h/2,z],{edge:.16,flat:.22,n:w.detail(44,24,12),m:w.detail(18,10,6),shape:([a,c,d],u,v)=>[a*(1-.022*(1-(2*v-1)**2))+.003*noise(u,v,13,7,w.seed),c,d*(1-.02*(1-(2*v-1)**2))+.003*noise(u,v,17,9,w.seed+3)],light:([a,c,d],u,v)=>.96+.07*noise(u,v,31,17,w.seed+5),...quiet})
    // Iron yoke: a strap across the stone with a socket for the hinge pin.
    const strap=[[-x-.0045,.012,0],[-x-.0045,h*.55,0],[-x-.0035,h-.004,0],[-x*.86,h+.0045,0],[0,h+.0045,0],[x*.86,h+.0045,0],[x+.0035,h-.004,0],[x+.0045,h*.55,0],[x+.0045,.012,0]]
    w.sweep('strap','steel',iron,curve(strap,w.detail(40,22,12)),[.0024,.017],{normal:[0,1,0],n:w.detail(8,6,4),dirt:.35})
    for (const s of signs) {
      w.sweep('ear.'+s,'steel',iron,[[s*.024,h+.004,0],[s*.024,py+.012,0]],[.0032,.0125],{normal:[1,0,0],n:w.detail(10,7,5),dirt:.3})
      if (w.lod!=='far') for (const f of [.45,.80]) pad(w,'rivet.'+s+'.'+f,'steel',0x55575a,[s*x*f,h+.0072,0],[.0055,.0030,.0055],{edge:1,n:w.detail(12,8,5),...quiet})
      pad(w,'nut.'+s,'steel',0x55575a,[s*.0305,py,0],[.0048,.0075,.0075],{edge:.7,n:w.detail(12,8,6)})
    }
    rod(w,'pin','steel',0x6d6f70,[-.031,py,0],[.031,py,0],.0048,{n})
    w.rig='staff'
    const ash=tone(w,3,[0xb08f5f,0x9b7a4b])
    spun(w,'ferrule','steel',iron,[[.0100,-.012],[.0150,-.010],[.0172,.010],[.0178,.090],[.0165,.092]],{n:w.detail(20,12,7),dirt:.3})
    w.sweep('staff','wood',ash,path(w.detail(12,6,3),t=>[0,mix(.085,1.080,t),.004*sin(PI*t)]),t=>.0158-.0012*sin(PI*t),{n,wear:.3,dirt:(a,y)=>.1+.35*exp(-(((y-.95)/.12)**2))})
    pad(w,'staff.top','wood',ash,[0,1.078,0],[.0160,.0140,.0160],{edge:1,n,...quiet})
    w.rig='fixed'
  },
  tackleBlock(w,b,m) {
    const ash=tone(w,1,[0x9b7443,0x8a6439,0xa8804c]),n=w.detail(52,28,14),R=.066,q=1.46,o={squash:q,n,wear:.3,dirt:.25},H=.094,ease=.006
    // Three cheeks, joined at crown and tail.
    for (const [i,[y0,y1]] of [[0,.0135],[.0405,.0535],[.0805,H]].entries()) {
      const top=i===2?[[R-.012,y1-.0015],[R-.030,y1],[0,y1]]:[[R-.0015,y1],[0,y1]],low=i===0?[[0,y0],[R-.030,y0],[R-.012,y0+.0015]]:[[0,y0],[R-.0015,y0]]
      spun(w,'cheek.'+i,'wood',ash,[...low,[R,y0+(i===0?ease:.002)],[R,y1-(i===2?ease:.002)],...top],o)
    }
    for (const s of signs) loft(w,'end.'+s,'wood',ash,[[.010,.030,.012,.010,0,s*(R*q-.016)],[H-.010,.030,.012,.010,0,s*(R*q-.016)]],{caps:[false,false],wear:.2,dirt:.3})
    // Pin, sheaves of bronze with a scored rope.
    spun(w,'pin','steel',0x6f7172,[[0,H+.0002],[.010,H+.0002]].reverse(),{n:w.detail(18,12,7)})
    m.sheaves.forEach((y,i)=>{
      const r=m.radius
      w.rig='sheave.'+i
      spun(w,'sheave.'+i,'brass',0x9c7a42,[[.008,-.0112],[r,-.0112],[r,-.0088],[r-.0085,-.003],[r-.0085,.003],[r,.0088],[r,.0112],[.008,.0112]],{n:w.detail(48,26,14),light:(u,k)=>k>r-.002?1:.80+.2*(cos(u*TAU*6)>.2),...polished})
      w.rig='fixed'
      // Each rope leaves both sides of its sheave towards +Z.
      const g=r-.0010,z1=i?.33:.30,rope=.0082,side=[-1,1]
      const over=path(w.detail(28,16,8),t=>{const a=PI*t;return [-g*cos(a),y,-g*sin(a)]})
      const down=(s,k)=>curve([[s*g,y,.004],[s*g*1.02,y,.11],[s*(g+.004*k),mix(y,rope,.45),.18],[s*(.058+.008*k),rope,.255],[s*(.060+.010*k),rope,z1+.03*(s>0?0:1)]],w.detail(22,12,6)).slice(1)
      cord(w,'fall.'+i,[...down(-1,i).reverse(),...over,...down(1,i)],rope,{color:i?0xa68a5c:0xb0946a,lay:.045,n:w.detail(9,6,5),wear:0,dirt:.15})
    })
    // Wrought strop in two bars with a hook at the crown.
    for (const e of [0,1]) {
      const y=e?H+.0012:-.0,yy=e?H+.0008:.0032
      w.sweep('strop.'+e,'steel',iron,curve(e?[[0,H*.5+.014,-R*q-.020],[0,H*.80,-R*q-.013],[0,H-.0005,-R*q+.018],[0,H-.0008,-.03],[0,H-.0008,.03],[0,H-.0005,R*q-.018],[0,H*.80,R*q+.007],[0,H*.5,R*q+.010]]:[[0,H*.5-.014,-R*q-.020],[0,H*.20,-R*q-.013],[0,.0028,-R*q+.018],[0,.0030,-.03],[0,.0030,.03],[0,.0028,R*q-.018],[0,H*.20,R*q+.007],[0,H*.5,R*q+.010]],w.detail(44,24,14)),[.0026,.0105],{normal:[0,e?1:-1,0],n:w.detail(8,6,4),dirt:.35,wear:.2})
    }
    spun(w,'swivel','steel',iron,[[0,-.008],[.0135,-.006],[.0145,.004],[.0100,.012],[.0085,.020]].map(([r,z])=>[r,-z]).reverse(),{axis:'z',at:[0,H*.5,-R*q-.020],n:w.detail(20,12,7),dirt:.3})
    const hz=-R*q-.036
    wire(w,'hook','steel',iron,[[0,H*.5,hz+.006],[.006,H*.5,hz-.012],[.024,H*.5,hz-.028],[.030,H*.5,hz-.052],[.012,H*.5,hz-.074],[-.014,H*.5,hz-.070],[-.030,H*.5,hz-.050],[-.036,H*.5,hz-.030]],t=>.0082*(.95+.25*sin(PI*limit(t*1.15)))*(1-.62*smooth(.72,1,t)),{steps:w.detail(34,18,10),n:w.detail(12,8,5),dirt:.3,wear:.25})
  },
  heavingLine(w,b,m) {
    const R=m.coil,r=.0058,[fx,fy,fz]=m.fist,turns=w.detail(11,11,9),per=w.detail(40,20,10),color=tone(w,1,[0xb79a68,0xc0a878])
    // Loose coil: every turn shifts a little over the last.
    const pts=path(turns*per,t=>{
      const a=t*turns*TAU,k=t*turns,layer=Math.floor(k/4),f=k-layer*4,dr=.012*(f-1.6)*(layer%2?-1:1)+.012*sin(a*.5+rnd(w.seed,Math.floor(k))*2)*smooth(.02,.2,t)
      const y=r+layer*r*1.55+r*.9*smooth(3.4,4,f)*(layer<2?1:0)*.9+.0032*limit(k)*(1+sin(a*2.3+k))
      return [-.03+(R+dr)*sin(a),y,(R+dr*.9)*cos(a)]
    })
    cord(w,'coil',pts,r,{color,lay:.030,n:w.detail(8,6,4),...quiet,dirt:.1})
    const p=pts.at(-1),a=pts[0]
    cord(w,'lead',curve([p,[p[0]+.05,p[1]-.004,p[2]+.012],[.07,.012,.148],[.115,r,.152],[.150,r+.004,.142],[fx,.018,fz+.018]],w.detail(26,14,8)),r,{color,lay:.030,n:w.detail(8,6,4),...quiet})
    cord(w,'tail',curve([a,[a[0]-.05,r,a[2]+.010],[a[0]-.105,r,a[2]+.022],[-.19,r,.128]],w.detail(16,9,5)),r,{color,lay:.030,n:w.detail(8,6,4),...quiet})
    // Two seizings hold the turns together.
    for (const s of signs) {const x=-.03+s*R;for (let i=0;i<w.detail(4,3,1);i++) w.sweep('seizing.'+s+'.'+i,'cloth',0xd8ccb0,path(w.detail(18,10,7),t=>{const g=t*TAU;return [x+.034*cos(g),.0215+.0215*sin(g),(i-1.5)*.0055]}),.0026,{closed:true,normal:[0,0,1],n:w.detail(6,5,4),...quiet})}
    // Monkey's fist: three turns in each of three directions around a weight.
    const F=.0285,q=.0060,centre=[fx,fy,fz]
    pad(w,'fist.core','cloth',0x8a744d,centre,[.0265,.0265,.0265],{edge:1,n:w.detail(16,10,7),...quiet,light:()=>.6})
    placed(w,centre,[.0,.5,0],()=>{
      for (const [ax,axis] of ['x','y','z'].entries()) for (let i=0;i<3;i++) {
        const o=(i-1)*.0112,k=F+(i===1?.0016:-.0016),at=axis==='x'?[o,0,0]:axis==='y'?[0,o,0]:[0,0,o]
        w.sweep('fist.'+ax+'.'+i,'cloth',color,path(w.detail(28,16,10),t=>{const g=t*TAU,sq=1+.05*cos(4*g),c=k*sq*cos(g),s=k*sq*sin(g);return axis==='x'?[at[0],c,s]:axis==='y'?[c,at[1],s]:[c,s,at[2]]}),q,{closed:true,n:w.detail(8,6,4),lay:w.lod==='near'?.03:0,normal:axis==='x'?[1,0,0]:axis==='y'?[0,1,0]:[0,0,1],...quiet})
      }
    })
  },
}
/** Dark round opening facing +Z. */
function slabDisc(w,id,color,r,reverse=false) {
  w.skin(id,'paint',color,w.detail(14,9,6),1,(u,v)=>[r*v*cos(u*TAU),r*v*sin(u*TAU),.0006,u,v,1],{seam:true,centre:true,reverse,...quiet})
}
export function emit(b,plan) {
  emitters[plan.kind](dressed(b),b,plan.measures)
}
