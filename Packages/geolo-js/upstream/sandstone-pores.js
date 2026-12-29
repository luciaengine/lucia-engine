import {stream} from './geology.js'

// A periodic 0.72 m patch. The cavities are negative relief in a continuous
// sand matrix. Larger losses expose fresh quartz along part of a broken rim.
// Linear RG stores the tangent normal, B the relief and A the surviving rim.
export function sandstonePores(size=512,seed=217) {
  if(!Number.isInteger(size)||size<64||size>2048)throw RangeError('Choose a pore tile size from 64 to 2048')
  const rand=stream(seed,'sandstone','granular-disintegration')
  const byte=v=>Math.min(255,Math.max(0,Math.round(v*255)))
  const unit=v=>Math.min(1,Math.max(0,v))
  const n=size*size,relief=new Float32Array(n),rim=new Float32Array(n)
  const data=new Uint8Array(n*4)
  const mm=size/720
  const lattice=Float32Array.from({length:128*128},()=>rand()-.5)
  function noise(x,y,period) {
    const a=Math.floor(x),b=Math.floor(y),mask=period-1
    const u=x-a,v=y-b,i=a&mask,j=(a+1)&mask,s=(b&mask)*128,t=((b+1)&mask)*128
    return ((1-u)*lattice[s+i]+u*lattice[s+j])*(1-v)+((1-u)*lattice[t+i]+u*lattice[t+j])*v
  }
  for(let y=0;y<size;y++)for(let x=0;x<size;x++) {
    const u=x/size,v=y/size
    const grit=rand()-.5
    relief[x+size*y]=.077*noise(32*u,32*v,32)+.141*noise(128*u,128*v,128)+.118*grit
  }
  // Alveoli nest in a few patches and leave the crust between them almost
  // intact. This slow periodic field decides where a cavity may open.
  const nest=(x,y)=>noise(x*4/size,y*4/size,4)+.56*noise(x*8/size+.37,y*8/size+.61,8)
  // A pock grows upward under a small visor. Its head is steep and arched,
  // the floor feathers out below, and the outline carries two or three
  // lobes. Only one arc of the perimeter keeps a raised, freshly broken lip.
  function pit(cx,cy,radius,aspect,angle,depth) {
    const r=radius*mm
    if(r<.47)return
    const cr=Math.cos(angle)/r,sr=Math.sin(angle)/r,m=Math.ceil(r*2.3)
    const skew=(rand()-.5)*.84,sag=1+.48*rand(),lobes=.05+.18*rand(),phase=rand()*6.2832
    const lip=-1.57+(rand()-.5)*3.6,arc=.9+1.5*rand()
    const ix=Math.floor(cx),iy=Math.floor(cy)
    for(let y=iy-m;y<=iy+m;y++)for(let x=ix-m;x<=ix+m;x++) {
      const px=x-cx,py=y-cy
      let v=(py*cr-px*sr)/aspect
      const u=px*cr+py*sr+skew*v
      if(v<0)v/=sag
      const theta=Math.atan2(v,u)
      const d=(u*u+v*v)*(1+lobes*Math.cos(3*theta+phase)+.6*lobes*Math.cos(2*theta-phase))
      if(d>2.4)continue
      const k=(x+size)%size+((y+size)%size)*size
      const a=d+.37*noise(x*32/size,y*32/size,32)+.39*noise(x*128/size,y*128/size,128)+.49*relief[k]
      if(a>1.43)continue
      const edge=Math.max(0,1-Math.abs(a-1.024)*3.2)*unit(arc*(.12+Math.cos(theta-lip)))
      const floor=unit(1-a),head=Math.min(1.46,Math.max(.5,1+.46*v))
      relief[k]+=depth*(.07*edge-floor*(1.54-.54*floor)*head)
      rim[k]=Math.max(rim[k],edge)
    }
  }
  // Three generations at clearly separate sizes. Daughters open on one
  // flank of a large cavity and breach its wall there. Free pocks and
  // pinholes crowd into the same nests and thin out towards bare crust.
  for(let j=0,made=0;j<72&&made<9;j++) {
    const x=rand()*size,y=rand()*size
    if(nest(x,y)<.05)continue
    made++
    const r=15+rand()**1.6*25,flank=rand()*6.2832,brood=3+Math.floor(rand()*6)
    pit(x,y,r,.56+.36*rand(),(rand()-.5)*.9,.34+.15*rand())
    for(let k=0;k<brood;k++){
      const a=flank+(rand()-.5)*2.5,d=r*mm*(.74+1.15*rand()**1.4)
      pit(x+Math.cos(a)*d,y+Math.sin(a)*d*.8,2.4+rand()**1.8*r*.42,.5+rand()*.44,(rand()-.5)*1.3,.13+rand()*.22)
    }
  }
  for(let i=0;i<72;i++) {
    const x=rand()*size,y=rand()*size
    if(nest(x,y)<rand()*.3-.1)continue
    pit(x,y,4.2+rand()**2.2*9,.5+rand()*.45,(rand()-.5)*1.5,.13+rand()*.2)
  }
  for(let i=0;i<3000;i++) {
    const x=rand()*size,y=rand()*size
    if(nest(x,y)+.5*noise(x*16/size,y*16/size,16)<.03)continue
    pit(x,y,.76+rand()**4*3.6,.53+rand()*.46,rand()*3.1416,.08+rand()*.18)
  }
  // Shallow, overlapping flakes are wider than the pinholes. The bed
  // splits along short planes with a steeper head and a feathered toe.
  // Keep the deepest loss at overlaps rather than adding the depths.
  // The lip survives on the brow of each scale and is lost on its toe.
  const loss=new Float32Array(n)
  const chips=stream(seed,'sandstone','rind')
  function flake(cx,cy,radius,aspect,angle,depth) {
    const r=radius*mm
    if(r<1.3)return
    const cr=Math.cos(angle)/r,sr=Math.sin(angle)/r,m=Math.ceil(r*1.55)
    const ix=Math.floor(cx),iy=Math.floor(cy),pitch=chips()-.5,brow=chips()*6.2832
    const bx=Math.cos(brow),by=Math.sin(brow)
    for(let y=iy-m;y<=iy+m;y++)for(let x=ix-m;x<=ix+m;x++) {
      const px=x-cx,py=y-cy,u=px*cr+py*sr,v=(py*cr-px*sr)/aspect
      if(u*u+v*v>2.32)continue
      const k=(x+size)%size+((y+size)%size)*size
      const broad=noise(x*16/size,y*16/size,16),fine=noise(x*64/size,y*64/size,64)
      const a=u+.26*broad,b=v+pitch*u+.3*fine
      const shape=Math.max(Math.abs(a),Math.abs(b)*.97,Math.abs(.84*a+.63*b),Math.abs(.69*a-.92*b))
      const d=shape+.32*broad+.19*fine+.23*relief[k]
      if(d>1.17)continue
      const lip=Math.max(0,1-Math.abs(d-.957)*6.7)*unit(.42+1.5*(a*bx+b*by))
      const inside=unit((.96-d)*3.79)
      const h=depth*inside*(.73+.24*b-.17*a+.23*fine)
      if(h>=loss[k]){
        loss[k]=h
        rim[k]=Math.max(rim[k]*(1-inside*.85),lip)
      }
    }
  }
  for(let i=0;i<9;i++) {
    const x=chips()*size,y=chips()*size,r=19+38*chips()**1.5,angle=(chips()-.5)*1.46
    const side=chips()*6.2832
    flake(x,y,r,.44+.42*chips(),angle,.53+.45*chips())
    for(let j=0;j<5;j++){
      const a=side+(chips()-.5)*3.3,d=r*mm*(.71+.78*chips())
      flake(x+d*Math.cos(a),y+d*Math.sin(a)*.62,r*(.13+.48*chips()),
        .43+.46*chips(),angle+chips()-.5,.29+.48*chips())
    }
  }
  // Thin laminae break back in short runs of blunt chips. Each chip hangs
  // from the parting above it with a steep head and feathers out below.
  // The next one steps a lamina down or up beyond a bridge of intact
  // stone. Columns and rows wrap, so a run may straddle the tile border.
  const laminations=stream(seed,'sandstone','partings')
  const wrap=v=>(v%size+size)%size
  function chip(cx,cy,half,drop,slope,depth,lean) {
    if(drop<.7)return
    const row=cy*32/size
    for(let x=Math.ceil(cx-half);x<=cx+half;x++) {
      const u=(x-cx)/half,ends=Math.min(1,(1-Math.abs(u))*3.4)
      const top=cy+(x-cx)*slope+mm*1.7*noise(x*32/size,row,32)
      const reach=drop*ends*Math.max(.2,.74+lean*u+1.5*noise(x*16/size,row+7.3,16))
      const brow=unit(.4+1.5*lean*u)
      for(let y=Math.floor(top);y>top-reach;y--) {
        const k=wrap(x)+wrap(y)*size
        const v=(top-y)/reach
        const t=unit(.6+1.6*noise(x*16/size,y*16/size,16)+.7*noise(x*64/size,y*64/size,64))
        const strength=ends*t
        relief[k]-=strength*depth*Math.min(1,(top-y+.6)/1.6)*(1-v)**1.35
        rim[k]=Math.max(rim[k],strength*brow*Math.max(0,1-(top-y)/(1.4*mm+.7)))
      }
    }
  }
  for(let j=0;j<16;j++){
    let cx=laminations()*size,cy=laminations()*size
    const slope=(laminations()-.5)*.16,steps=2+Math.floor(laminations()*3.6)
    for(let s=0;s<steps;s++){
      const half=(9+30*laminations())*mm,drop=(3.5+10*laminations())*mm
      chip(cx,cy,half,drop,slope,.13+.3*laminations(),(laminations()-.5)*.8)
      cx+=half*(1.7+1.5*laminations())
      cy+=(laminations()<.68?-1:1)*drop*(.3+.6*laminations())
    }
  }
  const height=k=>relief[k]-loss[k]*1.86
  for(let y=0,k=0;y<size;y++)for(let x=0;x<size;x++,k++) {
    const dx=(height((x+size-1)%size+y*size)-height((x+1)%size+y*size))*3.29*mm
    const dy=(height(x+((y+size-1)%size)*size)-height(x+((y+1)%size)*size))*3.29*mm
    const inv=.5/Math.sqrt(1+dx*dx+dy*dy)
    data[k*4]=byte(.5+dx*inv)
    data[k*4+1]=byte(.5+dy*inv)
    data[k*4+2]=byte(.524+relief[k]+.02*rim[k]-.45*loss[k])
    data[k*4+3]=byte(rim[k])
  }
  return data
}
