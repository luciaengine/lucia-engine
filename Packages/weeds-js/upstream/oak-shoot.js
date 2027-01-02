import {BufferGeometry,Color,Float32BufferAttribute,Vector3 as V} from 'three'
import {stream,tau,clamp01 as clamp} from './branching.js'

const byte=x=>Math.round(255*clamp(x))

const olive=new Color(0x757148),brown=new Color(0x696052)
function ramp(v){
  const t=clamp(v)
  return t*t*(3-2*t)
}

// The same diameter in metres drives the twig, its continuation on
// the bough and the strokes on the more distant shoot projections.
export function oakShootColour(radius,c){
  return c.copy(olive).lerp(brown,ramp((radius-.0007)/.0051))
}

export function oakRind(radius){
  const diameter=2*radius
  return .24*ramp((diameter-.04)/.05)+.76*ramp((diameter-.114)/.044)
}

// The close and middle layouts share a relief texture. Keep more
// samples along the growing axis of a shoot than across it.
export const oakSprays={x:0,y:512,dx:2,dy:1}
export const oakFans={x:406,y:522,dx:3,dy:2}

export function storeSlopes(src,dst,stride,ox,oy,middle){
  const {x,y,dx,dy}=middle?oakFans:oakSprays
  const w=middle?1023:768,h=middle?464:384
  for(let v=0;v<h;v+=dy)for(let u=0;u<w;u+=dx){
    const target=4*((oy+y+v/dy)*stride+ox+x+u/dx)
    const source=4*(v*1024+u)
    for(let k=0;k<4;k++){
      let total=0
      for(let j=0;j<dy;j++)for(let i=0;i<dx;i++)total+=src[source+4*(1024*j+i)+k]
      dst[target+k]=Math.round(total/(dx*dy))
    }
  }
}

// Secondary veins end inside the lobes. Finer forks turn back into
// the adjoining vein rather than continuing through a sinus.
const lobes=[.55,.81,1,.92,.73,.4]
function venation(u,t){
  const r=Math.abs(u),side=Math.sign(u)
  let height=0
  for(let i=0;i<6;i++){
    const s=(2*i+.18)/12+.012*side*Math.cos(i*11)
    const length=lobes[i]
    const q=r/length
    if(q>1.08||t<s-.04||t>s+.28)continue
    const sweep=i===0?.047:i===5?.079:.122+.041*Math.sin((i-1)*1.03)
    const arch=sweep*q*(.36+.64*q)+.008*Math.sin(7*q+i)*q
    const axis=t-s-arch
    const taper=clamp(1.09-q)
    const width=.003+.005*taper
    const vein=clamp(1-Math.abs(axis)/width)
    const branch=q>.18?clamp(1-Math.abs(axis+.227*(q-.18)*(1.32-q))/.0041):0
    const fork=q>.39?clamp(1-Math.abs(axis-.159*(q-.39)*(1.94-q))/.0039):0
    const loop=q>.59?clamp(1-Math.abs(axis+.238*(q-.59))/.0033):0
    height=Math.max(height,(vein+.62*branch+.62*fork+.51*loop)*Math.sqrt(taper))
  }
  const main=clamp(1-r/(.009+.027*(1-t)))
  return Math.max(main*(1.12-.63*t),height*.97)
}

// Irregular, closed areoles between the larger ribs. A warped grid
// of cell centres gives the fine veins a changing spacing and bearing.
function fineVeins(){
  const random=stream(172)
  const sites=Float32Array.from({length:64*96*2},()=>.16+.68*random())
  return (u,v)=>{
    const x=Math.floor(u),y=Math.floor(v)
    let d1=9,d2=9
    for(let i=-1;i<=1;i++)for(let j=-1;j<=1;j++){
      const k=2*(x+i+64*(y+j))
      const a=u-x-i-sites[k],b=v-y-j-sites[k+1]
      const d=a*a+b*b
      d2=Math.min(d2,Math.max(d1,d))
      d1=Math.min(d1,d)
    }
    return clamp(1-5.8*(Math.sqrt(d2)-Math.sqrt(d1)))
  }
}

// The relief rectangle sits beside the eight shoot cards. The same
// vein field fits all four colour variants, including insect damage.
export function oakBlades(pixels,relief,stride,ox,oy){
  const random=stream(613),network=fineVeins()
  const tissue=new Float32Array(256*512)
  for(let y=0;y<512;y++)for(let x=0;x<256;x++){
    const u=(x-127.5)/104,t=(y-31.5)/448
    const vein=venation(u,t)
    const s=32*u+4*Math.sin(t*37+u)+.63*Math.sin(91*t-8*u)
    const v=89*t-5*Math.abs(u)+1.08*Math.sin(u*19)+.77*Math.sin(63*t-21*u)
    const cell=Math.sin(s+.63*Math.cos(v))*Math.sin(v+1.23*Math.sin(s*.64))
    const net=network(30+14*u+.51*Math.sin(v*.68),16+53*t-5*Math.abs(u)+.45*Math.sin(s*.76))
    const pleat=Math.sin(6*tau*(t-.135*Math.abs(u))+.42*Math.cos(8*u))
    const tiny=random()-.5
    tissue[y*256+x]=vein+.13*net+.049*cell+.27*pleat+.084*tiny
    const j=4*((oy+512+y)*stride+ox+768+x)
    relief[j+2]=byte(vein+.145*net)
    relief[j+3]=byte(.75+.093*cell+.10*pleat+.122*tiny)
  }
  for(let y=1;y<511;y++)for(let x=1;x<255;x++){
    const k=256*y+x,j=4*((oy+512+y)*stride+ox+768+x)
    relief[j]=byte(.502+.45*(tissue[k-1]-tissue[k+1]))
    relief[j+1]=byte(.502+.54*(tissue[k-256]-tissue[k+256]))
  }
  for(let i=0;i<4;i++){
    const flecks=Array.from({length:i===3?19:i*2},()=>({
      u:random.range(-.77,.77),t:random.range(.1,.89),r:random.range(.007,.036)
    }))
    for(let y=0;y<124;y++)for(let x=0;x<192;x++){
      const u=(x-95.5)/74,t=(y-5.5)/112
      const cloud=Math.sin(5.5*u+t*10+i)*Math.cos(15*t+i+Math.sin(7*u+2*t))
      const base=.78+.09*cloud+.055*Math.sin(16*u+9*t+i)+.046*Math.cos(57*t-14*u)+.1*(random()-.5)
      let spot=0,wear=0
      for(const fleck of flecks){
        const du=u-fleck.u,dt=(t-fleck.t)*3
        spot=Math.max(spot,clamp(1.8-(du*du+dt*dt)/(fleck.r*fleck.r)))
      }
      if(i===3){
        // One bite through the blade, one nick at the margin. Encode
        // signed distance across several texels for the close cutout.
        const du=u-.45,dv=3.45*(t-.413)
        const bite=.078-Math.hypot(du+.22*dv,dv-.16*du)
        const scallop=.048-Math.hypot(du-.061,dv+.038)
        const join=clamp(.5+(scallop-bite)*14)
        wear=Math.max(bite+join*(scallop-bite)+.036*join*(1-join),.12-Math.hypot(u+.85,2.7*(t-.75)))
      }
      const gold=clamp(7*(.19+u*.14-t))
      const rim=i===3?clamp((wear+.027+.006*cloud)*51):0
      const j=4*((oy+900+y)*stride+ox+192*i+x)
      pixels[j]=byte((.94*base+.31*gold-.28*spot)*(1-rim)+.84*rim)
      pixels[j+1]=byte((base-.18*gold-.56*spot)*(1-rim)+.17*rim)
      pixels[j+2]=byte((.94*base-.47*gold-.49*spot)*(1-rim)+.10*rim)
      pixels[j+3]=i===3?byte(.5-wear*16):255
    }
  }
  youngBark(pixels,stride,ox,oy)
}

// The first years of rind: a grey skin torn lengthwise over olive
// tissue, small corky lenticels and a few scars of shed leaves. Bough
// twigs repeat this board, so the scars keep no regular distance.
// Leave the white bud swatch at (1000,998) clear.
const scars=[[31,17,1],[79,31,.7],[92,15,.55],[151,25,.9],[187,33,.6]]
function youngBark(pixels,stride,ox,oy){
  const random=stream(977),w=208,h=48,rise=new Float32Array(w*h)
  for(let i=0;i<149;i++){
    const x=random()*w,y=random()*h,long=random.range(.65,1.35),wide=random.range(.65,1.55),pale=random.range(.45,1)
    for(let v=Math.floor(y-3);v<=y+3;v++)for(let u=Math.floor(x-5);u<=x+5;u++){
      if(u<0||v<0||u>=w||v>=h)continue
      // A pale cork cushion in a slightly darker ring.
      const d=Math.hypot((u-x)/long,(v-y)/wide),k=v*w+u
      if(d<1.3)rise[k]=Math.max(rise[k],pale*clamp(1.6-d))
      else if(d<2.1&&!rise[k])rise[k]=-.5*pale*(2.1-d)
    }
  }
  for(let y=0;y<h;y++)for(let x=0;x<w;x++){
    const cloud=Math.sin(.17*x+.13*y+1.3*Math.sin(y*.42))+.6*Math.cos(.28*x-.61*y)
    const grey=clamp(.54+.31*cloud+.21*Math.cos(.59*x+.35*y))
    // Bud-scale scars run around the entire circumference. Several
    // broken raised lips and a darker crease mark the winter check.
    const band=x+.58*Math.sin(.47*y)+.28*Math.sin(y*1.21)
    const age=Math.min(Math.abs(band-54),Math.abs(band-165))
    const winter=clamp(1.4-age*.31)*(.17*Math.sin(age*3.3)-.27+.13*grey)
    let scar=0,trace=0,fold=0
    for(const [u,v,size] of scars){
      // The shed leaf leaves a pale shield with its bundle traces. A
      // fold in the rind runs part of the way round the twig from it.
      const dx=x-u,dy=y-v,shield=Math.hypot(dx/3.1,dy/4.2)/size
      scar=Math.max(scar,clamp(3*(1-shield)))
      trace=Math.max(trace,clamp(1.6-Math.abs(shield-.5)*6)*(y%3?0:1))
      fold=Math.max(fold,size*clamp(1.4-Math.abs(dx-3.4*size+.021*dy*dy))*clamp(1.5-Math.abs(dy)/9))
    }
    const lenticel=rise[y*w+x]*(1-scar)
    const base=.52+.036*cloud+.155*(random()-.5)+.69*lenticel-.29*fold-.09*scar-.22*trace+winter
    const j=4*((oy+976+y)*stride+ox+768+x)
    pixels[j]=byte(base+.055*grey+.24*scar)
    pixels[j+1]=byte(base+.078*grey+.19*scar)
    pixels[j+2]=byte(base-.052+.18*grey+.05*lenticel+.12*scar)
    pixels[j+3]=255
  }
}

function joints(t){
  const axes=[]
  const point=i=>new V().fromArray(t.position,3*i)
  for(let i=0;i<t.woodIndices/18-t.blades.length;i++){
    const k=t.index[i*18]
    const end=s=>point(k+s).add(point(k+s+2)).add(point(k+s+4)).multiplyScalar(1/3)
    const a=end(0),b=end(1),axis=b.clone().sub(a).normalize()
    const r=a.distanceTo(point(k))
    if(i===0||i>=6&&(i-6)%8===0)axes.push([a.addScaledVector(axis,r)])
    axes.at(-1).push(b.addScaledVector(axis,-r))
  }
  return axes
}

function shootWood(t,mid,emit,index){
  const axes=joints(t)
  const colour=new Color(),normals=[]
  // Parallel transport keeps a common seam through shallow bends.
  // Every tube closes in a fan at its root and in a point at its end.
  function tube(sides){
    let ring,across
    return (at,dir,r,c,v,arm,slope=0)=>{
      if(!r){
        const tip=v===undefined?emit(at,c):emit(at,colour.copy(c).multiplyScalar(1.37),780+184*v,1000)
        for(let j=0;j<sides;j++)index.push(ring+j,ring+(j+1)%sides,tip)
        return
      }
      if(!across)across=Math.abs(dir.y)<.9?new V(0,1,0):new V(1,0,0)
      const binormal=new V().crossVectors(dir,across).normalize()
      across.crossVectors(binormal,dir)
      let start
      for(let j=0;j<sides;j++){
        const a=tau*j/sides
        const radial=across.clone().multiplyScalar(Math.cos(a)).addScaledVector(binormal,Math.sin(a))
        const width=v===undefined?r:r*(1+.027*Math.sin(arm+v*11+3*a))
        const p=at.clone().addScaledVector(radial,width)
        colour.copy(c).multiplyScalar(.96+.036*Math.cos(3*a+(v??0)*8))
        const k=v===undefined?emit(p,colour):emit(p,colour.multiplyScalar(1.37),780+184*v,1000+17*Math.cos(a+.71*arm))
        // The triangles either side of a node can differ in area by
        // an order of magnitude. Do not let the longer one set its normal.
        if(v!==undefined)normals[k]=radial.addScaledVector(dir,slope).normalize()
        if(!j)start=k
        if(ring!==undefined){
          const next=(j+1)%sides
          index.push(ring+j,ring+next,start+j,start+j,ring+next,start+next)
        }
      }
      if(ring===undefined)for(let j=2;j<sides;j++)index.push(start,start+j,start+j-1)
      ring=start
    }
  }
  const scales=[[-.12,.21,0x51331f],[.26,.35,0xa67842],[.61,.28,0x623f25],[1,0,0xb4964e]]
  const axillary=[scales[0],[.45,.32,0x86532e],scales[3]]
  function bud(at,dir,size,rows=scales){
    const ring=tube(rows===scales?5:4),c=new Color()
    for(const [t,r,pigment] of rows){
      ring(at.clone().addScaledVector(dir,t*size),dir,size*r,c.set(pigment))
    }
  }
  // Spend the sides saved on the tiny scales and petioles on round
  // shafts. Keep more stations on the long first internodes than among
  // the crowded terminal buds (29 rings on the leader, 30 per lateral).
  const socket=[0,.045,.12,.53,.94,1],long=[.08,.49,.93,1],short=[.2,.8,1]
  const leader=[.06,.32,.66,.95,1]
  const c=new Color()
  const step=new V(),a=new V(),b=new V(),p=new V(),d=new V()
  for(const [arm,nodes] of axes.entries()){
    const last=nodes.length-1,ring=tube(arm?6:9)
    const length=[0]
    for(let i=0;i<last;i++)length.push(length[i]+nodes[i].distanceTo(nodes[i+1]))
    const joint=arm===4?6:arm
    const support=arm&&axes[0][joint].clone().sub(axes[0][joint-1]).normalize()
    for(let i=0;i<last;i++){
      const left=nodes[i],right=nodes[i+1]
      const span=step.subVectors(right,left).length()
      // Growth sets off at an angle beside each bud. Meeting halfway
      // between the chord and the smooth tangent leaves a slight kink.
      a.subVectors(right,nodes[Math.max(0,i-1)]).setLength(span).lerp(step,.62)
      b.subVectors(nodes[Math.min(i+2,last)],left).setLength(span).lerp(step,.48)
      if(!i&&arm)a.addScaledVector(support,.63*span).setLength(span)
      const stations=!i?socket:arm?i<4?long:short:i<4?leader:long
      const kink=new V(-step.z,0,step.x).setLength(Math.min(.004,.029*span)*(i%2?-1:1))
      for(const q of stations){
        const v=(length[i]+q*span)/length[last],s=1-q
        p.copy(left).addScaledVector(step,q*q*(3-2*q)).addScaledVector(a,s*s*q).addScaledVector(b,-s*q*q)
          .addScaledVector(kink,16*q*q*s*s)
        d.copy(step).multiplyScalar(6*q*s).addScaledVector(a,s*(1-3*q)).addScaledVector(b,q*(3*q-2))
          .addScaledVector(kink,32*q*s*(s-q)).normalize()
        const radius=arm?.00355-.00255*v:.0064-.0046*v
        const collar=!i?1-ramp(q/.14):0
        const node=ramp((q-.72)/.28)
        const r=radius*(1+.53*collar+.23*node)
        oakShootColour(radius,c).multiplyScalar((1-.22*node-.31*collar)*(1+.075*Math.sin(i+arm)))
        ring(p,d,r,c,v,arm,.57*collar+.12*node)
        if(q!==1)continue
        if(arm){
          const k=t.blades[(arm-1)*8+i]-3*mid
          const base=new V().fromArray(t.position,3*k)
          const stalk=tube(3),out=base.clone().sub(right).normalize()
          stalk(right,out,.00114,c.set(0x777130))
          stalk(base,out,.00077,c.set(0xb7af51))
          stalk(base.addScaledVector(out,.0011),out,0,c)
          const eye=out.clone().addScaledVector(d,1.19).normalize()
          bud(right.clone().addScaledVector(out,r*.65),eye,.0048,axillary)
        }
        if(i+1===last){
          ring(p.copy(right).addScaledVector(d,.0021),d,0,c,1,arm)
          bud(right,d,.0078)
          const side=new V(-d.z,0,d.x).normalize().applyAxisAngle(d,2.4*arm)
          for(const sign of [-1,1]){
            const ray=d.clone().addScaledVector(side,sign*.79).normalize()
            bud(right.clone().addScaledVector(side,sign*r*.76),ray,.0058,sign>0?scales:axillary)
            side.applyAxisAngle(d,.73)
          }
        }
      }
    }
  }
  return normals
}

// Preserve each exported midrib and insertion point. Between stations
// the rim sweeps further forward on the broad lobes than in a sinus.
export function oakTwig(t,f,tileX,tileY,stride){
  const pos=[],color=[],index=[],uv=[],flex=[],thickness=[]
  function emit(p,c,u=1000,v=998,w=-1,h=0){
    pos.push(p.x,p.y,p.z)
    color.push(c.r,c.g,c.b)
    uv.push((tileX+u)/stride,(tileY+v)/stride)
    flex.push(w);thickness.push(h)
    return flex.length-1
  }
  const last=f.outline.length-1,mid=Math.floor(last/2)
  const round=shootWood(t,mid,emit,index)
  const random=stream(Math.floor(Math.abs(t.position[3*t.index[0]])*1e8)+71)
  const at=k=>new V().fromArray(t.position,3*k)
  const tint=new Color(),ink=new Color()
  for(const [i,key] of t.blades.entries()){
    const root=key-3*mid,colour=tint.fromArray(t.color,3*key)
    const board=random()<.074?3:(i+Math.floor(random()*2))%3
    const mirror=i%2?-1:1
    const phase=random()*tau,curl=random.range(.12,.32),wave=random.range(.014,.049)
    const skew=random.range(-.043,.043),fatten=random.range(.94,1.08)
    const bend=random.range(.29,.54),density=random.range(.78,1.15)
    const rib=Array.from({length:last+1},(_,j)=>at(root+3*j))
    const chord=rib[last].distanceTo(rib[0])
    const dir=rib[last].clone().sub(rib[0]).normalize()
    const cross=at(key+2).sub(at(key+1)).normalize()
    const up=cross.clone().cross(dir).normalize()
    const centre=[]
    function vert(p,u,v,gain){
      return emit(p,ink.copy(colour).multiplyScalar(gain),96+192*board+74*u*mirror,906+112*v,
        bend*Math.max(0,v),density*(1.09-.155*v))
    }
    for(let j=0;j<=last;j++)centre.push(vert(rib[j],0,j/last,1))
    for(const side of [-1,1]){
      const widths=f.outline.map((width,j)=>{
        const arc=Math.sin(phase+.54*j+1.6*side)
        const sinus=j%2===0?.12+.25*Math.sin(phase+j*1.72+side):.02
        const share=Math.min(1.16,width*(fatten+sinus+.087*arc+.056*Math.cos(2.33*j+phase)))
        return width===0?0:share
      })
      const roll=curl+side*random.range(-.21,.17)
      const triangle=(a,b,c)=>side>0?index.push(a,b,c):index.push(b,a,c)
      let prior=centre[0]
      for(let j=0;j<last;j++){
        const count=10
        for(let l=1;l<=count;l++){
          const t=l/count,s=Math.sin(Math.PI*t*.5)
          const apex=j===last-1&&l===count
          const outer=j%2===0
          const a0=outer?.81:1.75,a1=outer?1.75:.81
          const q=j===0?1-Math.cos(Math.PI*.5*t):j===last-1?s:
            t*t*(3-2*t)+t*(1-t)*((1-t)*a0-t*a1)
          const w=j===0?s:j===last-1?1-Math.cos(Math.PI*.5*t):t*t*(3-2*t)
          const width=widths[j]+(widths[j+1]-widths[j])*w
          const along=(j+q)/last
          const sweep=.086*Math.sin(along*Math.PI)-.104*Math.exp(-16*along)
          const v=along+width*sweep
          const stagger=skew*side+.043*Math.sin(phase+8*along+side*1.5)
          // Meet the apex tangentially. The remaining length goes to
          // zero faster than the width on that last, rounded lobe.
          const forward=v+width*stagger*Math.sin(.5*Math.PI*clamp((1-along)*4))
          const m=clamp(forward)*last,k=Math.min(last-1,Math.floor(m))
          const p=rib[k].clone().lerp(rib[k+1],m-k)
          if(forward<0)p.addScaledVector(dir,forward*chord)
          const warp=wave*(Math.sin(phase+v*39+side)+.38*Math.sin(93*v+side*phase))
          const breadth=width*chord*f.leaf[2]*.5
          p.addScaledVector(cross,side*breadth).addScaledVector(up,breadth*(roll+.16*width+warp+side*.11*v))
          const edge=apex?centre[last]:vert(p,side*width,Math.max(-.024,v),.96+.093*Math.cos(phase+along*16))
          const a=centre[j],b=centre[j+1]
          if(l<=count/2){
            if(prior!==a)triangle(a,prior,edge)
            if(l===count/2)triangle(a,edge,b)
          }else if(!apex)triangle(b,prior,edge)
          prior=edge
        }
      }
    }
  }
  const g=new BufferGeometry(),position=new Float32BufferAttribute(pos,3)
  g.setAttribute('position',position)
  g.setIndex(index)
  g.computeVertexNormals()
  round.forEach(({x,y,z},k)=>g.attributes.normal.setXYZ(k,x,y,z))
  g.computeBoundingBox()
  return {position,normal:g.attributes.normal,color,uv,flex,thickness,
    centre:g.boundingBox.getCenter(new V()),index:g.index.array}
}
