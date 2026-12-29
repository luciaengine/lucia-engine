// Hart's-tongue fern. Young blades rise through a loose crown of older,
// spreading fronds. Each leaf is one pleated strip, including its midrib.
const pi=Math.PI,tau=2*pi
const sat=x=>Math.min(1,Math.max(0,x))
const smooth=(a,b,x)=>{
  const t=sat((x-a)/(b-a))
  return t*t*(3-2*t)
}

export function hartsTongueShape(b,rng,h,variant,compact=false){
  const palette=[
    [0x326634,0x458731,0x77aa44],[0x226132,0x408744,0x75b048],[0x286043,0x408c59,0x7aab51]
  ][variant]
  const leaves=palette.map((hex,i)=>h.paint(hex,[0x536931,0x82923a,0x9ca64c][i],.653,1))
  const phase=tau*rng()
  for(let i=0;i<13;i++){
    const level=compact||i<8||i===9?0:i<11?1:2
    // Keep an upward opening in the centre and stagger older leaves at
    // the foot. The same angles and colours define the distant crown.
    const rank=[.24,.71,.47,.06,1,.31,.89,.16,.51,.035,.68,.197,.96][i]
    const angle=phase+i*2.39996+(rng()-.5)*.49
    const radius=.035-.023*rank,d=h.direction(angle),s=h.across(d)
    const base=h.step(h.vec(),d,radius,-.009)
    const reach=(.46-.31*rank)*(.88+.21*rng())
    const rise=(.073+.492*rank**1.53)*(.91+.139*rng())
    const arch=.261+.201*(1-rank)+.11*rng()
    const sway=(rng()-.5)*.187,roll=(rng()-.5)*1.367
    const width=(.049-.009*rank)*(.864+.263*rng())
    const tone=leaves[Math.min(2,Math.floor(rank*1.73+.92*rng()))]
    const stations=compact?5:18,columns=compact?[-1,0,1]:[-1,-.46,0,.46,1]
    for(let j=0;j<=stations;j++){
      const t=j/stations
      const p=h.step(base,d,reach*t*(.53+.47*t),rise*t+arch*t*(1-t*t),sway*t*t)
      const tangent=h.step(h.vec(),d,reach*(.53+.94*t),rise+arch*(1-3*t*t),sway*2*t).normalize()
      const side=s.clone().addScaledVector(tangent,-s.dot(tangent)).normalize()
        .applyAxisAngle(tangent,roll*t+.218*Math.sin(5.83*t+angle))
      const face=h.vec().crossVectors(side,tangent).normalize()
      const flare=.095+.905*smooth(.068,.237,t)
      const lobes=1+.286*Math.exp(-(((t-.245)/.067)**2))-.129*Math.exp(-(((t-.358)/.079)**2))
      const w=width*flare*lobes*(.017+.983*(1-t**4.75)**.55)
      let k
      for(const u of columns){
        const edge=Math.abs(u),a=17.43*t+angle*3.13+1.072*u
        const wave=Math.sin(a)*.259+.106*Math.sin(2.42*a)
        const ripple=wave*Math.sin(pi*t)*edge**2
        const point=p.clone().addScaledVector(side,w*u*(1+ripple*.56))
          .addScaledVector(face,w*(.186*(1-edge)+ripple))
          .addScaledVector(tangent,-w*.656*edge*smooth(.07,.22,t)*(1-smooth(.22,.32,t)))
        const n=face.clone().addScaledVector(side,u*(.272-1.42*ripple))
          .addScaledVector(tangent,-.32*Math.cos(a)*edge).normalize()
        const shade=(.67+.421*t)*(.95+.143*(1-edge)+ripple*.29)
        const id=b.point(point,n,tone,t,u,shade,p,level,-.2,base)
        if(u===-1)k=id
      }
      if(j)b.strip(k,columns.length,level)
    }
  }
}

// Narrow oblique rows of sori on the back of the blade. Keep the markings
// with the veins in one filtered map, so both bend with the actual margin.
export function strapPixels(){
  const width=192,data=new Uint8Array(width*width*4)
  const dist=x=>Math.abs(x-Math.round(x))
  for(let j=0;j<width;j++)for(let i=0;i<width;i++){
    const t=(j+.5)/width,u=(i+.5)*2/width-1,s=Math.abs(u)
    const a=20.3*t-1.19*s+.072*Math.sin(21*t+.43*u)+.21*Math.sign(u)
    const vein=1-smooth(.018,.19,dist(a*2))
    const rib=1-smooth(.024,.106,s)
    const plate=smooth(.214,.334,t)*(1-smooth(.735,.843,t))
    const stripe=plate*(1-smooth(.084,.159,dist(a)))*smooth(.14,.211,s)*(1-smooth(.668,.79,s))
    const shade=.043*Math.sin(97*t+5*u)+.025*Math.cos(45*t-3*u)+.033*Math.cos(8*a)
    const k=4*(j*width+i)
    data[k]=255*sat(rib+.51*vein)
    data[k+1]=255*sat(.445+.292*rib+.107*vein+shade)
    data[k+2]=255*sat(stripe)
    data[k+3]=255*smooth(.837+.028*Math.sin(43*t+2*u),.996,s)
  }
  return {data,width,height:width}
}
