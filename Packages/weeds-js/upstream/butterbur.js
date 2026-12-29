// A butterbur leaf opens from the petiole outwards. Each sector between
// two main ribs is one fold of a single open, kidney-shaped surface. Its
// UVs measure the angle of the vein fan and the distance from the joint.
const pi=Math.PI,tau=2*pi
const sat=x=>Math.min(1,Math.max(0,x))

function parasol(b,h,root,base,d,lean,cup,size,phase,mat,level,compact){
  const n=h.vec(-lean*d.x,1,-lean*d.z).normalize()
  const side=h.across(d).applyAxisAngle(d,.233*Math.sin(phase*2))
  const forward=h.vec().crossVectors(n,side).normalize()
  n.crossVectors(side,forward).normalize()
  const anchor=level?root:base
  function surface(u,t){
    const phi=u*(2.76+.08*Math.sin(phase+2*u))+.044*Math.sin(7*u+phase)
    const x=Math.cos(phi),y=Math.sin(phi),a=pi*8*u
    const lobe=.046*Math.cos(a+.19)+.029*Math.sin(23*u+phase)-.023*Math.cos(39*u-phase)
    const notch=1-.31*sat((Math.abs(u)-.67)*3.05)**2
    const radius=size*t*notch*(.915+.152*x+.056*Math.sin(3*phi+phase)+lobe*t*t)
    const fold=.036*(1-Math.cos(a))*(1-.59*t)
    const roll=.17*Math.sin(2*phi+phase)+.073*Math.sin(5.3*phi-phase)
    const height=radius*(cup+.234-.553*t*t+roll*t+fold+.049*Math.sin(45*u+phase)*t**4)
    return base.clone().addScaledVector(forward,x*radius).addScaledVector(side,y*radius*1.081)
      .addScaledVector(n,height+cup*size*y*y*t*t*.94)
  }
  const rings=compact?[.61,1]:[.176,.397,.618,.83,1],sectors=compact?12:48
  const joint=b.point(base,n,mat,0,0,.78,base,level,-.2,anchor)
  let last
  for(const t of rings){
    let k
    for(let i=0;i<=sectors;i++){
      const u=i*2/sectors-1,p=surface(u,t)
      const normal=h.vec().crossVectors(surface(u+.003,t).sub(surface(u-.003,t)),
        surface(u,t+.003).sub(surface(u,t-.003))).normalize()
      const rib=Math.cos(pi*8*u)
      const edge=1+.137*t*t+.052*Math.sin(17*u+phase+t*2)
      const shade=(.79+.196*t+.106*rib)*edge
      const id=b.point(p,normal,mat,t,u,shade,base,level,-.2,anchor)
      if(!i)k=id
      else if(!last)b.triangle(joint,id-1,id,level)
    }
    if(last)b.strip(k,sectors+1,level)
    last=k
  }
  if(compact||level)return
  // Edges break into two short teeth per segment at arm's length. At
  // distance each tooth settles back against its parent edge.
  for(let i=0;i<sectors;i++){
    const u=i*2/sectors-1,left=surface(u,1),right=surface(u+2/sectors,1)
    const t=.42+.192*Math.sin(phase+i*13.42)
    const mid=left.clone().lerp(right,t)
    const ray=mid.clone().sub(base).normalize()
    const normal=h.vec().crossVectors(right.clone().sub(left),ray).normalize()
    const tooth=mid.clone().addScaledVector(ray,size*(.022+.012*Math.sin(phase+i*7.796)))
    const k=b.point(tooth,normal,mat,1,u+2*t/sectors,1.18,base,1,-.2,mid)
    b.triangle(last+i,k,last+i+1,1)
    const edge=tooth.clone().lerp(right,.61)
    const tip=edge.clone().addScaledVector(ray,size*.012).addScaledVector(normal,size*.004)
    const j=b.point(tip,normal,mat,1,u+1.54/sectors,1.26,base,2,-.2,edge)
    b.triangle(k,j,last+i+1,2)
  }
}

export function butterburShape(b,rng,h,variant,compact){
  const stem=h.paint(0x9ca258,0x885735,.39)
  const greens=[0x336233,0x437a38,0x56883e,0x76a441,0x8eab4d].map((c,i)=>h.paint(c,[0x986633,0xb28939,0xb39a42,0xbd9641,0xc0ad57][i],.61,1))
  const offset=rng()*tau
  for(let i=0;i<6;i++){
    const level=i<4?0:i===4?1:2
    if(compact&&level)break
    const angle=offset+i*2.39+(rng()-.5)*.49,d=h.direction(angle)
    const height=[.87,.624,.511,.741,.432,.59][i]*(.92+.146*rng())*(1+.051*variant)
    const reach=[.277,.46,.58,.505,.395,.125][i]*(.89+.251*rng())
    const size=[.47,.37,.31,.294,.209,.179][i]*(.88+.214*rng())
    const lean=[.24,-.374,-.5,.071,-.42,1.96][i]+(rng()-.5)*.366
    const cup=(i===5?.73:.163)+.106*rng(),sway=(rng()-.5)*.128
    const root=h.step(h.vec(),d,.087,-.021),path=[]
    const steps=compact?2:6
    for(let j=0;j<=steps;j++){
      const t=j/steps
      path.push(h.step(root,d,reach*t*(1.71-.71*t),height*t,sway*Math.sin(pi*t)))
    }
    const mat=greens[i>3?i-1:Math.floor(rng()*2)+(i===0?1:0)]
    const phase=rng()*tau
    b.stalk(path,path.map((p,j)=>size*(.061-.024*j/steps)),stem,level,compact?3:6)
    parasol(b,h,root,path.at(-1),d,lean,cup,size,phase,mat,level,compact)
  }
}

// Eight sectors of pale branching veins with a shaded pocket on one side
// of each rib. The four independent masks share a single mip chain.
export function palmatePixels(){
  const width=192,data=new Uint8Array(width*width*4)
  const dist=t=>Math.abs(t-Math.round(t)),ridge=(x,w)=>sat(1-x/w)**2
  for(let j=0;j<width;j++)for(let i=0;i<width;i++){
    const t=(j+.5)/width,u=(i+.5)/width
    const a=8*u+.033*t*Math.sin(23*u+8*t),f=dist(a)
    const x=7.21*t-1.42*f+.216*Math.sin(a*1.57)-.109*Math.sin(f*12+a*2)
    const main=ridge(f,.121-.087*t)
    const branch=ridge(dist(x),.169-.082*t)*sat(f*8)*sat(3-5*f)*sat(t*4)
    const net=ridge(dist(3.21*x+5.73*f),.22)*sat(t*6)
    const relief=.53*main+.26*branch+.095*net-.21*ridge(dist(a-.054),.127)
    const shade=Math.sin(47*u+11*t)*Math.cos(29*t-7*u)*.41+.38*Math.cos(23*u+2.7*Math.sin(25*t+17*u))
    const grain=.44*Math.sin(78*u+147*t)*Math.sin(321*u-107*t)+.21*Math.cos(202*t+157*u)
    const k=4*(i+width*j)
    data[k]=255*sat(main+.65*branch+.24*net)
    data[k+1]=255*sat(.5+relief+.056*shade+.044*grain)
    data[k+2]=255*sat(.5+.41*shade+.24*grain)
    data[k+3]=255*sat((t-.916)*12+.21*grain)
  }
  return {data,width,height:width}
}
