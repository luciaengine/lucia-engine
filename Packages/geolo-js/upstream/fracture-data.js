import {stream} from './geology.js'

// A small, periodic piece of jointed stone. Trace finite partings in metres,
// then rasterize their chipped margins. RG holds cavity and exposed rim,
// BA is the signed tangent slope derived from those same texels.
const clamp=x=>Math.max(0,Math.min(1,x))
export function fractureData(size=768,seed=157) {
  if(!Number.isInteger(size)||size<64||size>2048||!Number.isSafeInteger(seed))
    throw RangeError('Choose a fracture size from 64 to 2048 and an integer seed')
  const r=stream(seed,'parting','trace'),pack=new Uint8Array(size*size*4)
  const scale=size/4
  const wrap=i=>i-size*Math.floor(i/size)
  function segment(x0,y0,x1,y1,radius,strength,side){
    const u=x1-x0,v=y1-y0,len=Math.hypot(u,v)
    if(len<1e-8)return
    const width=radius*scale
    const margin=width*3+.97
    const left=Math.floor(Math.min(x0,x1)-margin),right=Math.ceil(Math.max(x0,x1)+margin)
    const low=Math.floor(Math.min(y0,y1)-margin),high=Math.ceil(Math.max(y0,y1)+margin)
    for(let j=low;j<=high;j++)for(let i=left;i<=right;i++){
      const tx=i-x0,ty=j-y0,t=clamp((tx*u+ty*v)/(len*len))
      const d=Math.hypot(tx-t*u,ty-t*v)
      if(d>margin)continue
      const k=(wrap(i)+size*wrap(j))*4
      const core=clamp((width+.63-d)/(width*.89+.58))*Math.min(1,width*2.15)
      const lip=clamp(1-Math.abs(d-width*1.6)/(width*1.25+.64))*Math.min(1,width*1.63)
      pack[k]=Math.max(pack[k],Math.round(255*strength*core))
      const light=(ty*u-tx*v)*side>0?1:.21
      pack[k+1]=Math.max(pack[k+1],Math.round(255*strength*light*lip))
    }
  }
  function trace(x,y,angle,length,width,tier=0){
    // Wide bends set the trace. Short offsets break its edge without
    // changing the end points or creating an infinite line through a bed.
    const steps=Math.ceil(length/.056),stride=length/steps
    const side=r()<.5?1:-1
    let bend=0,aperture=.61+r()*.37
    for(let i=0;i<steps;i++){
      const t=(i+.5)/steps
      if(i%4===0){
        bend=.61*bend+(r()-.5)*.51
        aperture=.24+.76*r()
      }
      const a=angle+bend+(r()-.5)*.33
      const X=x+stride*Math.cos(a),Y=y+stride*Math.sin(a)
      const chip=r()<(tier?.034:.092)
      const w=width*(.69+r()*.46)*(chip?2.16:1)*(.51+.49*aperture)
      const fade=clamp((1-t)*4)*(tier?1:clamp(t*7))
      const depth=(.51+.48*aperture)*Math.sqrt(fade)
      const mx=(x+X)*.5+(r()-.5)*.015,my=(y+Y)*.5+(r()-.5)*.012
      segment(x*scale,y*scale,mx*scale,my*scale,w,depth,side)
      segment(mx*scale,my*scale,X*scale,Y*scale,w*.87,depth,side)
      if(tier<2&&t>.13&&t<.84&&r()<(tier?.056:.079)){
        const sign=r()<.5?-1:1,delta=r()<.41?1.26+r()*.37:.26+r()*.58
        trace(X,Y,angle+sign*delta,length*(.13+r()*.29),width*.68,tier+1)
      }
      x=X;y=Y
    }
  }
  for(let i=0;i<22;i++){
    const cross=i<9
    trace(4*r(),4*r(),(cross?Math.PI*.5:0)+(r()-.5)*(cross?.54:.19),
      .37+r()*(cross?1.93:1.55),.0037+.0078*r()**1.61)
  }
  const height=(i,j)=>{
    const k=4*(wrap(i)+size*wrap(j))
    return pack[k+1]*.24-pack[k]
  }
  for(let j=0;j<size;j++)for(let i=0;i<size;i++){
    const k=4*(i+size*j)
    const slope=d=>Math.round(255*clamp(.5+d*.00164))
    pack[k+2]=slope(height(i-1,j)-height(i+1,j))
    pack[k+3]=slope(height(i,j-1)-height(i,j+1))
  }
  return pack
}
