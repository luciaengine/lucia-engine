import {stream} from './geology.js'

// A periodic sediment record. Each of the six sets of migrating ripples
// is truncated by the next scour. A single tilted detail lookup provides
// bleaching, iron, relief and its vertical derivative in linear channels.
export function laminaData(size=768,seed=421){
  if(!Number.isInteger(size)||size<64||size>2048)throw RangeError('Choose a lamination size from 64 to 2048')
  const rng=stream(seed,'sand','cross-bedding')
  const rows=2048,mask=rows-1,tau=2*Math.PI
  const bed=new Float32Array(rows*3)
  const sat=x=>Math.min(1,Math.max(0,x))
  const fade=x=>x*x*(3-2*x)
  for(let i=0;i<rows;){
    const type=rng()
    const thickness=Math.min(rows-i,2+Math.floor(37*rng()**2.3))
    const quartz=type<.32?.34+.66*rng():.02+.22*rng()
    const iron=type>.69?.29+.7*rng():.17*rng()
    const strength=.43+quartz*.34-iron*.24+.21*(rng()-.5)
    for(let k=0;k<thickness;k++,i++){
      const rim=1-sat(k/(thickness*.41+.77))
      bed[i*3]=quartz*(.74+.21*rim)
      bed[i*3+1]=iron*(.53+.47*rim)
      bed[i*3+2]=strength-.067*rim
    }
  }
  const bytes=new Uint8Array(size*size*4)
  const step=1/size
  const cuts=[0,.137,.29,.49,.617,.786,1]
  const slopes=[.013,.051,-.017,.008,.035,.017]
  const oxides=[.61,.64,.97,.66,.72,.92]
  const phases=Array.from({length:6},()=>rng()*tau)
  const upper=new Float64Array(7)
  const wx=new Float32Array(size),wy=new Float32Array(size)
  for(let k=0;k<size;k++) {
    wx[k]=rng()-.5;wy[k]=rng()-.5
  }
  const byte=v=>Math.round(sat(v)*255)
  for(let i=0;i<size;i++){
    const a=tau*i*step
    for(let k=0;k<6;k++){
      const phase=phases[k]
      upper[k]=cuts[k]+.016*Math.sin(a+phase)+.009*Math.sin(2*a+phase*1.72)+.0016*Math.cos(5*a+phase)
    }
    upper[6]=upper[0]+1
    let layer=0
    const disruption=.95*Math.sin(3*a+.48)+.48*Math.sin(11*a+.6)+.08*Math.sin(56*a)+wx[i]*.29
    const start=Math.ceil(upper[0]*size)
    for(let j=0;j<size;j++) {
      const t=(start+j)*step
      if(t>=upper[layer+1]&&layer<5)layer++
      const dy=t-upper[layer],span=upper[layer+1]-upper[layer]
      const b=dy/span
      const w=phases[layer]
      const skew=slopes[layer]*Math.sin(a+w)+.0074*Math.sin(a*2+w*3)
      const warped=t+skew*(1.17-.53*b)+.0041*Math.sin(2*a+7*b+w)+.0023*Math.sin(a*5+21*t)
      const g=rng()-.5
      const q=warped*rows+disruption+.78*g+.39*wy[j]+.67*Math.sin(34*a+58*t)
      let k=Math.floor(q)
      const f=fade(q-k),next=((k+1)&mask)*3
      k=(k&mask)*3
      const quartz=bed[k]+(bed[next]-bed[k])*f
      const iron=bed[k+1]+(bed[next+1]-bed[k+1])*f
      const cut=sat(1-Math.abs(dy+.0015*g-.003)/.006)
      const coat=sat(.49+.37*Math.sin(a*2+w+b*.83)+.18*Math.cos(6*a+2.01*w+b*3.1)+g*.22)
      const pigment=oxides[layer]
      const p=4*(i+size*((j+start+size)%size))
      bytes[p]=byte(quartz*(.39+coat*.7)+.043*g)
      bytes[p+1]=byte(iron*pigment+.61*cut*coat+.079*g)
      bytes[p+2]=byte(bed[k+2]+(bed[next+2]-bed[k+2])*f-.31*cut*coat+.074*g)
    }
  }
  for(let k=0;k<bytes.length;k+=4){
    const top=(k+4*size)%bytes.length,bottom=(k+bytes.length-4*size)%bytes.length
    bytes[k+3]=byte(.5+(bytes[bottom+2]-bytes[top+2])*(size/768)/220)
  }
  return bytes
}
