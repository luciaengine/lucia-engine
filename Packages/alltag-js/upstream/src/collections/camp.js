import { signs, paintOf } from '../geometry.js'
import { TAU, mix, rnd, path, limit } from '../skin.js'
import { crafted, outdoor, beam, pole, cord, stone, sheet, log, tone, oak, pine, iron, wobble } from '../craft.js'

const {sin,cos,abs}=Math,canvas=0xd6cbb0,rock=[0x8b867a,0x7b7568,0x99917f,0x6f6a60],char=[0x241f1b,0x33291f,0x1a1715]
// Seams every half metre, damp hem and weather streaks on canvas.
const weave=(w,u,h,k=0)=>.95+.05*wobble(w.seed,k,u,2)-(abs((u*4)%1-.5)>.47?.12:0)-.30*Math.exp(-Math.max(0,h)/.16)
const guy=(w,id,a,b,k)=>{
  cord(w,id,[a,[mix(a[0],b[0],.5),mix(a[1],b[1],.5)-.02,mix(a[2],b[2],.5)],b],.006,{n:w.detail(6,4,3)})
  const d=Math.hypot(b[0]-a[0],b[2]-a[2])||1,q=[(b[0]-a[0])/d,(b[2]-a[2])/d]
  beam(w,id+'.peg',[b[0]-q[0]*.03,.006,b[2]-q[1]*.03],[b[0]+q[0]*.045,.17,b[2]+q[1]*.045],[.034,.026],{side:[q[1],0,-q[0]],color:tone(w,k,oak),key:k,cut:.006})
}
function ashBed(w,r,y,n) {
  w.skin('ash','earth',0x5d5650,w.detail(30,20,12),w.detail(6,4,2),(u,v)=>{
    const a=u*TAU,q=r*v*(1+.07*sin(5*a))
    return [q*cos(a),.004+y*(1-v**2)*(1+.18*sin(3*a+v*9)),-q*sin(a),q*cos(a)/.28,q*sin(a)/.28,.65+.65*v+.12*sin(11*a+v*17)]
  },{seam:true,centre:true,reverse:true,dirt:0})
  for (let i=0;i<n;i++) {
    const a=i*2.39996,q=r*.72*Math.sqrt((i+.5)/n),s=.018+.022*rnd(w.seed,i+100)
    stone(w,'coal.'+i,[q*cos(a),y*(1-(q/r)**2)+.012,q*sin(a)],[s*1.2,s*.7,s],{name:'earth',key:i+120,turn:a,color:i%4?tone(w,i,char):0xb84f1f,rough:.22,n:w.detail(7,6,4),dirt:0})
  }
}

// Cross-sections of cleft wood in a unit cell: where the pith was, then the bark
// from angle to angle round it. Corners and flats between are split faces.
const cleft={
  round:{pith:[0,0],arc:[0,TAU],reach:[.5,.5]},
  half:{pith:[0,-.5],arc:[0,TAU/2],reach:[.5,1]},
  quarter:{pith:[-.5,-.5],arc:[0,TAU/4],reach:[1,1]},
  wedge:{pith:[0,-.5],arc:[TAU*.10,TAU*.40],reach:[.62,1]}
}
/** Two rows of billets, cleft into halves, quarters and wedges and laid with their sawn ends outwards. */
function cordwood(w,m) {
  const X=m.length/2-.03,Z=.985,heights=[.172,.150,.166,.148,.160,.150,.139],bark=[0x453a30,0x3a3027,0x524539],heart=[0xb3966f,0xa58860,0xc2a884,0x9a7d5a]
  for (const s of signs) {
    let y=0
    heights.forEach((H,j)=>{
      const n=9+(j*5+(s>0?1:0))%2,cuts=path(n,(t,i)=>i&&i<n?mix(-X,X,t)+.05*(rnd(w.seed,j*31+i+s*400)-.5):mix(-X,X,t)+.03*(rnd(w.seed,j*17+i+s*300)-.5))
      for (let i=0;i<n;i++) {
        const k=(s>0?1000:2000)+j*20+i,r=q=>rnd(w.seed,k*13+q),pick=r(0),kind=pick<.13?'round':pick<.45?'half':pick<.85?'quarter':'wedge',c=cleft[kind],id='billet.'+k
        const W=(cuts[i+1]-cuts[i])*1.12,h=H*1.13*(kind==='round'?.98:1),fx=r(1)<.5?-1:1,fy=j&&r(2)<.45?-1:1,turn=(kind==='round'?TAU*r(3):(r(3)-.5)*.16)*(j?1:.2),cx=(cuts[i]+cuts[i+1])/2,cy=y+H/2
        const N=kind==='round'?w.detail(12,7,5):w.detail(7,4,2),out=s*(i===3&&j===2?Z:Z-.09*r(4)),drift=[.02*(r(5)-.5),.012*(r(6)-.5)]
        const place=([p,q],t)=>{
          const e=(p*Math.cos(turn)-q*Math.sin(turn))*W*fx,f=(p*Math.sin(turn)+q*Math.cos(turn))*h*fy,k=1-.05*t
          return [Math.max(-X-.03,Math.min(X+.03,cx+e*k+drift[0]*t)),Math.max(0,Math.min(1.094,cy+f*k+drift[1]*t)),mix(out,s*.02,t)]
        }
        const rim=path(N,t=>{const a=mix(...c.arc,t),b=1+(kind==='round'?.05:.035)*Math.sin(a*3+k);return [Math.max(-.5,Math.min(.5,c.pith[0]+c.reach[0]*b*Math.cos(a))),Math.max(-.5,Math.min(.5,c.pith[1]+c.reach[1]*b*Math.sin(a)))]})
        const flat=kind==='round'?[]:kind==='half'?[rim.at(-1),rim[0]]:[rim.at(-1),c.pith,c.pith,rim[0]],turned=(s>0)===(fx*fy>0),steps=w.detail(3,2,1)
        const long=(points,name,color,light,o)=>w.skin(name,'wood',color,points.length-1,steps,(_,t,a)=>[...place(points[a],t),t*3.4+r(7),a*.32+r(8),light(a,t)],{reverse:turned,...o})
        long(rim,id+'.bark',tone(w,k,bark),(a,t)=>.72+.40*rnd(w.seed,k*7+a)+.10*Math.sin(t*9+a),{seam:kind==='round',wear:.05})
        if (flat.length) long(flat,id+'.split',tone(w,k+3,heart),(a,t)=>.86+.22*rnd(w.seed,k*5+(a>>1)),{wear:.05})
        // Growth rings run round the pith of the whole trunk.
        const all=kind==='round'?rim:[...rim,...(kind==='half'?[]:[c.pith])],R=Math.max(...rim.map(([p,q])=>Math.hypot((p-c.pith[0])*W,(q-c.pith[1])*h)))
        const hub=kind==='half'?rim[0]:[0,1].map(axis=>all.reduce((sum,p)=>sum+p[axis],0)/all.length)
        const ring=[...all,all[0]]
        w.skin(id+'.end','endgrain',tone(w,k+5,heart),ring.length-1,1,(_,v,a)=>{const g=ring[a],p=[mix(hub[0],g[0],v),mix(hub[1],g[1],v)];return [...place(p,0),.5+.48*(p[0]-c.pith[0])*W/R,.5+.48*(p[1]-c.pith[1])*h/R,.88+.24*r(9)]},{centre:true,seam:true,reverse:turned,wear:.05,dirt:.1})
      }
      y+=H
    })
  }
  // No light passes between the two rows.
  for (const s of signs) w.skin('shadow.'+s,'wood',0x1a1510,1,1,(u,v)=>[mix(-X,X,u)*.97,mix(.01,1.0,v),s*.035,u,v],{reverse:s<0,wear:0,dirt:0})
  for (const x of signs) for (const z of signs) pole(w,'stake.'+x+'.'+z,[x*.715,0,z*.62],[x*(m.length/2+.003),1.09,z*(.60+.05*x)],[.024,.019],{color:tone(w,x+z*2+5,oak),key:x+z*2+6,steps:w.detail(4,3,1),bow:.006})
}

const emitters={
  ridgeTent(w,b,m) {
    const {half:B,length:L,ridge:H}=m
    const ridge=s=>H-.10*(1-s*s)
    for (const q of signs) {
      sheet(w,'slope.'+q,canvas,w.detail(28,16,8),w.detail(16,10,6),(u,v)=>{
        const s=2*u-1,x=q*(B*v**1.06-.10*sin(Math.PI*v)*(1-.5*s*s)+.018*sin(u*TAU*3)*v)
        return [x,Math.max(.004,ridge(s)*(1-v)+.012*sin(u*TAU*4+q)*sin(Math.PI*v)),s*L/2*(1+.05*v)]
      },{size:[L,2.4],light:(u,v)=>weave(w,u,H*(1-v),q+4),reverse:q<0})
      // Rear gable is closed, the front pair swings back with the door state.
      sheet(w,'rear.'+q,canvas,w.detail(10,6,3),w.detail(12,8,4),(u,v)=>
        [q*B*v*u,Math.max(.004,H*(1-v)),-L/2*(1+.05*v)-.03*sin(Math.PI*v)*u],{size:[1.4,2.4],light:(u,v)=>weave(w,u*.4,H*(1-v),9),reverse:q>0})
      pole(w,'pole.'+q,[0,0,q*L/2],[0,m.pole,q*L/2],.032,{color:tone(w,q+2,pine),key:q+3,bow:.002})
      guy(w,'guy.end.'+q,[0,H+.05,q*L/2],[0,0,q*m.guy[1]],q+20)
      for (let i=0;i<4;i++) {
        const z=mix(-L/2,L/2,i/3)
        guy(w,'guy.'+q+'.'+i,[q*B*.62,H*.40,z],[q*m.guy[0],0,z*1.05],30+i+q*5)
      }
    }
    w.rig='doors'
    const flap=(q,open)=>(u,v)=>{
      // Free edge folds outward and gathers beside the slope.
      const inner=limit(open*v*.92),x=q*B*v*mix(inner,1,u),fold=open*(1-u)*v
      // Keep the ripple slope below the slope of the gathered cloth.
      const ripple=Math.min(.03*open,B*(1-inner)/(TAU*2.5))
      return [x+q*ripple*sin(u*TAU*2.5)*v,Math.max(.004,H*(1-v)),L/2*(1+.05*v)+.02+.34*(fold+open*sin(u*TAU*2)*v/(2*TAU))]
    }
    const grids=signs.map(q=>[q,w.detail(14,9,5),w.detail(14,9,5)])
    // Start with the same unfolded grid for every opening angle.
    for (const [q,nu,nv] of grids) sheet(w,'door.'+q,0xc9bd9f,nu,nv,flap(q,0),{size:[1.4,2.4],light:(u,v)=>weave(w,u*.4,H*(1-v),12)*(.9+.12*sin(u*TAU*2)),reverse:q<0})
    w.rig='fixed'
    b.bindings.set('doors',mesh=>{
      let last=0
      const g=mesh.geometry,p=g.attributes.position
      return ({state})=>{
        if (state.open===last) return
        last=state.open
        let k=0
        for (const [q,nu,nv] of grids) for (let j=0,f=flap(q,last);j<=nv;j++) for (let i=0;i<=nu;i++) p.setXYZ(k++,...f(i/nu,j/nv))
        p.needsUpdate=true
        g.computeVertexNormals();g.computeBoundingBox();g.computeBoundingSphere()
      }
    })
    pole(w,'ridge',[0,H-.055,-L/2-.18],[0,H-.055,L/2+.18],.030,{color:tone(w,5,pine),key:8,bow:.001})
  },
  roundTent(w,b,m) {
    const {radius:r,wall,peak}=m,n=16,k=w.detail(6,4,2),N=n*k,stripe=paintOf(w.plan)
    const sag=a=>abs(sin(a*n/2)),colour=i=>i%2?stripe:0xdccfae
    const ring=(a,R,y,hang,pull)=>[(R-pull*sag(a))*sin(a),y-hang*sag(a),(R-pull*sag(a))*cos(a)]
    const rows=w.detail(10,7,4)
    for (let i=0;i<n;i++) {
      const at=u=>TAU*(i+u)/n,shade=u=>.90+.10*sin(Math.PI*u)
      sheet(w,'roof.'+i,colour(i),k,rows,(u,v)=>ring(at(u),mix(.07,r*1.07,v),wall+(peak-wall)*(1-v)**1.28,.05*4*v*(1-v),.10*v),
        {size:[.9,3.4],light:(u,v)=>shade(u)*(.92+.08*v)})
      const scallop=u=>wall-.21-.09*abs(cos(Math.PI*u))**.6*0-.10*sin(Math.PI*u)
      sheet(w,'valance.'+i,colour(i+1),w.detail(8,6,4),2,(u,v)=>ring(at(u),r*(1.07+.03*v),mix(wall,scallop(u),v),0,.10-.02*v),{size:[.9,.3],reverse:true,light:shade})
      const front=i===0||i===n-1
      if (!front) sheet(w,'wall.'+i,0xd6cbb0,k,w.detail(6,4,2),(u,v)=>{
        const a=at(u),q=r*(1+.05*v)-.05*v*sag(a)+.025*v*sin(a*n*1.5)
        return [q*sin(a),Math.max(.004,wall*(1-v)),q*cos(a)]
      },{size:[.9,1.4],light:(u,v)=>shade(u)*weave(w,u,wall*(1-v),3)})
      else {
        // The two door cloths are drawn back and gathered at the jambs.
        const s=i===0?1:-1
        sheet(w,'door.'+s,0xcabf9f,w.detail(16,10,6),w.detail(6,4,2),(u,v)=>{
          const gap=m.door*v**1.3/r,a=s*mix(gap*.9,TAU/n,u),q=r*(1+.05*v)+.05*sin(u*TAU*3)*v
          return [q*sin(a),Math.max(.004,wall*(1-v)),q*cos(a)]
        },{size:[.9,1.4],light:(u,v)=>weave(w,u*.4,wall*(1-v),5)*(.88+.14*sin(u*TAU*3)),reverse:s<0})
      }
      if (i%2===0) {
        const a=TAU*(i+1)/n-TAU/n/2*0+0,q=TAU*(i/2+.5)/8
        guy(w,'guy.'+i,[r*1.07*sin(q),wall,r*1.07*cos(q)],[m.guy*sin(q),0,m.guy*cos(q)],40+i+Math.round(a*0))
      }
    }
    pole(w,'mast',[0,0,0],[0,peak+.35,0],[.05,.032],{color:tone(w,2,pine),key:5,bow:.001})
    b.lathe('finial','brass',[[.032,peak+.30],[.055,peak+.33],[.055,peak+.36],[.13,peak+.47],[.125,peak+.56],[.09,peak+.64],[.03,peak+.70],[.012,peak+.80],[0,peak+.95]],{color:0xb58f45,n:b.detail(28,16,10),wear:.2})
    b.lathe('cap','cloth',[[.20,peak-.13],[.10,peak-.01],[.035,peak+.09]],{color:stripe,n:b.detail(32,20,12)})
  },
  shadeSail(w,b,m) {
    const [X,Z]=m.half,eave=t=>mix(m.ridge,m.eave,abs(t))
    sheet(w,'sail',canvas,w.detail(36,20,10),w.detail(28,16,8),(u,v)=>{
      const s=2*u-1,t=2*v-1
      // Between its ties the edge draws in, the middle hangs.
      const pullX=.10*(1-t*t)*abs(t)*2.6,pullZ=.12*(1-s*s)
      return [s*(X-pullX*s*s),eave(t)-m.sag*(1-s*s)*(1-.35*t*t)+.010*sin(s*9+t*5),t*(Z-pullZ*t*t)]
    },{size:[2*X,2*Z],light:(u,v)=>.94+.05*wobble(w.seed,3,u+v,2)-(abs((u*5)%1-.5)>.48?.12:0)})
    for (const a of signs) for (const c of [-1,0,1]) {
      const x=a*X,z=c*Z,h=eave(c)
      pole(w,'pole.'+a+'.'+c,[x,0,z],[x,h+.10,z],[.036,.028],{color:tone(w,a*3+c+9,pine),key:a*3+c+11,bow:.003})
      cord(w,'tie.'+a+'.'+c,path(w.detail(30,18,10),t=>[x+.034*cos(t*TAU*3),h-.018+.036*t,z+.034*sin(t*TAU*3)]),.005,{n:w.detail(6,4,3)})
      guy(w,'guy.'+a+'.'+c,[x,h+.05,z],[a*(X+.50),0,z+(c?c*.45:0)],a*3+c+30)
    }
  },
  firePit(w,b,m) {
    ashBed(w,.46,m.bed,w.detail(46,26,12))
    for (let i=0;i<13;i++) {
      const a=TAU*i/13,r=.105*(.85+.35*rnd(w.seed,i)),y=r*.72
      stone(w,'stone.'+i,[m.radius*cos(a),y,-m.radius*sin(a)],[r,y,r*1.15],{key:i+3,turn:a,color:tone(w,i+30,rock),rough:.09,n:w.detail(12,10,8)})
    }
    for (let i=0;i<7;i++) {
      const a=TAU*(i+.4*rnd(w.seed,i+60))/7,c=cos(a),s=sin(a),r=.034+.014*rnd(w.seed,i+70)
      log(w,'log.'+i,[.40*c,.05+r,.40*s],[-.07*c,.27+.012*i-r*.4,-.07*s],r,{key:i+80,n:w.detail(10,7,5),skinTone:i%2?0x2b231d:0x5a4433,dirt:0})
    }
  },
  kettleTripod(w,b,m) {
    const A=m.apex,feet=[0,1,2].map(i=>.5+i*TAU/3)
    feet.forEach((a,i)=>pole(w,'pole.'+i,[m.foot*cos(a),.011,m.foot*sin(a)],[-.07*cos(a),A+.12,-.07*sin(a)],[.030,.022],{color:tone(w,i,pine),key:i+3,bow:.003}))
    cord(w,'lashing',path(w.detail(90,54,28),t=>[.062*cos(t*TAU*6),A-.045+.075*t,.062*sin(t*TAU*6)]),.0075,{n:w.detail(7,5,4)})
    // Chain links are drawn through the hook, so they stay with the poles.
    const link=(id,y,k,rig,h=.030)=>{
      const x=k%2?1:0,p=path(w.detail(14,10,6),t=>{const c=.011*cos(t*TAU),s=h*sin(t*TAU);return [x?c:0,y+s,x?0:c]})
      w.rig=rig
      w.sweep(id,'steel',iron,p,.0038,{closed:true,n:w.detail(7,5,3),normal:x?[0,0,1]:[1,0,0]})
      w.rig='fixed'
    }
    const [R,H]=m.pot,y=m.bottom,top=A-.04,bow=y+H+.215
    const n=Math.round((top-bow-m.travel-.02)/.048)
    for (let i=0;i<n;i++) link('chain.'+i,top-.03-i*.048,i,'fixed')
    const end=top-.03-(n-1)*.048
    // A toothed hanger slides in the last ring and carries the bow.
    w.rig='pot'
    beam(w,'hanger',[0,bow,0],[0,end+.02,0],[.026,.006],{name:'steel',color:iron,cut:.001,rough:0,side:[1,0,0]})
    for (let i=0;i<8;i++) b.rod('hanger.tooth.'+i,'steel',[.010,bow+.06+i*.05,0],[.030,bow+.068+i*.05,0],.004,{rig:'pot',color:iron})
    b.lathe('pot','steel',[[0,y],[.12,y+.006],[.22,y+.04],[.29,y+.12],[R,y+.22],[R-.01,y+.31],[R-.035,y+.36],[R-.02,y+.385],[R-.005,y+H],
      [R-.018,y+H],[R-.034,y+.383],[R-.048,y+.355],[R-.024,y+.30],[R-.014,y+.22],[.275,y+.125],[.21,y+.052],[0,y+.016]],
      {rig:'pot',color:0x4a4640,n:b.detail(56,32,18),wear:.18,dirt:(x,h)=>.7*limit((y+.2-h)/.2)})
    const bail=path(w.detail(24,16,9),t=>{const a=Math.PI*t;return [(R-.01)*cos(a),y+.35+(bow-y-.35)*sin(a),0]})
    w.sweep('bail','steel',iron,bail,.0075,{n:w.detail(9,6,4),normal:[0,0,1],wear:.4})
    for (const s of signs) b.ring('ear.'+s,'steel',[s*(R-.008),y+.355,0],.018,.006,{rig:'pot',axis:[0,0,1],color:iron,n:b.detail(18,12,8)})
    w.rig='fixed'
  },
  logStack(w,b,m) {
    if (m.split) return cordwood(w,m)
    for (let j=0;j<m.rows;j++) for (let i=0;i<9-j;i++) {
      const k=j*10+i,r=m.radius*(.93+.07*rnd(w.seed,k)),d=.05*(rnd(w.seed,k+200)-.5),z=(i-(8-j)/2)*m.pitch,y=.105+j*.177
      log(w,'log.'+k,[-m.length/2+d,y,z],[m.length/2+d,y+.004,z],r,{key:k+1,n:w.detail(12,8,8)})
    }
    for (const x of signs) for (const z of signs) pole(w,'stake.'+x+'.'+z,[x*.5,0,z*.945],[x*.5,.62,z*.965],[.026,.020],{color:tone(w,x+z*2+5,oak),key:x+z*2+6,steps:3})
  },
  poleRack(w,b,m) {
    const X=m.width/2
    for (const s of signs) {
      beam(w,'sole.'+s,[s*X,.035,-.42],[s*X,.035,.42],[.09,.07],{side:[1,0,0],color:tone(w,s+2,oak),key:s+2,cut:.008})
      beam(w,'post.'+s,[s*X,.06,0],[s*X,1.3,0],[.075,.075],{side:[1,0,0],color:tone(w,s+4,oak),key:s+4,cut:.012,taper:.86})
      for (const z of signs) beam(w,'brace.'+s+'.'+z,[s*X,.07,z*.33],[s*X,.46,z*.02],[.04,.045],{side:[1,0,0],color:tone(w,s+z*2+8,pine),key:s+z*2+9})
    }
    beam(w,'rail',[-X-.09,m.rail-.045,.055],[X+.09,m.rail-.045,.055],[.045,.07],{color:tone(w,1,oak),key:12,cut:.006})
    beam(w,'sill',[-X-.05,.085,.20],[X+.05,.085,.20],[.12,.035],{color:tone(w,7,pine),key:13})
    for (let i=0;i<=m.slots;i++) pole(w,'tooth.'+i,[(i-m.slots/2)*m.pitch,m.rail-.045,.07],[(i-m.slots/2)*m.pitch,m.rail+.012,.165],[.013,.010],{color:tone(w,i+20,oak),key:i+20,steps:2,n:w.detail(9,6,4)})
    // Five staves of mixed length stand ready.
    ;[0,1,3,4,6].forEach((slot,i)=>{
      const x=(slot-(m.slots-1)/2)*m.pitch,h=1.26+.05*rnd(w.seed,i+40)
      pole(w,'stave.'+i,[x+.01,.112,.215],[x,h,.095],[.017,.014],{color:tone(w,i+50,pine),key:i+50,bow:.004})
    })
  },
  flagPole(w,b,m) {
    const F=m.foot,[cw,ch]=m.cloth,H=m.height,dye=paintOf(w.plan)
    beam(w,'foot.x',[-F,.045,0],[F,.045,0],[.10,.09],{color:tone(w,1,oak),key:1,cut:.010})
    beam(w,'foot.z.-1',[0,.044,-F],[0,.044,-.048],[.10,.088],{side:[1,0,0],color:tone(w,2,oak),key:2,cut:.010})
    beam(w,'foot.z.1',[0,.044,.048],[0,.044,F],[.10,.088],{side:[1,0,0],color:tone(w,2,oak),key:3,cut:.010})
    for (const [i,[x,z]] of [[1,0],[-1,0],[0,1],[0,-1]].entries()) beam(w,'brace.'+i,[x*.42,.08,z*.42],[x*.03,.52,z*.03],[.045,.045],{side:[Math.abs(z),0,Math.abs(x)],color:tone(w,i+4,oak),key:i+5})
    pole(w,'pole',[0,.05,0],[0,H-.02,0],[.042,.026],{color:tone(w,9,pine),key:12,bow:.0008,n:w.detail(16,10,7)})
    b.ball('knob','brass',[0,H,0],[.042,.040,.042],{color:0xb58f45})
    const wave=(u,v)=>{
      const x=.034+cw*u*(1-.02*u),tip=1-.62*u*.62
      return [x,m.top-.13*cw*u**1.6-ch/2+(.5-v)*ch*tip,(.13*sin(u*7.5-v*1.1)+.045*sin(u*15+v*2))*Math.min(1,u*1.6)]
    }
    sheet(w,'cloth',dye,w.detail(40,22,12),w.detail(12,7,4),wave,{size:m.cloth,light:(u,v)=>(abs(v-.5)<.13?1.0:.92)-(u>.975?.18:0)})
    for (const z of signs) sheet(w,'band.'+z,0xe6dcc0,w.detail(40,22,12),2,(u,v)=>{const [x,y,q]=wave(u,.38+.24*v);return [x,y,q+z*.0016]},{size:[cw,.2],reverse:z>0})
    for (const y of [m.top-.03,m.top-ch/2,m.top-ch+.03]) b.ring('ring.'+y.toFixed(2),'steel',[.004,y,0],.040,.004,{color:iron,n:b.detail(20,12,8)})
  },
}
export function emit(b,plan) {
  emitters[plan.kind]((plan.kind==='logStack'?outdoor:crafted)(b),b,plan.measures)
}
