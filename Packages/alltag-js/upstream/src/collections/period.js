import { dressed, placed, flow, ring, rod, wire, pad, slab, spun, loft, tone, stitches, quads } from '../still.js'
import { TAU, path, rnd, curve } from '../skin.js'
import { beam, oak } from '../craft.js'

const {sin,cos,PI}=Math,signs=[-1,1],origin=[0,0,0],iron=0x323532,gold=0xc39853,hide=0x653621
const polish={wear:.68,dirt:.04}
const bronze=w=>tone(w,19,[0x967345,0x806344,0x9a794a])
function bead(w,id,p,r,c=gold,name='brass') {
  pad(w,id,name,c,p,[r,r,r],{edge:1,n:w.detail(14,8,6),...polish})
}
function mouldings(w,rows,c=gold,name='brass') {
  for (const [i,[y,r,d]] of rows.entries()) ring(w,'bead.'+i,name,c,[0,y,0],r,d,{...polish,n:w.detail(56,32,16)})
}
const emitters={
  stationBell(w) {
    // The lip rests on the counter. The hollow waist clears the moving clapper.
    const c=bronze(w)
    spun(w,'bell','brass',c,[[.117,0],[.129,0],[.13,.004],[.127,.011],[.112,.024],[.101,.039],[.092,.061],[.081,.11],[.076,.148],[.072,.166],[.063,.179],[.045,.187],[.019,.191],[0,.191],[0,.178],[.046,.174],[.062,.162],[.072,.11],[.083,.058],[.095,.032],[.117,0]],
      {n:w.detail(104,48,20),light:(u,r,y)=>.94+.045*sin(19*u+27*y)+.035*sin(710*y)})
    mouldings(w,[[.016,.121,.002],[.042,.1,.0017],[.049,.096,.001],[.152,.075,.002],[.16,.074,.001]])
    spun(w,'grip','wood',tone(w,2,[0x46291b,0x271e19,0x533222]),flow([[0,.187],[.026,.187],[.028,.197],[.019,.213],[.022,.222],[.024,.23],[.019,.246],[.015,.28],[.017,.327],[.024,.35],[.031,.36],[.031,.37],[.027,.379],[.014,.387],[0,.388]],w.detail(72,40,22)),{n:w.detail(56,28,14),...polish})
    for (const [y,r] of [[.199,.026],[.212,.02],[.353,.027]]) ring(w,'collar.'+y,'brass',c,[0,y,0],r,.003)
    bead(w,'nut',[0,.386,0],.009,c)
    w.rig='clapper'
    rod(w,'stem','steel',iron,[0,.18,0],[0,.038,0],.005)
    bead(w,'tongue',[0,.038,0],.024,c)
  },
  spittoon(w) {
    const c=tone(w,2,[0xe1dfce,0xbdcfc6,0xcacaba])
    spun(w,'vessel','china',c,[[0,.007],[.077,.007],[.08,0],[.09,0],[.095,.006],[.092,.014],[.115,.027],[.128,.045],[.132,.063],[.128,.082],[.111,.1],[.073,.115],[.06,.124],[.07,.135],[.108,.158],[.139,.17],[.139,.177],[.103,.164],[.061,.14],[.038,.122],[.038,.094],[.043,.094],[.043,.117],[.071,.11],[.108,.095],[.123,.081],[.126,.063],[.121,.044],[.108,.03],[.084,.014],[0,.014]],{n:w.detail(64,36,16),light:(u,r,y)=>r<.05?.53:1})
    mouldings(w,[[.175,.137,.005],[.009,.094,.002],[.121,.062,.002]],0x213958,'china')
  },
  umbrellaStand(w) {
    const c=tone(w,21,[0x254338,0x31332e,0x412e25])
    spun(w,'drip.tray','steel',c,[[0,.013],[.122,.013],[.126,0],[.147,0],[.159,.006],[.16,.014],[.149,.021],[.157,.041],[.168,.049],[.166,.057],[.154,.057],[.138,.025],[0,.025]])
    mouldings(w,[[.052,.165,.005],[.57,.15,.006],[.592,.15,.006],[.146,.146,.004]])
    for (let i=0;i<8;i++) placed(w,origin,[0,i*PI/4,0],()=>{
      rod(w,'rib.'+i,'steel',c,[0,.045,.15],[0,.612,.15],.007)
      bead(w,'cap.'+i,[0,.612,.15],.012)
      for (const s of signs) wire(w,'scroll.'+i+s,'steel',c,[[0,.35,.15],[s*.008,.25,.15],[s*.028,.178,.144],[s*.052,.15,.14],[s*.055,.182,.14],[s*.04,.184,.146]],.0045)
      if (i%2===0) rod(w,'divider.'+i,'brass',gold,[0,.58,.15],[0,.58,.018],.004)
    })
    ring(w,'hub','brass',gold,[0,.58,0],.02,.005)
  },
  mailBag(w) {
    const c=tone(w,9,[0xb39769,0x988969,0xb7a682]),phase=rnd(w.seed,4)*TAU
    const rows=[[0,0],[.201,0],[.227,.034],[.233,.113],[.222,.29],[.215,.43],[.176,.532],[.103,.591],[.045,.635],[.044,.656],[.075,.702],[.114,.744],[.108,.744],[.041,.658],[0,.646]]
    const at=(u,j)=>{
      const [r,y]=rows[j],a=u*TAU,f=sin(11*a+.9*sin(4*a+phase)+6*y),t=Math.min(1,y*4)
      const q=r*(1+t*(.034*sin(3*a+phase+y*7)+(.022+.12*Math.max(0,(y-.46)/.28))*f))
      return [q*sin(a)-.028*y,y+(y>.7?.012*sin(5*a+phase):0),q*.82*cos(a),u*4,y*3,.9+.14*t*f]
    }
    const n=w.detail(96,48,24)
    w.skin('canvas','cloth',c,n,rows.length-1,(u,v,i,j)=>at(u,j),{seam:true})
    for (const u of [.25,.75,.49,.51]) w.sweep('seam.'+u,'cloth',u===.25||u===.75?0x806545:0x653632,rows.slice(1,12).map((_,i)=>at(u,i+1).slice(0,3)),.0035,{n:5})
    for (const y of [.634,.645,.656]) ring(w,'cord.'+y,'cloth',0x59402a,[-.018,y,0],.05,.006,{lay:.032})
    wire(w,'seal.cord','cloth',0x584530,[[-.02,.65,.05],[-.018,.647,.063],[.023,.609,.117],[.046,.57,.153]],.004,{lay:.024})
    pad(w,'seal','steel',0x6b6660,[.046,.57,.153],[.018,.018,.006])
    placed(w,[-.018,.646,.062],[.76,0,.06],()=>{
      slab(w,'docket','paper',0xdec99d,[.042,.069],[0,.002],{at:[0,.06]})
      ring(w,'eye','brass',gold,[0,.002,0],.005,.0015)
      for (const z of [.028,.039,.05,.083,.094]) slab(w,'rule.'+z,'paper',0x745637,[.033,.0006],[.002,.0022],{at:[0,z]})
    })
  },
  awningCrank(w) {
    w.rig='shaft'
    const wood=tone(w,5,oak)
    bead(w,'heel',[0,.02,0],.02,iron,'steel')
    wire(w,'shaft','steel',iron,[[0,.02,0],[0,.135,0],[.012,.154,0],[.138,.154,0],[.15,.168,0],[.15,.352,0],[.136,.366,0],[.014,.366,0],[0,.38,0],[0,.42,0]],.007,{steps:w.detail(56,36,22)})
    rod(w,'extension','steel',iron,[0,.418,0],[0,1.511,0],.007)
    wire(w,'hook','steel',iron,[[0,1.51,0],[0,1.555,0],[.024,1.572,0],[.049,1.55,0],[.036,1.526,0]],.007,{steps:w.detail(22,14,8)})
    for (const [x,y,h] of [[0,.032,.096],[.15,.18,.16]]) {
      spun(w,'sleeve.'+x,'wood',wood,[[.007,0],[.016,0],[.017,.01],[.014,.03],[.014,h-.03],[.017,h-.01],[.016,h],[.007,h]],{at:[x,y,0],...polish})
      for (const k of [y+.006,y+h-.006]) ring(w,'binding.'+k,'brass',gold,[x,k,0],.016,.002)
    }
  },
  displayRiser(w) {
    const c=tone(w,4,[0x473224,0x362620,0x603827])
    spun(w,'pedestal','wood',c,[[0,.012],[.107,.012],[.111,0],[.134,0],[.141,.007],[.14,.017],[.127,.022],[.113,.036],[.072,.043],[.054,.058],[.048,.074],[.055,.084],[.048,.091],[.032,.105],[.023,.166],[.025,.196],[.033,.207],[.042,.218],[.039,.23],[.051,.25],[.088,.26],[.184,.26],[.194,.266],[.205,.279],[.205,.29],[.199,.295],[0,.295]],{n:w.detail(64,36,20)})
    mouldings(w,[[.023,.127,.002],[.081,.054,.003],[.206,.033,.002],[.282,.204,.0018],[.289,.204,.001]])
    if (w.lod!=='far') for (const r of [.178,.183]) ring(w,'inlay.'+r,'brass',gold,[0,.2948,0],r,.0008,{n:64})
  },
  flowerBasket(w) {
    wicker(w,.255,.17,.171)
    wire(w,'bow','wood',tone(w,33,oak),[[-.25,.148,0],[-.213,.302,0],[-.108,.397,0],[0,.42,0],[.108,.397,0],[.213,.302,0],[.25,.148,0]],.01,{lay:.05,steps:w.detail(56,28,12),...polish})
    pad(w,'moss','earth',0x444427,[0,.131,0],[.211,.051,.132],{edge:1})
    for (let i=0;i<32;i++) {
      const t=Math.sqrt((i+.5)/32),a=i*2.39996,x=t*.219*cos(a),z=t*.14*sin(a)
      const y=.32-.086*t*t+.052*rnd(w.seed,i)
      rod(w,'stem.'+i,'wood',0x46512a,[x*.75,.136,z*.75],[x,y,z],.003,{n:5})
      placed(w,[x,y,z],[.65*sin(a),0,-.7*cos(a)],()=>{
        const c=tone(w,i,[0x872d34,0xbc5043,0xe3bd83,0xeee3cd,0xdb906a])
        pad(w,'bud.'+i,'felt',c,origin,[.029,.026,.029],{edge:.8,n:w.detail(12,8,6)})
        if (w.lod!=='far') for (let j=0;j<7;j++) placed(w,origin,[0,j*2.4,0],()=>{
          const r=.014+j*.002
          pad(w,'petal.'+i+'.'+j,'felt',c,[0,.016-.003*j,r],[.019,.02,.007],{edge:1,n:w.detail(9,6,4),shape:([x,y,z])=>[x,y,z+9*y*y]})
        })
        bead(w,'heart.'+i,[0,.026,0],.009,0xc69b47,'felt')
        pad(w,'leaf.'+i,'felt',tone(w,90+i,[0x47582c,0x616839]),[0,-.012,.011],[.013,.005,.04],{edge:1,n:w.detail(10,6,4),shape:([x,y,z])=>[x,y+z*.44,z]})
      })
    }
  },
  picnicBasket(w) {
    wicker(w,.25,.17,.234)
    const c=tone(w,2,[0x78462a,0x523321])
    for (const s of signs) {
      rod(w,'pin.'+s,'brass',gold,[s*.115,.24,-.18],[s*.165,.24,-.18],.007)
      for (const i of [0,1]) {
        w.rig=i?'lid':'fixed'
        slab(w,'hinge.'+s+i,'brass',gold,[.019,.024],i?[.24,.252]:[.226,.24],{at:[s*.14,-.156]})
      }
      w.rig='fixed'
      slab(w,'hasp.'+s,'brass',gold,[.016,.005],[.198,.232],{at:[s*.14,-.143]})
      bead(w,'hinge.rivet.'+s,[s*.14,.215,-.148],.004)
      slab(w,'tongue.'+s,'cloth',c,[.018,.006],[.163,.239],{at:[s*.128,.15]})
      bead(w,'stud.'+s,[s*.128,.18,.156],.005)
    }
    w.rig='lid'
    const lidColor=tone(w,7,[0xb78a52,0xc79b61]),n=w.detail(92,44,20)
    // A flat board with straight grain on both faces. Wrapping a lathe UV
    // across the centre of a flat lid made a pinwheel of the fibres.
    spun(w,'lid','wood',lidColor,[[.248,.24],[.255,.242],[.258,.246],[.258,.257],[.256,.261],[.25,.266]],{squash:.69,n})
    for (const [i,r] of [.248,.25].entries()) w.skin('lid.face.'+i,'wood',lidColor,n,1,(u,v)=>{
      const x=r*v*sin(TAU*u),z=.69*r*v*cos(TAU*u)
      return [x,i?.266:.24,z,x/.28,z/.28,.98]
    },{seam:true,centre:true,reverse:i===1})
    if (w.lod!=='far') w.sweep('lid.bead','wood',0x88562e,path(n,t=>[.239*sin(TAU*t),.2659,.165*cos(TAU*t)]),.0014,{closed:true,n:w.detail(8,5,4)})
    for (const s of signs) {
      const x=s*.128
      wire(w,'strap.'+s,'cloth',c,[[x,.244,-.16],[x,.266,-.157],[x,.269,-.136],[x,.269,0],[x,.269,.136],[x,.266,.157],[x,.247,.161],[x,.207,.161]],[.018,.003],{normal:[1,0,0]})
      slab(w,'clasp.'+s,'brass',gold,[.023,.005],[.208,.227],{at:[x,.161]})
      if (w.lod!=='far') {
        slab(w,'clasp.leather.'+s,'cloth',c,[.016,.001],[.212,.223],{at:[x,.166],r:.002,ease:0})
        rod(w,'clasp.pin.'+s,'brass',gold,[x,.210,.167],[x,.223,.167],.0023)
        for (const j of signs) bead(w,'rivet.'+s+'.'+j,[s*.078,.275,j*.012],.0032)
      }
      if (w.lod==='near') for (const j of signs) quads(w,'thread.'+s+j,'cloth',0xd1ae7b,stitches([[x+j*.013,.272,-.124],[x+j*.013,.272,.124]],[0,1,0]))
      slab(w,'socket.'+s,'brass',gold,[.019,.018],[.266,.275],{at:[s*.078,0]})
    }
    wire(w,'handle','cloth',c,[[-.078,.272,0],[-.064,.314,0],[-.027,.33,0],[.027,.33,0],[.064,.314,0],[.078,.272,0]],[.013,.008],{normal:[0,0,1],...polish})
  },
  croquetSet(w) {
    const wood=tone(w,3,oak)
    for (const x of signs) for (const z of signs) slab(w,'foot.'+x+z,'wood',wood,[.025,.025],[0,.029],{at:[x*.193,z*.114]})
    slab(w,'base','wood',wood,[.24,.155],[.029,.057],{r:.018})
    for (const s of signs) {
      slab(w,'post.'+s,'wood',wood,[.019,.022],[.057,.663],{at:[s*.211,-.049]})
      for (const y of [.167,.607]) slab(w,'rail.'+s+y,'wood',wood,[.234,.011],[y,y+.043],{at:[0,-.049+s*.036]})
      rod(w,'guard.'+s,'brass',gold,[-.214,.093,.083+s*.049],[.214,.093,.083+s*.049],.004)
      rod(w,'return.'+s,'brass',gold,[s*.214,.093,.032],[s*.214,.093,.135],.005)
      rod(w,'upright.'+s,'brass',gold,[s*.214,.055,.083],[s*.214,.093,.083],.005)
    }
    for (const [i,c] of [0x85352b,0x244562,0xb38a32,0x303028].entries()) {
      const x=(i-1.5)*.101
      bead(w,'ball.'+i,[x,.103,.083],.046,c,'lacquer')
      const at=[x,0,-.049]
      spun(w,'mallet.'+i,'wood',tone(w,i+8,oak),[[0,.057],[.013,.057],[.016,.062],[.016,.26],[.012,.29],[.011,.86],[.018,.877],[.018,.91],[0,.91]],{at,...polish,n:w.detail(20,12,8)})
      spun(w,'head.'+i,'wood',wood,[[0,-.105],[.034,-.105],[.04,-.1],[.04,.1],[.034,.105],[0,.105]],{axis:'z',at:[x,.918,-.049]})
      for (const s of signs) ring(w,'stripe.'+i+s,'lacquer',c,[x,.918,-.049+s*.073],.039,[.011,.002],{axis:'z'})
      if (w.lod!=='far') w.sweep('wrap.'+i,'cloth',c,path(w.detail(150,72,16),t=>[x+.016*cos(t*TAU*14),.073+.124*t,-.049+.016*sin(t*TAU*14)]),.0046,{n:5,wear:.65})
    }
  },
  hoopToy(w) {
    const c=tone(w,2,oak)
    ring(w,'hoop','wood',c,[0,.009,0],.346,.009,{n:w.detail(112,60,32),...polish})
    for (const s of signs) for (let i=0;i<4;i++) placed(w,origin,[0,s*(.09+i*.017),0],()=>{
      ring(w,'wrap.'+s+i,'cloth',0x71302a,[0,.0113,.346],.009,.0023,{axis:'x',n:12,sides:5})
    })
    spun(w,'stick','wood',c,[[0,-.304],[.01,-.304],[.012,-.3],[.012,-.187],[.008,-.172],[.006,.30],[0,.305]],{axis:'x',at:[0,.013,0]})
    for (const x of [-.29,-.19]) ring(w,'ferrule.'+x,'brass',gold,[x,.013,0],.011,.0018,{axis:'x'})
    wire(w,'fork','steel',iron,[[.276,.004,-.038],[.304,.004,-.031],[.306,.01,0],[.304,.004,.031],[.276,.004,.038]],.004)
  },
  saddleRack(w) {
    const wood=tone(w,3,oak),c=tone(w,2,[hide,0x48291c,0x703f23])
    for (const s of signs) {
      beam(w,'ridge.'+s,[s*.07,.76,-.37],[s*.07,.76,.37],[.12,.068],{side:[1,0,0],color:wood})
      for (const j of signs) beam(w,'leg.'+s+j,[s*.21,.006,j*.295],[s*.07,.75,j*.295],[.06,.062],{color:wood,side:[0,0,1]})
      beam(w,'brace.'+s,[-.174,.22,s*.295],[.174,.22,s*.295],[.042,.058],{color:wood})
    }
    pad(w,'blanket','felt',0x783c35,[0,.817,0],[.232,.026,.335],{edge:.28,shape:([x,y,z])=>[x,y-.19*(x/.232)**6,z]})
    pad(w,'seat','cloth',c,[0,.88,0],[.215,.052,.31],{edge:.65,shape:([x,y,z])=>[x,y+.11*(z/.31)**4-.085*(x/.215)**4,z],...polish})
    for (const s of signs) {
      pad(w,'skirt.'+s,'cloth',c,[s*.224,.689,.022],[.027,.189,.198],{shape:([x,y,z])=>[x-s*.079*((y+.189)/.38)**6,y,z+.25*(y+.029)]})
      if (w.lod!=='far') {
        const seam=path(w.detail(42,22,10),t=>{
          const a=3.9*t-.38,y=-.178*sin(a),z=-.187*cos(a)
          const x=.027*Math.max(0,1-(y/.189)**4-(z/.198)**4)**.25
          return [s*(.224+x-.079*((y+.189)/.38)**6),.689+y,.022+z+.25*(y+.029)]
        })
        w.sweep('piping.'+s,'cloth',0x462117,seam,.004,{n:6})
        if (w.lod==='near') quads(w,'stitch.'+s,'cloth',0xc59568,
          stitches([[s*.258,.711,.082],[s*.258,.587,.061],[s*.258,.405,.057]],[s,0,0]))
        slab(w,'buckle.'+s,'brass',gold,[.005,.023],[.57,.589],{at:[s*.258,.07]})
      }
      wire(w,'leather.'+s,'cloth',0x412619,[[s*.21,.842,.091],[s*.253,.734,.09],[s*.254,.59,.07],[s*.254,.39,.066]],[.019,.004],{normal:[0,0,1]})
      wire(w,'iron.'+s,'steel',0x746e5a,[[s*.254,.276,0],[s*.254,.362,.024],[s*.254,.394,.066],[s*.254,.362,.108],[s*.254,.276,.132]],.007)
      slab(w,'tread.'+s,'steel',iron,[.028,.069],[.27,.28],{at:[s*.254,.066]})
      for (const z of [-.115,.106]) bead(w,'stud.'+s+z,[s*.248,.74,z],.009)
    }
  },
  strigilSet(w) {
    const c=bronze(w)
    ring(w,'suspension','brass',c,[0,.003,-.126],.034,.003)
    for (const s of [-1,0,1]) placed(w,[s*.026,.014,-.126+Math.sqrt(.034**2-(s*.026)**2)],[0,s*.21,0],()=>{
      ring(w,'eye.'+s,'brass',gold,[0,-.004,0],.008,.002,{axis:'x'})
      spun(w,'handle.'+s,'brass',c,[[0,.005],[.009,.008],[.011,.016],[.007,.03],[.007,.102],[.01,.108],[.009,.119],[0,.124]],{axis:'z',...polish,n:w.detail(20,12,8)})
      for (const z of [.02,.026,.097,.103]) ring(w,'groove.'+s+z,'brass',gold,[0,0,z],.008,.001,{axis:'z'})
      // Concave blade with a rolled back, curled in plan.
      const section=[[0,-.002],[.009,.001],[.013,.006],[.011,.006],[.008,.003],[0,0],[-.008,.003],[-.011,.006],[-.013,.006],[-.009,.001],[0,-.002]]
      w.skin('blade.'+s,'brass',c,section.length-1,w.detail(40,22,10),(u,t,i)=>{
        const [p,h]=section[i],a=1.65*t*t,k=1-.6*(1-t)**8-t**24
        return [.085*(1-cos(a))+p*k*cos(a),h*k-.012*sin(PI*t),.112+.076*t+.08*sin(a)-p*k*sin(a),u,t,.85+.25*sin(PI*u)]
      },{seam:true,...polish})
    })
  },
  oilFlask(w) {
    const c=bronze(w)
    spun(w,'body','brass',c,[[0,.004],[.024,.004],[.025,0],[.032,0],[.033,.005],[.031,.009],[.042,.022],[.049,.039],[.052,.061],[.05,.075],[.044,.088],[.036,.097],[.022,.105],[.016,.113],[.014,.133],[.021,.137],[.022,.14],[.02,.144],[.011,.144],[.01,.138],[.011,.111],[.016,.104],[.033,.094],[.04,.086],[.046,.074],[.048,.06],[.045,.04],[.037,.023],[.026,.009],[0,.009]],{n:w.detail(80,40,16)})
    mouldings(w,[[.008,.032,.0015],[.107,.021,.0016],[.127,.015,.001],[.058,.052,.001],[.064,.052,.001]])
    wire(w,'ear','brass',c,[[.015,.13,0],[.041,.139,0],[.052,.118,0],[.042,.091,0]],[.004,.007],{normal:[1,0,0],...polish})
    spun(w,'plug','wood',tone(w,4,oak),[[0,.133],[.009,.133],[.01,.144],[.014,.145],[.013,.153],[0,.153]])
  },
  bronzeBasin(w) {
    const c=bronze(w)
    spun(w,'bowl','brass',c,[[0,.009],[.096,.009],[.099,0],[.109,0],[.111,.007],[.106,.013],[.14,.026],[.162,.041],[.18,.063],[.19,.086],[.194,.106],[.204,.112],[.205,.117],[.2,.122],[.19,.116],[.185,.089],[.174,.064],[.157,.044],[.137,.031],[.099,.016],[0,.016]],{n:w.detail(128,56,24),light:(u,r,y)=>.94+.06*sin(r*850+y*25)+.045*cos(13*u+7*y)})
    mouldings(w,[[.119,.201,.002],[.016,.072,.001],[.017,.082,.001],[.006,.11,.0015]])
    for (const s of signs) {
      wire(w,'ear.'+s,'brass',c,[[s*.186,.093,-.059],[s*.226,.104,-.055],[s*.247,.108,-.038],[s*.247,.108,.038],[s*.226,.104,.055],[s*.186,.093,.059]],.008,polish)
      // A saddle plate follows the slope of the bowl. Only the peened rivet
      // ends break the inner surface.
      for (const j of signs) placed(w,origin,[0,s*(PI/2-j*.31),0],()=>{
        placed(w,[0,.093,.193],[.195,0,0],()=>{
          pad(w,'boss.'+s+j,'brass',c,origin,[.016,.018,.004],{edge:1,...polish})
          for (const q of signs) {
            rod(w,'rivet.'+s+j+q,'brass',gold,[q*.01,0,-.008],[q*.01,0,.003],.0024)
            pad(w,'head.'+s+j+q,'brass',gold,[q*.01,0,-.008],[.0036,.0036,.0014],{edge:1,n:10})
          }
        })
      })
    }
  },
  bathSandals(w) {
    for (const s of signs) placed(w,[s*.078,0,0],[0,s*.08,0],()=>{
      const wood=tone(w,2,oak)
      for (const z of [-.087,.087]) slab(w,'cleat.'+s+z,'wood',wood,[z<0?.036:.05,.019],[0,.035],{at:[0,z]})
      const outline=[[0,-.138],[.036,-.123],[.043,-.092],[.038,-.023],[.057,.069],[.055,.111],[.039,.132],[0,.14]]
      const sole=curve(outline.map(([x,z])=>[x,z,0]),w.detail(34,18,10))
      w.skin('sole.'+s,'wood',wood,w.detail(24,16,8),sole.length-1,(u,v,i,j)=>{
        const [r,z]=sole[j],a=u*TAU
        return [r*Math.sign(sin(a))*Math.abs(sin(a))**.28,.045+.01*Math.sign(cos(a))*Math.abs(cos(a))**.24,z,u,v,1]
      },{seam:true,reverse:true})
      const pts=[[-.049,.046,.048],[-.043,.084,.048],[-.02,.104,.048],[0,.107,.048],[.02,.104,.048],[.043,.084,.048],[.049,.046,.048]]
      wire(w,'vamp.'+s,'cloth',hide,pts,[.035,.004],{normal:[0,0,1],...polish})
      for (const j of signs) {
        if (w.lod==='near') {
          wire(w,'welt.'+s+j,'cloth',0xbd9161,pts.map(([x,y,z])=>[x,y,z+.035*j]),.0015)
          const line=curve(pts,20).map(([x,y,z])=>[x*1.075,y+.004,z+j*.016])
          quads(w,'thread.'+s+j,'cloth',0xe1b983,stitches(line,[0,1,0],{pitch:.005}))
        }
        bead(w,'nail.'+s+j,[j*.053,.047,.048],.004)
      }
    })
  },
}

// Willow stakes and alternating courses around an elliptical bottom.
function wicker(w,x,z,h) {
  const count=32,rows=w.detail(26,16,8),p=(h-.018)/rows
  const at=(a,y,d=0)=>[(x*(.82+.18*y/h)+d)*cos(a),y,(z*(.82+.18*y/h)+d)*sin(a)]
  spun(w,'floor','wood',tone(w,1,oak),[[0,0],[x*.824,0],[x*.824,.014],[0,.014]],{squash:z/x})
  for (let i=0;i<count;i++) {
    const a=TAU*i/count
    rod(w,'stake.'+i,'wood',tone(w,i,oak),at(a,.005),at(a,h),.004,{n:w.detail(7,5,4)})
  }
  for (let j=0;j<rows;j++) {
    const y=.012+(j+.5)*p
    w.sweep('reed.'+j,'wood',tone(w,91+j,[0xba905e,0xb0834d,0xc79962]),path(count*w.detail(3,2,1),t=>at(t*TAU,y,.006*cos(PI*(count*t+j)))),[p*.55,.0027],{normal:[0,1,0],closed:true,n:w.detail(6,4,4)})
  }
  for (const y of [.009,h]) w.sweep('edge.'+y,'wood',0x906036,path(w.detail(112,60,32),t=>at(t*TAU,y)),.008,{closed:true,lay:.054,n:w.detail(10,6,4),...polish})
}
export function emit(b,plan) {
  emitters[plan.kind](dressed(b))
}
