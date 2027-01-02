import { signs } from '../geometry.js'
import { TAU, mix, path, rnd } from '../skin.js'
import { crafted, beam, pole, block, turned, cord, sheet, stone, wheel, wobble, tone, oak, pine, linen, iron } from '../craft.js'

const {sin,cos,PI,min,max,sqrt}=Math
const washed=[0xe9e4d8,0xdfd9c9,0xefeadf,0xd8d4c8,0xc9d0d3],dyed=[0x7f8fa3,0xa45b4c,0xb9a06a,0x6f7f66,0x8a7a86]
const fruits=[[0xc4472d,.036],[0xd98a2b,.040],[0x7d9a3c,.033],[0xd9b93c,.038],[0x5e3350,.028],[0xb5342c,.030],[0x93a659,.045],[0xcf6f2f,.036]]

const emitters={
  washLine(w,b,m) {
    const S=m.span,rope=x=>m.rope-4*m.sag*(.25-(x/S)**2)
    cord(w,'rope',path(w.detail(48,24,10),t=>{const x=S*(t-.5);return [x,rope(x),0]}),.005,{n:w.detail(6,5,3),lay:0})
    const key=(i,k)=>rnd(w.seed,i*17+k)
    /** Cloth panel hung from the rope between x0 and x1, folds deepen towards the hem. */
    const panel=(id,k,color,x0,x1,drop,{top=0,swell=1,shape=()=>1,nu=w.detail(18,9,4),nv=w.detail(9,5,2)}={})=>{
      const at=(u,v)=>{
        const c=(x0+x1)/2,x=c+(mix(x0,x1,u)-c)*shape(v),y=rope(mix(x0,x1,u))
        return [x,mix(y-top,typeof drop==='function'?drop(u):y-top-drop,v),(.006+.046*v)*swell*wobble(w.seed,k*7+3,u,3)+.018*v*sin(k*5+u*3)]
      }
      for (const back of [false,true]) sheet(w,id+(back?'.back':''),color,nu,nv,(u,v)=>{
        const [x,y,z]=at(u,v)
        return [x,y,z+(back?-.001:.001)]
      },{reverse:!back,size:[x1-x0,1],light:(u,v)=>.90+.14*sin((u*9+k)*2)*(.3+.7*v)})
      // Fold the cloth back over the line.
      w.sweep(id+'.turn','cloth',color,path(nu,u=>{
        const x=mix(x0,x1,u)
        return [x,rope(x)-.012,0]
      }),[.018,.009],{normal:[0,1,0],n:w.detail(8,6,4)})
      w.sweep(id+'.hem','cloth',color,path(nu,u=>{
        const [x,y,z]=at(u,1)
        return [x,y+.003,z]
      }),.003,{n:w.detail(7,5,4),dirt:.26})
      if (w.lod!=='far') for (const u of [0,1])
        w.sweep(id+'.selvedge.'+u,'cloth',color,path(nv,v=>at(u,v)),.002,{n:5})
      // Follow the actual last row of quads, including the coarse folds.
      if (id.startsWith('sheet')||id.startsWith('towel')) for (const v of [.90,.94]) {
        const row=Math.floor(v*nv)
        const border=path(nu,u=>{
          const a=at(u,row/nv),b=at(u,(row+1)/nv)
          return a.map((p,i)=>mix(p,b[i],v*nv-row))
        })
        w.sweep(id+'.border.'+v,'cloth',k%2?0x52667a:0x984e3e,border,[.007,.004],{normal:[0,1,0],n:6})
      }
    }
    let x=-S/2+.28+.2*key(0,1),i=1
    const peg=(px,k)=>{
      if (w.lod!=='far') w.sweep('spring.'+k,'steel',iron,[[px-.012,rope(px)-.012,0],[px+.012,rope(px)-.012,0]],.006,{n:6})
      for (const s of signs) beam(w,'peg.'+k+'.'+s,[px,rope(px)-.048,.007*s],[px,rope(px)+.014,.016*s],
        [.016,.011],{color:pine[k%3],rough:0,cut:.002,key:k})
    }
    // The middle piece is always a sheet whose hem marks y = 0.
    let done=false,n=0
    while (x<S/2-.45) {
      const pick=key(i,2),mid=!done&&x>-.95
      if (mid) {
        const x1=min(x+1.35,S/2-.12)
        panel('sheet.0',i,washed[i%3],x,x1,()=>0,{nu:w.detail(30,15,7),nv:w.detail(12,7,3)})
        peg(x+.03,n++);peg((x+x1)/2,n++);peg(x1-.03,n++);done=true;x=x1
      } else if (pick<.34&&x+.75<S/2) { // Shirt, hung by its hem with the sleeves down.
        const W=.56,c=(key(i,4)<.6?washed:dyed)[Math.floor(key(i,5)*5)],r=.72
        panel('shirt.'+i,i,c,x,x+W,r,{shape:v=>1-.10*v})
        for (const s of signs) {
          const px=x+W/2+s*W*.41,y=rope(px)-r+.10
          w.sweep('sleeve.'+i+'.'+s,'cloth',c,path(w.detail(7,4,2),t=>[px+s*(.05+.10*t),y+.02-.50*t,.03*sin(t*3+i)]),t=>[mix(.085,.052,t),.018],{n:w.detail(10,6,4),normal:[1,0,0]})
        }
        peg(x+.05,n++);peg(x+W-.05,n++);x+=W+.06
      } else if (pick<.52) { // Trousers by the waistband.
        const W=.42,c=dyed[Math.floor(key(i,5)*5)]
        panel('waist.'+i,i,c,x,x+W,.34)
        for (const s of [0,1]) { const px=x+W*(.25+.5*s),y=rope(px)-.30;w.sweep('leg.'+i+'.'+s,'cloth',c,path(w.detail(8,4,2),t=>[px+(s-.5)*.05*t,y-.66*t,.02*sin(t*4+i+s)]),t=>[mix(.105,.080,t),mix(.030,.022,t)],{n:w.detail(12,7,4),normal:[1,0,0]}) }
        peg(x+.04,n++);peg(x+W-.04,n++);x+=W+.08
      } else if (pick<.70) { // Pairs of stockings.
        const c=(key(i,4)<.5?washed:dyed)[Math.floor(key(i,5)*5)]
        for (let k=0;k<3;k++) { const px=x+.06+k*.13,y=rope(px);w.sweep('stocking.'+i+'.'+k,'cloth',c,[[px,y,0],[px,y-.24,.004],[px+.004,y-.42,.006],[px+.05,y-.50,.010],[px+.12,y-.51,.012]],t=>[mix(.045,.032,t),.010],{n:w.detail(9,6,4),normal:[1,0,0]});peg(px,n++) }
        x+=.46
      } else { // Towel or table cloth.
        const W=.45+.5*key(i,6)
        panel('towel.'+i,i,(key(i,4)<.75?washed:dyed)[Math.floor(key(i,5)*5)],x,min(x+W,S/2-.1),.55+.55*key(i,7))
        peg(x+.03,n++);peg(min(x+W,S/2-.1)-.03,n++);x+=W+.07
      }
      x+=.05+.16*key(i,8);i++
    }
  },
  pushCart(w,b,m) {
    const [,ay,az]=m.axle
    for (const s of signs) {
      wheel(w,'wheel.'+s,[s*.50,ay,az],m.radius,{width:.05,spokes:10,hub:.09,key:s+3})
      beam(w,'side.'+s,[s*.31,.60,-1.13],[s*.31,.615,.70],[.055,.080],{side:[1,0,0],color:tone(w,s+7,oak),key:s+7})
      pole(w,'handle.'+s,[s*.31,.61,.62],[s*.29,.85,1.31],[.026,.019],{color:tone(w,s+9,oak),key:s+9})
      if (!b.far) cord(w,'grip.'+s,path(w.detail(112,60,24),t=>{
        const a=t*TAU*10
        return [s*(.294-.003*t)+.020*cos(a),.799+.043*t+.019*sin(a),1.164+.124*t-.0066*sin(a)]
      }),.006)
      beam(w,'prop.'+s,[s*.30,0,.62],[s*.31,.60,.52],[.045,.045],{side:[1,0,0],color:tone(w,s+11,oak),key:s+11})
      beam(w,'bolster.'+s,[s*.31,ay-.03,az],[s*.31,.58,az],[.07,.09],{side:[0,0,1],color:tone(w,s+13,oak),key:s+13})
      for (let i=0;i<4;i++) beam(w,'stake.'+s+'.'+i,[s*.355,.60,-1.02+i*.50],[s*.385,.95,-1.02+i*.50],[.030,.022],{side:[0,0,1],color:tone(w,i+s*4+20,oak),key:i+s*4+20})
      for (const y of [.76,.92]) beam(w,'rail.'+s+'.'+y,[s*(.355+(y-.6)*.086),y,-1.09],[s*(.355+(y-.6)*.086),y,.56],[.055,.018],{side:[0,1,0],color:tone(w,s+y*10,pine),key:s+y*10})
    }
    b.rod('axle','steel',[-.56,ay,az],[.56,ay,az],.016,{color:iron})
    beam(w,'tie',[-.29,.30,.57],[.29,.30,.57],[.040,.030],{color:tone(w,15,oak),key:15})
    for (let i=0;i<11;i++) beam(w,'plank.'+i,[-.33,.648,-1.06+i*.166],[.33,.648,-1.06+i*.166],[.156,.024],{side:[0,0,1],color:tone(w,i+40,pine),key:i+40,wear:.4})
    beam(w,'head',[-.36,.80,-1.10],[.36,.80,-1.10],[.24,.022],{side:[0,1,0],color:tone(w,60,pine),key:60})
    // Two full sacks and a coil of rope.
    for (const [i,z] of [[0,-.72],[1,-.18]]) {
      stone(w,'sack.'+i,[.02-.05*i,.83,z],[.30,.17,.22],{color:tone(w,i+70,[linen,0xbda980]),name:'cloth',key:i+5,rough:.07,edge:.72,n:w.detail(20,12,7)})
      w.sweep('tie.'+i,'cloth',linen,[[.26-.05*i,.86,z],[.34-.05*i,.90,z+.01],[.38-.05*i,.95,z+.02]],t=>.055*(1-1.3*t*(1-t))*(.7+.5*t),{n:w.detail(10,7,5)})
    }
    cord(w,'coil',path(w.detail(60,26,12),t=>{const a=t*TAU*4,r=.13-.05*t;return [r*cos(a),.672+.05*t,.33+r*sin(a)]}),.010)
  },
  fruitStall(w,b,m) {
    const T=m.table,E=m.eaves,R=m.ridge,stripes=w.detail(16,16,16)
    for (const x of signs) for (const z of signs) pole(w,'post.'+x+'.'+z,[x*1.02,0,z*.46],[x*1.02,z>0?E-.05:R-.08,z*.46],[.028,.024],{color:tone(w,x+z*2+4,pine),key:x+z*2+4})
    for (const z of signs) { beam(w,'rail.'+z,[-1.05,T-.06,z*.46],[1.05,T-.06,z*.46],[.045,.07],{color:tone(w,z+9,oak),key:z+9});pole(w,'head.'+z,[-1.08,z>0?E-.07:R-.10,z*.46],[1.08,z>0?E-.07:R-.10,z*.46],.022,{color:tone(w,z+12,pine),key:z+12}) }
    for (const x of signs) { beam(w,'end.'+x,[x*1.02,T-.06,-.46],[x*1.02,T-.06,.46],[.045,.07],{side:[1,0,0],color:tone(w,x+15,oak),key:x+15});pole(w,'arm.'+x,[x*1.02,R-.13,-.46],[x*1.02,E-.16,.80],.018,{color:tone(w,x+18,pine),key:x+18}) }
    for (let i=0;i<5;i++) beam(w,'board.'+i,[-1.06,T-.013,-.40+i*.20],[1.06,T-.013,-.40+i*.20],[.19,.026],{side:[0,0,1],color:tone(w,i+30,pine),key:i+30,wear:.4})
    // Awning: striped canvas from the ridge over the front rail, with a scalloped valance.
    const top=(u,v)=>[mix(-1.10,1.10,u),mix(R,E-.10,v)-.035*sin(PI*v)+.012*cos(u*TAU*2)*sin(PI*v),mix(-.50,.82,v)]
    const red=0x9c3b2e,cream=0xe3d9c0
    for (let i=0;i<stripes;i++) {
      const at=u=>(i+u)/stripes,c=i%2?cream:red
      sheet(w,'awning.'+i,c,1,w.detail(12,7,4),(u,v)=>top(at(u),v),{size:[.14,1.4],reverse:true,light:(u,v)=>.95+.05*cos(v*9)})
      sheet(w,'valance.'+i,c,w.detail(6,4,2),2,(u,v)=>{const p=top(at(u),1);return [p[0],p[1]-v*(.13+.055*sqrt(max(0,1-(2*u-1)**2))),p[2]+.008*sin(at(u)*30)*v]},{size:[.14,.2],reverse:true})
    }
    // Front skirt of sacking and sloping crates with fruit.
    sheet(w,'skirt',linen,w.detail(40,20,8),2,(u,v)=>[mix(-1.03,1.03,u),mix(T-.09,.12,v),.490+(.006+.022*v)*wobble(w.seed,9,u,7)],{size:[2,.7],reverse:true,light:(u,v)=>.88+.10*sin(u*70)*v})
    const [nx,nz]=m.crates,slope=.30,lift=(z)=>T+.10-(z+.02)*slope
    for (let i=0;i<nx;i++) for (let j=0;j<nz;j++) {
      const x=(i-(nx-1)/2)*.50,z=j?.215:-.215,k=i*nz+j,[color,r]=fruits[(k*3+Math.floor(rnd(w.seed,2)*8))%8],c=tone(w,k+80,pine)
      const P=(dx,h,dz)=>[x+dx,lift(z+dz)+h,z+dz]
      for (const s of signs) {
        beam(w,'crate.x.'+k+'.'+s,P(-.235,.035,s*.195),P(.235,.035,s*.195),[.010,.115],{side:[0,0,1],color:c,rough:0,cut:.002,key:k+s+90})
        beam(w,'crate.z.'+k+'.'+s,P(s*.235,.035,-.195),P(s*.235,.035,.195),[.010,.115],{side:[1,0,0],color:c,rough:0,cut:.002,key:k+s+120})
      }
      beam(w,'crate.floor.'+k,P(0,-.02,-.195),P(0,-.02,.195),[.46,.010],{side:[1,0,0],color:c,rough:0,cut:.002,key:k+150})
      if (w.lod==='far') { sheet(w,'heap.'+k,color,3,3,(u,v)=>P(mix(-.225,.225,u),.055+.05*sin(PI*u)*sin(PI*v),mix(.185,-.185,v)),{name:'paint',size:[.4,.4]});continue }
      const a=Math.floor(.44/(2*r)),d=Math.floor(.37/(2*r))
      for (let p=0;p<a;p++) for (let q=0;q<d;q++) {
        const e=p*31+q*7+k*101,u=(p+.5)/a,v=(q+.5)/d,g=.92+.16*rnd(w.seed,e),h=.040+.045*sin(PI*u)*sin(PI*v)
        stone(w,'fruit.'+k+'.'+p+'.'+q,P(mix(-.22,.22,u)+.012*(rnd(w.seed,e+1)-.5),h,mix(-.185,.185,v)+.012*(rnd(w.seed,e+2)-.5)),[r*g,r*g*.96,r*g],{color:tone(w,e+3,[color]),name:'paint',key:e,rough:.02,edge:1,n:w.detail(9,6,5),dirt:.02,wear:.03})
      }
    }
    // Back edge of the crates rests on a bearer.
    block(w,'bearer','wood',tone(w,70,oak),[[T,1.0,.030,0,-.38],[T+.135,1.0,.030,0,-.38]],{cut:.004})
    for (const s of signs) turned(w,'hook.'+s,'steel',iron,[[0,R-.105],[.010,R-.105],[.010,R-.085],[0,R-.085]],{at:[s*.6,0,-.46],n:8})
  },
}
export function emit(b,plan) {
  emitters[plan.kind](crafted(b),b,plan.measures)
}
