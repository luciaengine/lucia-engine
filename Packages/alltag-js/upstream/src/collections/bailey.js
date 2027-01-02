import { Matrix4 } from 'three'
import { signs } from '../geometry.js'
import { TAU, mix, rnd, path } from '../skin.js'
import { crafted, beam, pole, cord, block, stone, turned, wheel, tone, oak, iron, bark } from '../craft.js'

const {sin,cos,abs,PI,sqrt}=Math
const grey=[0x87745d,0x7b6a55,0x927e66],ashlar=[0xa8946c,0x9e8a63,0xb29e75],bronze=0x7d6a3e,leather=0x5a3c25,char=[0x1c1917,0x2a2420,0x231d1a]
/** Closed iron ring lying level or facing an axis. */
const hoop=(w,id,at,R,r,{axis='y',color=iron,n=w.detail(28,16,9),k=w.detail(6,5,4)}={})=>w.sweep(id,'steel',color,path(n,t=>{
  const a=t*TAU,u=R*cos(a),v=R*sin(a)
  return axis==='y'?[at[0]+u,at[1],at[2]+v]:axis==='x'?[at[0],at[1]+u,at[2]+v]:[at[0]+u,at[1]+v,at[2]]
}),r,{closed:true,n:k,wear:.4})
/** Sawn block of building stone with its own shade. */
const dressed=(w,id,[x,y,z],[a,h,c],key,cut=.012)=>block(w,id,'clay',tone(w,key,ashlar),[[y,a/2,c/2,x,z],[y+h,a/2-.002,c/2-.002,x,z]],{cut,wear:.1})

const emitters={
  fieldGun(w,b,m) {
    const [ty,tz]=m.trunnion,[back,front]=m.barrel,R=m.wheel
    // Barrel: base ring, vent field, reinforces and the swell of the muzzle.
    w.frame=new Matrix4().makeRotationX(-m.lift).setPosition(0,ty,tz)
    const L=front-back,at=t=>back+t*L,body=[[0,at(0)-.10],[.030,at(0)-.10],[.042,at(0)-.075],[.034,at(0)-.045],[.030,at(0)-.03],[.100,at(0)-.02],[.152,at(0)],[.152,at(.018)],[.140,at(.026)],[.138,at(.16)],
      [.146,at(.165)],[.146,at(.18)],[.135,at(.185)],[.126,at(.40)],[.134,at(.405)],[.134,at(.42)],[.120,at(.425)],[.112,at(.52)],[.120,at(.525)],[.120,at(.54)],[.108,at(.545)],[.086,at(.90)],[.094,at(.905)],[.094,at(.92)],[.088,at(.925)],[.112,at(.985)],[.106,at(1)],[m.bore,at(1)],[m.bore,at(1)-.34]]
    turned(w,'barrel','brass',bronze,body,{axis:'z',n:w.detail(38,22,10),wear:.12,dirt:.25})
    turned(w,'bore','brass',0x15120d,[[m.bore*.98,at(1)-.33],[0,at(1)-.32]],{axis:'z',n:w.detail(20,12,8),wear:0})
    turned(w,'trunnions','brass',bronze,[[0,-.245],[.046,-.245],[.046,.245],[0,.245]],{axis:'x',n:w.detail(18,12,8)})
    if (w.lod!=='far') {
      for (const s of signs) w.sweep('dolphin.'+s,'brass',bronze,path(w.detail(12,7,4),t=>[s*.055,.105+.075*sin(t*PI),-.12+.26*t]),t=>.012+.007*sin(t*PI),{n:w.detail(8,6,4)})
      turned(w,'vent','brass',0x1a1610,[[.016,.137],[.016,.143],[0,.143]],{at:[0,0,at(.10)],n:w.detail(12,8,6)})
    }
    w.frame=null
    // Two cheeks of elm plank run back and down to the trail.
    const knee=[.80,-.62],nose=[.86,.58],tail=[.13,m.trail+.02]
    for (const s of signs) {
      const x=s*.178,o={side:[1,0,0],cut:.008,rough:.0008}
      beam(w,'cheek.'+s,[x,nose[0],nose[1]],[x,knee[0],knee[1]],[.075,.27],{...o,color:tone(w,s+3,grey),key:s+3})
      beam(w,'tail.'+s,[x,knee[0]+.01,knee[1]+.09],[s*.15,tail[0],tail[1]],[.075,.25],{...o,color:tone(w,s+3,grey),key:s+5,taper:.98})
      // Iron straps, cap square over the trunnion and forelock bolts.
      if (w.lod!=='far') {
        w.sweep('cap.'+s,'steel',iron,path(w.detail(10,6,4),t=>[x,ty+.054*sin(t*PI)+.004,tz+.054*cos(t*PI)]),[.006,.036],{n:w.detail(6,5,4),normal:[0,1,0],wear:.5})
        for (const [k,f] of [.18,.52,.86].entries()) {
          const c=[x,mix(knee[0],tail[0],f),mix(knee[1],tail[1],f)]
          beam(w,'strap.'+s+'.'+k,[c[0]+s*.041,c[1]-.12,c[2]-.05],[c[0]+s*.041,c[1]+.125,c[2]+.055],[.006,.045],{side:[1,0,0],name:'steel',color:iron,cut:.001,rough:0,key:k})
          for (const q of [-1,1]) b.ball('bolt.'+s+'.'+k+'.'+q,'steel',[c[0]+s*.046,c[1]+q*.085,c[2]+q*.038],w.detail(.012,.012,.012),{color:iron,n:w.detail(8,6,5)})
        }
      }
    }
    for (const [k,[y,z,h]] of [[.80,.42,.16],[.62,-.80,.14],[.34,-1.62,.13],[.17,m.trail+.13,.14]].entries()) beam(w,'transom.'+k,[-.15,y,z],[.15,y,z],[.11,h],{side:[0,0,1],color:tone(w,k+20,oak),key:k+20})
    beam(w,'shoe',[-.19,.032,m.trail+.12],[.19,.032,m.trail+.12],[.24,.064],{side:[0,0,1],color:tone(w,25,oak),key:25,cut:.01})
    // Quoin under the breech, bed plank and handspike.
    beam(w,'bed',[0,.735,-.86],[0,.775,-.15],[.24,.05],{side:[1,0,0],color:tone(w,26,oak),key:26});beam(w,'quoin',[0,.782,-1.0],[0,.775,-.70],[.16,.085],{side:[1,0,0],color:tone(w,27,oak),key:27,taper:.7})
    hoop(w,'ring',[0,.235,m.trail-.02],.068,.011,{axis:'x'})
    beam(w,'axle',[-m.track+.05,R,0],[m.track-.05,R,0],[.13,.15],{side:[0,0,1],color:tone(w,28,oak),key:28})
    beam(w,'bolster',[-.21,R+.10,.0],[.21,R+.10,.0],[.14,.10],{side:[0,0,1],color:tone(w,29,oak),key:29})
    for (const s of signs) {
      wheel(w,'wheel.'+s,[s*m.track,R,0],R,{width:.075,spokes:w.detail(12,12,10),hub:.13,key:s+30,color:tone(w,s+30,grey)})
      turned(w,'arm.'+s,'wood',tone(w,33,oak),[[0,-.14],[.034,-.14],[.030,.14],[0,.14]].map(([r,y])=>[r,y]),{at:[s*m.track,R,0],axis:'x',n:w.detail(14,9,6)})
      if (w.lod!=='far') pole(w,'linch.'+s,[s*(m.track+.133),R-.055,0],[s*(m.track+.133),R+.06,0],.007,{name:'steel',color:iron,bow:0,n:6,steps:1})
    }
  },
  shotPile(w,b,m) {
    const H=m.half,r=m.radius,base=m.rim*.4
    for (const s of signs) { beam(w,'side.x.'+s,[-H,m.rim/2,s*(H-.03)],[H,m.rim/2,s*(H-.03)],[.06,m.rim],{side:[0,0,1],color:tone(w,s+2,grey),key:s+2});beam(w,'side.z.'+s,[s*(H-.03),m.rim/2,-H+.06],[s*(H-.03),m.rim/2,H-.06],[.06,m.rim],{side:[1,0,0],color:tone(w,s+6,grey),key:s+6}) }
    block(w,'floor','wood',tone(w,9,oak),[[.004,H-.06,H-.06],[base,H-.06,H-.06]],{})
    // Every ball rests in the hollow between four below it.
    const p=2*r+.012
    for (let j=0;j<m.rows;j++) for (let i=0;i<m.rows-j;i++) for (let k=0;k<m.rows-j;k++) {
      const c=(m.rows-1-j)/2,key=j*20+i*5+k,f=rnd(w.seed,key)
      b.ball('shot.'+j+'.'+i+'.'+k,'clay',[(i-c)*p,base+r+j*r*sqrt(2),(k-c)*p],r,{color:f<.3?0x4d4038:f<.65?0x3b3a39:0x474341,n:w.detail(14,9,6)})
    }
  },
  gabion(w,b,m) {
    const {radius:R,height:H,stakes:N}=m,rods=[0x7d6446,0x6b543a,0x8c7353,0x5f4b35]
    for (let i=0;i<N;i++) { const a=i/N*TAU,h=i%3?m.stake-.02-.09*rnd(w.seed,i):m.stake;pole(w,'stake.'+i,[R*cos(a),0,R*sin(a)],[R*cos(a),h,R*sin(a)],[.017,.013],{color:tone(w,i,rods),key:i,bow:0,n:w.detail(7,5,4),steps:1}) }
    if (b.near) for (let i=0;i<N;i++) {
      const a=i/N*TAU
      cord(w,'lash.'+i,path(32,t=>[R*cos(a)+.031*cos(t*TAU*3),H-.082+.044*t,R*sin(a)+.031*sin(t*TAU*3)]),.005)
    }
    // Rods pass before one stake and behind the next, the row above the other way round.
    if (w.lod==='far') {
      w.skin('weave','wood',rods[0],N*2,10,(u,v,i,j)=>{const a=u*TAU,r=R+(j%2?.020:.004);return [r*cos(a),.01+v*(H-.02),-r*sin(a),u*9,v*4,(j%2?.95:.45)+.12*rnd(w.seed,i%(N*2)+j*31)]},{seam:true,wear:0,dirt:.15})
      for (const y of [.05,H-.06]) w.sweep('hoop.'+y,'wood',rods[1],path(N*2,(t)=>[(R+.022)*cos(t*TAU),y,(R+.022)*sin(t*TAU)]),.011,{closed:true,n:4,wear:0})
    } else {
      const rows=w.detail(36,20,1),p=(H-.03)/rows
      for (let j=0;j<rows;j++) {
        const k=rnd(w.seed,j+60),y=.02+j*p
        w.sweep('rod.'+j,'wood',tone(w,j+20,rods),path(N*w.detail(4,2,2),t=>{const a=t*TAU,q=R+w.detail(.022,.012,.012)*cos(a*N/2+j*PI);return [q*cos(a),y+.004*sin(a*3+k*9),q*sin(a)]}),p*mix(.50,.60,k),{closed:true,n:w.detail(6,4,4),wear:0,dirt:.1})
      }
      w.skin('fill.side','earth',0x4a3b29,N,1,(u,v)=>[(R-.03)*cos(u*TAU),v*(H-.02),-(R-.03)*sin(u*TAU),u*9,v*3,.5],{seam:true,wear:0,dirt:0})
    }
    w.skin('fill','earth',0x6a563b,w.detail(24,16,10),w.detail(6,4,2),(u,v)=>{const r=(R-.015)*v,n=rnd(w.seed,Math.round(u%1*8)+Math.round(v*4)*11);return [r*cos(u*TAU),H-.04+.055*(1-v*v)+.02*n*v*(1-v)*4,-r*sin(u*TAU),r*cos(u*TAU)/.28,r*sin(u*TAU)/.28,.75+.4*n]},{seam:true,centre:true,reverse:true,wear:0,dirt:0})
  },
  budgeBarrel(w,b,m) {
    const R=m.radius,H=m.height
    const bulge=y=>{const t=(y-H/2)/(H/2);return R*(1-.17*t*t)},N=w.detail(20,14,12)
    turned(w,'staves','wood',0x94703f,[[0,.004],[bulge(0)-.012,.004],[bulge(0)-.010,0],...path(w.detail(8,4,2),t=>[bulge(H*t),H*t])],{crisp:false,n:N*w.detail(3,1,1),light:u=>(w.lod==='near'&&abs((u*N)%1-.5)>.42?.55:.86)+.2*rnd(w.seed,Math.floor((u%1)*N+.001))})
    // Split ash hoops cannot strike a spark.
    for (const [k,y] of [.05,.10,.15,.33,.38,.43].entries()) w.sweep('hoop.'+k,'wood',tone(w,k+3,[0x8a6b40,0x9b7a4a,0x7c6039]),path(w.detail(40,28,24),t=>[(bulge(y)+.005)*cos(t*TAU),y,(bulge(y)+.005)*sin(t*TAU)]),.010,{closed:true,n:w.detail(6,5,4),wear:.1})
    // Leather neck, gathered under a cord and open at the top like a ruff.
    const n=w.detail(44,24,12),rows=[[R*.85,H-.055],[R*.86,H+.01],[R*.70,H+.065],[.050,H+.125],[.042,H+.14],[.075,H+.17],[.115,m.neck]]
    w.skin('neck','cloth',leather,n,rows.length-1,(u,v,i,j)=>{const [r,y]=rows[j],f=j>1?.16*Math.min(1,(j-1)/2)*cos(u*TAU*11):0,q=r*(1+f*.9);return [q*sin(u*TAU),y-(j===rows.length-1?.012*abs(sin(u*TAU*5.5)):0),q*cos(u*TAU),u*4,v*1.2,.80+.9*f]},{seam:true,wear:.3,dirt:.1})
    cord(w,'tie',path(w.detail(26,16,9),t=>[.052*cos(t*TAU*2),H+.128+.012*t,.052*sin(t*TAU*2)]),.006)
    if (!b.far) {
      cord(w,'knot',path(28,t=>[.052+.009*sin(2*t*TAU),H+.136+.012*sin(t*TAU),.017*cos(t*TAU)]),.005)
      w.sweep('seam','cloth',0x392519,rows.slice(0,5).map(([r,y])=>[0,y,r*(y>H+.01?1.144:1)]),.0025)
    }
    cord(w,'tie.end',[[.05,H+.135,.01],[.10,H+.10,.03],[.135,H+.045,.045],[.17,H+.012,.05]],.006)
  },
  fireBasket(w,b,m) {
    const F=m.foot,P=m.post,R=m.radius,T=m.rim
    beam(w,'foot.x',[-F,.055,0],[F,.055,0],[.12,.11],{side:[0,0,1],color:tone(w,1,grey),key:1,cut:.01});for (const s of signs) beam(w,'foot.z.'+s,[0,.055,s*.06],[0,.055,s*F],[.12,.11],{side:[1,0,0],color:tone(w,2,grey),key:s+3,cut:.01})
    beam(w,'post',[0,.10,0],[0,P,0],[.12,.12],{side:[1,0,0],color:tone(w,5,grey),key:5,cut:.018})
    for (const [i,[x,z]] of [[1,0],[-1,0],[0,1],[0,-1]].entries()) beam(w,'brace.'+i,[x*.36,.10,z*.36],[x*.045,.56,z*.045],[.055,.055],{side:[abs(z),0,abs(x)],color:tone(w,i+6,oak),key:i+6})
    turned(w,'socket','steel',iron,[[.088,P-.14],[.092,P-.14],[.092,P+.012],[0,P+.012]],{n:w.detail(16,10,8)})
    // Flat bars bend out from the socket and carry three hoops.
    const n=w.detail(12,10,8),prof=t=>[mix(.05,R,Math.min(1,t*2.2)**.7),P+.01+(T-P-.01)*t]
    for (let i=0;i<n;i++) { const a=i/n*TAU;w.sweep('bar.'+i,'steel',iron,path(w.detail(8,5,3),t=>{const [r,y]=prof(t);return [r*cos(a),y,r*sin(a)]}),[.006,.012],{n:w.detail(6,5,4),normal:[-sin(a),0,cos(a)],wear:.5}) }
    for (const [k,t] of [.32,.66,.97].entries()) hoop(w,'hoop.'+k,[0,prof(t)[1],0],prof(t)[0]+.006,.008)
    // Charred billets stand in the ash, the longest set the full height.
    for (let i=0,N=w.detail(9,7,5);i<N;i++) { const a=i/N*TAU+rnd(w.seed,i),q=R*(.30+.35*(i%2)),h=i?T-.02+.06*rnd(w.seed,i+9):T+.068;pole(w,'billet.'+i,[q*.6*cos(a),P+.07,q*.6*sin(a)],[q*cos(a+.5),h,q*sin(a+.5)],[.030,.024],{color:i%3?char[i%3]:bark[0],key:i+40,steps:w.detail(4,3,1),bow:.01}) }
    w.skin('ash','earth',0x3a3632,w.detail(18,12,8),2,(u,v)=>[R*.86*v*cos(u*TAU),P+.12+.03*(1-v),-R*.86*v*sin(u*TAU),u,v,.8],{seam:true,centre:true,reverse:true,wear:0,dirt:0})
  },
  mountingBlock(w,b,m) {
    const X0=m.steps*m.going/2,D=m.depth,limestone=[0x887f6c,0x948b78,0x787263]
    for (let i=0;i<m.steps;i++) {
      const W=(m.steps-i)*m.going,x0=X0-W,n=m.steps-i,y=i*m.rise
      let x=x0
      for (let k=0;k<n;k++) {
        const e=k===n-1?X0:x0+(k+1)*m.going+(rnd(w.seed,i*7+k)-.5)*.10,key=i*7+k+3,top=y+m.rise,worn=k===0
        // Point-tool dressing left on the exposed faces of the risers.
        const marks=w.detail(29,15,0)
        if (worn) for (let j=0;j<marks;j++) {
          const z=((j+rnd(w.seed,31*j+key)*.55)/marks-.5)*(D-.092),base=y+.035+.039*rnd(w.seed,j+key)
          w.skin('chisel.'+i+'.'+j,'clay',0x635c50,1,2,(u,v)=>[
            x+.0016,base+v*(.042+.048*rnd(w.seed,51*j+key)),z+v*.021+u*.004*sin(v*PI),u,v,.85+.3*v
          ])
        }
        // Tread of the open step is hollowed by boots.
        if (worn) {
          const U=w.detail(14,8,3),V=w.detail(16,9,3),L=e-x-.004,c=(x+e)/2
          block(w,'stone.'+i+'.'+k,'clay',tone(w,key,limestone),[[y,L/2-.012,D/2-.012,c,0],[y+.012,L/2,D/2,c,0],[top-.024,L/2,D/2,c,0]],{cut:.012,wear:.1})
          const lid=(u,v)=>{const g=sin(u*PI)*sin(v*PI),e2=Math.min(u,1-u,v,1-v);return [c+(.5-u)*(L-.012*(1-Math.min(1,e2*30))),top-.018*g**.8-.010*(1-Math.min(1,e2*22)),(v-.5)*(D-.012)]}
          w.skin('tread.'+i,'clay',tone(w,key,limestone),U,V,(u,v,a,b)=>{
            const p=lid(u,v),traffic=sin(u*PI)*sin(v*PI)
            return [...p,p[0]/.28,p[2]/.28,.75+.43*traffic+.14*rnd(w.seed,a*53+b+i)]
          },{wear:.35,dirt:.24})
          for (const s of [0,1]) { w.skin('edge.x.'+i+'.'+s,'clay',tone(w,key,limestone),V,1,(u,v)=>{const p=lid(s,s?u:1-u);return [p[0],mix(top-.024,p[1],v),p[2],p[2]/.28,v*.1,.95]},{wear:.1});w.skin('edge.z.'+i+'.'+s,'clay',tone(w,key,limestone),U,1,(u,v)=>{const p=lid(s?1-u:u,s);return [p[0],mix(top-.024,p[1],v),p[2],p[0]/.28,v*.1,.95]},{wear:.1}) }
          // One true corner keeps the surveyed height at the back of the top step.
          if (i===m.steps-1) block(w,'arris','clay',tone(w,key,limestone),[[top-.026,L/2,.03,c,-D/2+.032],[top,L/2-.004,.026,c,-D/2+.032]],{cut:.006})
        } else {
          const a=(e-x)/2-.003,c=(x+e)/2
          block(w,'stone.'+i+'.'+k,'clay',tone(w,key,limestone),[
            [y,a-.009,D/2-.01,c],[y+.012,a,D/2,c],[top-.014,a,D/2,c],[top,a-.012,D/2-.012,c]
          ],{cut:.019,dirt:.28})
        }
        x=e
      }
    }
  },
  stoneSledge(w,b,m) {
    const H=m.half
    for (const s of signs) {
      beam(w,'runner.'+s,[s*H,.075,m.back],[s*H,.075,m.front-.30],[.11,.15],{side:[1,0,0],color:tone(w,s+2,oak),key:s+2,cut:.012})
      beam(w,'nose.'+s,[s*H,.075,m.front-.33],[s*H,.20,m.front+.02],[.11,.13],{side:[1,0,0],color:tone(w,s+2,oak),key:s+5,cut:.02,taper:.86})
    }
    for (let i=0;i<4;i++) { const z=mix(m.back+.10,m.front-.36,i/3);beam(w,'cross.'+i,[-H-.08,.18,z],[H+.08,.18,z],[.10,.07],{side:[0,0,1],color:tone(w,i+10,oak),key:i+10,cut:.008}) }
    pole(w,'bar',[-H,.20,m.front-.02],[H,.20,m.front-.02],.028,{color:tone(w,16,oak),key:16,bow:0})
    for (let i=0;i<4;i++) beam(w,'board.'+i,[(i-1.5)*.19,.2225,m.back+.04],[(i-1.5)*.19,.2225,m.front-.32],[.165,.015],{side:[1,0,0],color:tone(w,i+20,grey),key:i+20,cut:.003})
    // Two long blocks below, one across them.
    dressed(w,'block.0',[-.185,.231,-.18],[.33,.22,1.18],31);dressed(w,'block.1',[.185,.231,-.12],[.34,.21,1.02],32);dressed(w,'block.2',[0,.452,-.22],[.62,.206,.46],33)
    // Drag rope from both runners, laid out in front.
    cord(w,'rope',path(w.detail(40,20,9),t=>{const a=(t-.5)*2,x=H*Math.sign(a)*abs(a)**.6;return [x,mix(.022,.20,abs(a)**5),mix(1.385,m.front-.02,abs(a)**2.2)]}),.015,{n:w.detail(8,6,4)})
    for (const s of signs) hoop(w,'tie.'+s,[s*(H-.07),.20,m.front-.02],.040,.013,{axis:'x',color:0xa68a5c})
  },
  masonBanker(w,b,m) {
    const [X0,Z0]=m.half,T=m.top,[sx,sy,sz]=m.stone
    for (const x of signs) for (const z of signs) beam(w,'leg.'+x+'.'+z,[x*(X0-.07),0,z*(Z0-.07)],[x*(X0-.07),T-.10,z*(Z0-.07)],[.13,.13],{side:[1,0,0],color:tone(w,x+z*2+5,grey),key:x+z*2+5,cut:.012,rough:0})
    for (const x of signs) beam(w,'tie.'+x,[x*(X0-.07),.18,-Z0+.12],[x*(X0-.07),.18,Z0-.12],[.07,.10],{side:[1,0,0],color:tone(w,x+10,oak),key:x+10})
    for (let i=0;i<4;i++) beam(w,'top.'+i,[-X0,T-.05,(i-1.5)*.16],[X0,T-.05,(i-1.5)*.16],[.152,.10],{side:[0,0,1],color:tone(w,i+14,grey),key:i+14,cut:.007})
    // The lower two thirds are dressed, the waste above is still quarry-faced.
    const c=[-.05,-.05];dressed(w,'ashlar',[c[0],T,c[1]],[sx,sy*.66,sz],41,.006)
    const U=w.detail(30,16,8),V=w.detail(20,11,6),y=T+sy*.66
    w.skin('waste','clay',tone(w,42,ashlar),U,V,(u,v)=>{
      const x=.5-u,z=v-.5,e=Math.min(.5-abs(x),.5-abs(z))*2,h=sy*.34*Math.min(1,e*9)*(1-.42*rnd(w.seed,Math.round(u*9)*13+Math.round(v*6)*7)*Math.min(1,abs(x)*9))
      return [c[0]+x*(sx+.02*Math.min(1,e*9)),y+h,c[1]+z*(sz+.016),x*2.2,z*1.5,.85+.3*rnd(w.seed,Math.round(u*U)*5+Math.round(v*V)*3)]
    },{wear:0,dirt:.05})
    // Beech mallet, two chisels and a square.
    turned(w,'mallet','wood',0xa98455,[[0,.205],[.045,.205],[.062,.225],[.066,.30],[.055,.345],[0,.345]].map(([r,h])=>[r,h-.02]),{at:[0,T+.066,.245],axis:'x',n:w.detail(20,12,8)});pole(w,'mallet.haft',[.02,T+.030,.245],[.20,T+.060,.245],.014,{color:0x9c7a4c,key:50,bow:0,n:w.detail(8,6,5)})
    for (const [i,z] of [.195,.285].entries()) turned(w,'chisel.'+i,'steel',iron,[[0,-.30],[.012,-.298],[.009,-.27],[.008,-.13],[.013,-.115],[.004,-.095],[0,-.095]],{at:[0,T+.013,z],axis:'x',n:w.detail(8,6,5)})
    // Chips fly to both sides.
    for (let i=0,N=w.detail(46,24,8);i<N;i++) { const q=k=>rnd(w.seed,200+i*5+k),a=q(0)*TAU,r=mix(.34,.52,q(1)),s=mix(.012,.034,q(2));stone(w,'chip.'+i,[cos(a)*r*1.04,s*.42,sin(a)*r*.93],[s,s*.42,s*.7],{color:tone(w,i,ashlar),key:i,turn:q(3)*6,n:w.detail(7,6,5)}) }
    for (const s of signs) { stone(w,'chip.x.'+s,[s*.555,.012,.1*s],[.025,.012,.018],{color:ashlar[0],key:s+90,rough:0,n:6});stone(w,'chip.z.'+s,[.1*s,.012,s*.50],[.018,.012,.025],{color:ashlar[1],key:s+93,rough:0,n:6}) }
  },
  hitchingRail(w,b,m) {
    const H=m.half
    for (const s of signs) {
      beam(w,'post.'+s,[s*H,0,0],[s*H,m.post-.045,0],[.14,.14],{side:[1,0,0],color:tone(w,s+2,grey),key:s+2,cut:.016,rough:0})
      block(w,'head.'+s,'wood',tone(w,s+2,grey),[[m.post-.046,.07,.07,s*H,0],[m.post,.035,.035,s*H,0]],{cut:.016})
      stone(w,'wedge.'+s,[s*(H+.03),.05,.03],[.048,.05,.048],{key:s+20,color:0x8b8068,rough:.05})
      for (const y of [m.rail-.087,m.rail+.086]) {
        block(w,'strap.'+s+'.'+y,'steel',iron,[[y-.016,.073,.071,s*H],[y+.016,.073,.071,s*H]],{cut:.016,dirt:.24})
        for (const t of signs) pole(w,'stud.'+s+'.'+y+'.'+t,[s*H,y,t*.069],[s*H,y,t*.074],.012,{name:'steel',color:iron,bow:0,n:6,steps:1})
      }
      beam(w,'knee.'+s,[s*H,m.rail-.39,0],[s*(H-.36),m.rail-.025,0],[.075,.078],{side:[0,0,1],cut:.008,color:tone(w,s+4,grey)})
      for (const t of signs) pole(w,'peg.'+s+'.'+t,[s*H,m.rail,t*.065],[s*H,m.rail,t*.074],.017,
        {name:'wood',color:oak[0],bow:0,n:w.detail(12,8,6),steps:1})
      hoop(w,'ferrule.'+s,[s*(H+.114),m.rail,0],s>0?.046:.050,.006,{axis:'x'})
      // A saddle plate seats the staple against the round underside.
      hoop(w,'saddle.'+s,[s*.45,m.rail,0],.049,.005,{axis:'x'})
      // Rubbed rings on staples through the rail.
      hoop(w,'ring.'+s,[s*.45,m.rail-.092,.052],.036,.006,{axis:'z',n:w.detail(22,14,8)});pole(w,'staple.'+s,[s*.45,m.rail-.048,-.055],[s*.45,m.rail-.052,.060],.007,{name:'steel',color:iron,bow:0,n:6,steps:1})
    }
    pole(w,'rail',[-H-.15,m.rail,0],[H+.15,m.rail,0],[.050,.046],{color:tone(w,8,oak),key:8,bow:0,n:w.detail(14,9,6)})
    // A halter rope left hanging.
    cord(w,'halter',path(w.detail(30,16,8),t=>t<.35?[.10+.02*t,m.rail+.058*cos(t/.35*TAU),.058*sin(t/.35*TAU)]:[.107+.05*(t-.35),mix(m.rail+.058,.52,(t-.35)/.65),.018+.045*sin((t-.35)*4)]),.009,{n:w.detail(7,5,4)})
  },
}
export function emit(b,plan) {
  emitters[plan.kind](crafted(b),b,plan.measures)
}
