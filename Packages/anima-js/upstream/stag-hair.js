import {BufferAttribute,Matrix4} from 'three'
import {splitCharts} from './groom.js'
import {smooth} from './frame.js'
import {vec,mix,bell} from './stag-shape.js'
import {skull,earAxis,JOINTS} from './stag-skeleton.js'
import {eyeRadius,glandDepth,glandLine,mouth,nosePad} from './stag-head.js'

const {abs,sin,cos,min,max,sqrt,hypot,floor,sign}=Math
const toFace=skull.clone().invert()

// A stationary field in metres, shared by the undercoat and the roots
// of the longer fibres. Use different frequencies for colour and flow.
function corner(x,y,z) {
  let k=Math.imul(x,73856093)^Math.imul(y,19349663)^Math.imul(z,83492791)
  k=Math.imul(k^(k>>>13),0x5bd1e995)
  return (k^(k>>>15))/2147483648
}
export function mottling({x,y,z},scale) {
  const i=floor(x*=scale),j=floor(y*=scale),k=floor(z*=scale)
  const a=smooth(0,1,x-i),b=smooth(0,1,y-j),c=smooth(0,1,z-k)
  return mix(mix(mix(corner(i,j,k),corner(i+1,j,k),a),mix(corner(i,j+1,k),corner(i+1,j+1,k),a),b),
    mix(mix(corner(i,j,k+1),corner(i+1,j,k+1),a),mix(corner(i,j+1,k+1),corner(i+1,j+1,k+1),a),b),c)
}

function growth(dir,p,n,neck,swirl,noise) {
  const {x,y,z}=p,crest=smooth(.3,.91,n.y),belly=smooth(-.49,-.968,n.y)
  const leg=smooth(1.015,.593,y)*smooth(.168,.317,abs(x))*smooth(.651,.441,x)
  const xLeg=x>0?-.11:-.071-.65*smooth(.393,.577,y)
  const flank=smooth(-.183,-.323,x)*smooth(1.12,.841,y)
  const blade=smooth(.123,.405,x)
  dir.set(mix(-1+.55*blade*(1-crest),xLeg,leg),-.253-.71*blade-.38*flank-.78*leg+swirl,
    (.416*crest+.24*belly)*sign(z)+.19*noise)
  if(neck){
    const throat=smooth(.14,.02,abs(z))*smooth(1.587,1.286,y)
    dir.set(-.592+.33*throat+swirl,-1,sign(z)*.29*crest+.23*noise)
  }else if(x<-.512){
    const rear=smooth(-.512,-.693,x)*smooth(.533,.834,y)
    dir.x=mix(dir.x,-.21,rear)
    dir.y=mix(dir.y,-1+swirl,rear)
    dir.z+=sign(z)*.19*rear
  }
  return dir.projectOnPlane(n).normalize()
}

// The lay of the face runs back from the nose, down across the cheek and
// over the poll. It turns into the lay of the neck within the fold.
const along=vec()
function lay(dir,p,q,n,nape,swirl,noise) {
  const {x,y,z}=q
  // Part around the orbit. On the forehead one off-centre whorl
  // feeds the hair between the pedicles and out over both brows.
  const brow=bell((x-.15)/.067,(y-.021)/.041)
  const slope=-.62*smooth(.012,-.086,y)*smooth(.3,.1,x)+.17*smooth(.036,.083,y)
    +brow*19*(y-.021)+swirl
  const dx=x-.108,dz=z+.005,r=hypot(dx,dz)
  const turn=smooth(.064,.021,r)*smooth(.047,.085,y)
  const scale=turn/max(.004,r)
  along.set(turn-1+(.43*dx-.9*dz)*scale,slope*(1-.83*turn),
    (.1*noise+.23*smooth(.031,.094,y))*sign(z)+(.9*dx+.43*dz)*scale)
    .transformDirection(skull).projectOnPlane(n).normalize()
  if(!nape)return dir.copy(along)
  growth(dir,p,n,true,swirl,noise)
  return dir.multiplyScalar(nape).addScaledVector(along,1-nape).projectOnPlane(n).normalize()
}

// Cut the chart where the cheek joins the neck, then fit the back of the
// face to its lay. Both sides of the cut have the same scale and flow.
export function combCheek(geo,areas,g,passes) {
  const start=g.regions.find(row=>row.name==='face').start,count=geo.attributes.position.count
  const {extra}=splitCharts(geo,(a,b,c)=>max(a,b,c)<start?1:2)
  for(const i of extra){
    g.nape[areas.length]=1
    areas.push(areas[i])
  }
  const {position,normal,uv}=geo.attributes,idx=geo.index.array
  const q=vec(),a=vec(),b=vec(),n=vec(),u=vec(),v=vec(),total=areas.length
  const free=new Uint8Array(total),mass=new Float32Array(total)
  const delta=new Float32Array(2*total),out=new Float32Array(2*total)
  for(let i=start;i<total;i++){
    const part=areas[i]
    free[i]=i>=count||part==='nape'||part==='cheek'||
      part==='face'&&q.fromBufferAttribute(position,i).applyMatrix4(toFace).x<.343?1:0
  }
  const links=[]
  for(let k=0;k<idx.length;k+=3)for(let i=0;i<3;i++){
    const j=idx[k+i],l=idx[k+(i+1)%3]
    if(!free[j]&&!free[l])continue
    a.fromBufferAttribute(position,j)
    b.fromBufferAttribute(position,l).sub(a)
    n.fromBufferAttribute(normal,j)
    const noise=mottling(a,21),nape=g.nape[j]??0
    lay(u,a,q.copy(a).applyMatrix4(toFace),n,nape,.24*noise,noise).negate()
    v.crossVectors(n,u).multiplyScalar(sign(a.z)||1)
    const scale=mix(8.24+2.6*smooth(.115,.317,q.x),3.73,nape),w=1/(.004+b.length())
    const du=u.dot(b)*scale*w,dv=v.dot(b)*(scale+.68)*w
    links.push(j,l,w)
    delta[2*j]-=du;delta[2*j+1]-=dv;mass[j]+=w
    delta[2*l]+=du;delta[2*l+1]+=dv;mass[l]+=w
  }
  for(let s=0;s<passes;s++){
    out.set(delta)
    for(let k=0;k<links.length;k+=3){
      const j=links[k],l=links[k+1],w=links[k+2]
      out[2*j]+=uv.getX(l)*w;out[2*j+1]+=uv.getY(l)*w
      out[2*l]+=uv.getX(j)*w;out[2*l+1]+=uv.getY(j)*w
    }
    for(let i=start;i<total;i++)if(free[i])uv.setXY(i,out[2*i]/mass[i],out[2*i+1]/mass[i])
  }
  // The stalk and forehead intersect. Across the join project the same
  // patch of down onto both, then ease back to the combed cheek over 46 mm.
  for(let i=start;i<count;i++){
    if(areas[i]!=='face'&&areas[i]!=='cheek'&&areas[i]!=='pedicle')continue
    q.fromBufferAttribute(position,i).applyMatrix4(toFace)
    const {x,y}=q,z=abs(q.z)
    // Distance from the sloping centre of the antler base in skull space.
    const r=hypot(x-.058,z-.04-.21*(y-.055))
    const f=smooth(.1,.054,r)*smooth(-.022,.022,y)*smooth(.119,.101,y)
    if(!f)continue
    // Match the cheek's scale and phase. Turn the fibres over the crown
    // where the side projection would otherwise flatten at the midline.
    const along=7.5*x-1.9*y-1.2*z+.34
    const across=9*y-1.25+.21*max(0,1-z/.045)**2
    uv.setXY(i,mix(uv.getX(i),along,f),mix(uv.getY(i),across,f))
  }
}

// Fit chart gradients to the same growth field as the outer hairs. A
// few Jacobi passes distribute stretch where the two sides wrap around
// the elbows and shoulders. The fit runs only during construction.
export function combTrunk(geo,areas,passes) {
  const {position,normal,uv}=geo.attributes,idx=geo.index.array
  const end=areas.indexOf('tail')
  const out=new Float32Array(end*2),delta=new Float32Array(end*2),mass=new Float32Array(end)
  const weights=new Float32Array(idx.length)
  const a=vec(),b=vec(),n=vec(),u=vec(),v=vec()
  for(let k=0;k<idx.length&&idx[k]<end;k+=3){
    if(areas[idx[k]]==='hoof')continue
    for(let i=0;i<3;i++){
      const j=idx[k+i],l=idx[k+(i+1)%3]
      a.fromBufferAttribute(position,j)
      b.fromBufferAttribute(position,l).sub(a)
      n.fromBufferAttribute(normal,j)
      const noise=mottling(a,21),neck=areas[j]==='neck'
      growth(u,a,n,neck,.24*noise,noise).negate()
      v.crossVectors(n,u).multiplyScalar(sign(a.y<.685?n.z:a.z))
      const scale=neck?3.73:4.71+2.01*smooth(.886,.419,a.y)
      const w=weights[k+i]=1/(.004+b.length())
      delta[2*j]-=u.dot(b)*scale*w
      delta[2*j+1]-=v.dot(b)*(scale+.68)*w
      mass[j]+=w
    }
  }
  for(let s=0;s<passes;s++){
    out.set(delta)
    for(let k=0;k<idx.length&&idx[k]<end;k+=3){
      for(let i=0;i<3;i++){
        const w=weights[k+i]
        if(!w)continue
        const j=idx[k+i],l=idx[k+(i+1)%3]
        out[2*j]+=uv.getX(l)*w
        out[2*j+1]+=uv.getY(l)*w
      }
    }
    for(let i=0;i<end;i++)if(mass[i]){
      const rear=smooth(-.52,-.686,position.getX(i))*smooth(.541,.809,position.getY(i))
      const w=.78*smooth(.464,.653,position.getY(i))*(1-.98*rear)
      uv.setXY(i,mix(uv.getX(i),out[2*i]/mass[i],w),mix(uv.getY(i),out[2*i+1]/mass[i],w))
    }
  }
  haunches(geo,areas,end)
}

// Give the descending hairs their own projection under the tail and
// down the Achilles tendon. Continuing the fold from the spine here
// would mirror the pigment and turn the hair across the hock.
function haunches(geo,areas,end) {
  const {position,normal}=geo.attributes
  const p=vec(),n=vec(),v=vec()
  const {which,extra}=splitCharts(geo,(a,b,c)=>{
    if(a>=end||position.getX(a)>-.38)return 1
    p.fromBufferAttribute(position,a).add(v.fromBufferAttribute(position,b))
      .add(v.fromBufferAttribute(position,c)).multiplyScalar(1/3)
    if(p.x>-.45||p.y<.392||p.y>1.042)return 1
    n.fromBufferAttribute(normal,a).add(v.fromBufferAttribute(normal,b))
      .add(v.fromBufferAttribute(normal,c)).normalize()
    return n.x<-.57+.093*smooth(.62,.774,p.y)?2:1
  })
  const {uv,coat}=geo.attributes
  for(const i of extra){
    const j=areas.length,f=coat.getZ(i)*.56
    areas.push(areas[i])
    coat.setZ(i,f)
    coat.setZ(j,f)
  }
  for(let i=0;i<which.length;i++)if(which[i]===2){
    p.fromBufferAttribute(geo.attributes.position,i)
    const {x,y,z}=p
    const fan=sign(z)*smooth(.088,.169,abs(z))*(.44*smooth(.439,.824,y)-.287)
    const noise=mottling(p,14)
    uv.setXY(i,5.45*y+.68*x-.4*abs(z)+.07*noise,
      6.31*z-fan+.048*noise+.019*mottling(p,29)+.077*sin(8*y+13*z))
  }
}

// A dense winter coat bridges the narrow hollows between muscles. Blend
// the shading of both skin and guards toward the slope of each broad
// muscle, tapering out before the spine, rump patch and lower joints.
export function muscleMask({x,y,z}) {
  if(y<.65||y>1.242||abs(z)<.084||x<-.657||x>.58||abs(x)<.061)return 0
  const lateral=smooth(.084,.146,abs(z))*smooth(.65,.792,y)*smooth(1.242,1.107,y)
  // Leave the abrupt turn onto the inside of the stifle intact.
  const socket=x<0?1-smooth(-.376,-.275,x)*smooth(.976,.859,y):1
  return lateral*socket*smooth(.061,.192,abs(x))*smooth(x>0?.58:.657,x>0?.434:.517,abs(x))
}
function muscleCoat({position,normal,tuft,uv}) {
  const p=vec(),n=vec(),slope=vec()
  for(let i=0;i<position.count;i++){
    p.fromBufferAttribute(position,i)
    const blend=muscleMask(p)
    if(!blend)continue
    const {x,y,z}=p
    const fore=x>0
    const axis=fore?.47:.31
    const across=fore?x-.378+axis*(y-.947):x+.451+axis*(y-.921)
    const along=across/(fore?.154:.183)
    const muscle=bell(along,(y-.929)/.251),ridge=.39*along*muscle
    slope.set(ridge,axis*ridge+1.79*(y-.949),sign(z)).normalize()
    n.fromBufferAttribute(normal,i)
    n.lerp(slope,.735*blend*smooth(-.04,.69,n.z*sign(z))).normalize()
    normal.setXYZ(i,n.x,n.y,n.z)
    // Bend the undercoat after fitting the chart so the change cannot
    // propagate down a leg through the smoothing passes.
    if(!tuft.getZ(i))uv.setY(i,uv.getY(i)+(fore?-.132:.162)*blend*muscle)
  }
}

// A stratified sample of the actual skin. All members of a lock inherit
// the same barycentric root, even where an arm meets the chest.
export function growHair(geo,areas,g,raised) {
  const attrs=geo.attributes,source=geo.index.array
  const singles=g.count(14950,1770,307),locks=g.count(1087,555,238)
  // Spend two triangles from a side branch on a cut down the centre
  // of the close lock. The smaller levels resolve a single tip.
  const split=g.level===0
  const rows=g.count(3,2,1),forks=g.count(2,0,0),wisps=g.count(6,1,0)
  const groups=g.count(3900,661,246),groupRows=g.count(2,1,1)
  const perLock=2*rows-1+(split?2:0)+forks*3+wisps
  const curls=g.count(351,63,0),lining=g.count(1560,173,29)
  const fringeTail=g.count(413,114,42),beard=g.count(345,117,32)
  const curlRows=g.count(3,1,1),earRows=g.count(2,1,1)
  const muzzle=g.count(928,103,16),faceTufts=g.count(1860,221,27)
  const crown=g.count(486,71,9),hanging=g.count(116,102,69)
  const strips=singles+locks*(1+forks+wisps)+curls+lining+groups+fringeTail+beard+muzzle+crown+hanging
  const triangles=singles+locks*perLock+curls*(2*curlRows-1)+lining*(2*earRows-1)+muzzle+crown
    +(groups+fringeTail+beard)*(2*groupRows-1)+3*faceTufts+hanging*(2*rows-1)
  // Three facial fibres share four root vertices along the skin.
  const count=attrs.position.count,total=count+triangles+2*strips+4*faceTufts
  const index=new (total<65535?Uint16Array:Uint32Array)(source.length+triangles*3)
  index.set(source)
  for(const [key,attr] of Object.entries(attrs)){
    const array=new attr.array.constructor(total*attr.itemSize)
    array.set(attr.array)
    geo.setAttribute(key,new BufferAttribute(array,attr.itemSize,attr.normalized))
  }
  const {position,normal,color,uv,coat,tuft,skinWeight,skinIndex}=attrs
  const p=vec(),n=vec(),dir=vec(),side=vec(),a=vec(),b=vec(),c=vec(),tmp=vec()
  const area=new Float64Array(source.length/3),weights=new Float32Array(JOINTS)
  const ids=new Uint8Array(4),mass=new Float32Array(4)
  let seed=42337,vertex=count,offset=source.length,lightAtRoot=0,thinAtRoot=0
  const random=()=>((seed=Math.imul(seed,1664525)+1013904223>>>0)/4294967296)
  function scatter(amount,density,grow,bodyShare=0) {
    if(!amount)return
    let sum=0,head=0,wing=0
    for(let i=0;i<source.length;i+=3){
      const j=source[i]
      if(bodyShare&&!head&&i&&g.nape[j]!=null)head=i/3
      if(bodyShare&&!wing&&areas[j]==='wing')wing=i/3
      a.fromBufferAttribute(position,j)
      const weight=density(areas[j],a,j,i)
      if(weight>0){
        b.fromBufferAttribute(position,source[i+1])
        c.fromBufferAttribute(position,source[i+2])
        sum+=weight*b.sub(a).cross(c.sub(a)).length()
      }
      area[i/3]=sum
    }
    if(head){
      // Keep the original sampling density up to the nose. Otherwise a
      // change of nasal area also moves guards on the poll and alters
      // the measured clearance of the rack. Distribute the balance over
      // the appendages that follow the cranium in the index buffer.
      const body=area[head-1],total=body/bodyShare
      const scale=g.count(.8522580671020309,.8611139990558208,.8416036667554136)
      const end=area[wing-1]
      for(let i=head;i<wing;i++)area[i]=body+(area[i]-body)*scale
      const face=area[wing-1],rest=(total-face)/(sum-end)
      for(let i=wing;i<area.length;i++)area[i]=face+(area[i]-end)*rest
      sum=total
    }
    let tr=0,i0,i1,i2,w0,w1,w2
    const sample=(attr,j)=>attr.getComponent(i0,j)*w0+attr.getComponent(i1,j)*w1+attr.getComponent(i2,j)*w2
    for(let i=0;i<amount;i++){
      const pick=sum*(i+random())/amount
      while(area[tr]<=pick)tr++
      i0=source[3*tr];i1=source[3*tr+1];i2=source[3*tr+2]
      const t=sqrt(random())
      w0=1-t;w1=random()*t;w2=t-w1
      p.set(sample(position,0),sample(position,1),sample(position,2))
      n.set(sample(normal,0),sample(normal,1),sample(normal,2)).normalize()
      c.set(sample(color,0),sample(color,1),sample(color,2))
      lightAtRoot=sample(tuft,0)
      thinAtRoot=sample(tuft,1)
      // The short hairs on the folded rim are still translucent when
      // the cartilage beneath them is too thick to light up.
      if(areas[i0]==='ear'||areas[i0]==='earInside')thinAtRoot=max(thinAtRoot,.21*lightAtRoot)
      weights.fill(0)
      for(let k=0;k<4;k++){
        weights[skinIndex.getComponent(i0,k)]+=w0*skinWeight.getComponent(i0,k)
        weights[skinIndex.getComponent(i1,k)]+=w1*skinWeight.getComponent(i1,k)
        weights[skinIndex.getComponent(i2,k)]+=w2*skinWeight.getComponent(i2,k)
      }
      let sumWeight=0
      for(let k=0;k<4;k++){
        let best=0
        for(let j=1;j<JOINTS;j++)if(weights[j]>weights[best])best=j
        sumWeight+=mass[k]=weights[best]
        ids[k]=best
        weights[best]=0
      }
      for(let k=0;k<4;k++)mass[k]/=sumWeight
      grow(areas[i0],i0)
    }
  }

  // Triangle strips follow the bend of a guard hair. Project their
  // normals toward the underlying skin to avoid flat paper highlights.
  function ribbon(rows,len,width,rise,curve,drift,gain,sag,shift=0,hook=0,wet=0,cleft=false) {
    const u=random(),v=random(),roll=(width<.0014?1.39:.39)*(random()-.5)
    if(sag&&len>.12){
      // Allow for the spread of a lock and bending on the ventral
      // joints. Only trim outliers at the long end of the mane.
      const chord=hypot(len*(1-hook*1.35),len*(rise+hook*sin(3.84)),len*drift-.64*shift)
      const fraction=min(1,.181/chord)
      len*=fraction
      shift*=fraction
      sag*=fraction
    }
    const start=vertex,end=2*rows,last=cleft?end+2:end
    // Reserve zero for solid casters, including at the finest roots.
    const opacityMix=max(1/255,smooth(.00027,.00176,width))
    for(let j=0;j<=last;j++){
      let t=floor(j/2)/rows,f=j===end?0:j%2?1:-1
      let x=width*f*(1-t*t),bend=t
      if(cleft){
        // The last pair fans into two separate tapered ends around a
        // recessed centre vertex. Keep their common axis straight past
        // the fork so tight curls cannot fold the tips over each other.
        if(j===end)t=.741+.063*u
        if(j>end){
          const left=j===end+1,shorter=left===(u<.5)
          t=shorter?.869+.109*v:1
          f=left?-.21:.21
          x=width*f*(1.12+1.04*v)
        }else x*=1-.58*t
        bend=min(t,1-1/rows)
      }
      const fan=shift*(1-.64*t)+len*(t*drift+curve*bend*(1-t))
      const lift=len*(t*(rise+.12*(1-t))+hook*sin(3.84*t)-.017-wet*.164*(1-t))+x*roll
      const along=len*t*(1-hook*1.35*t*t)
      const i=vertex++
      tmp.copy(p).addScaledVector(dir,along).addScaledVector(n,lift).addScaledVector(side,fan+x)
      position.setXYZ(i,tmp.x,tmp.y,tmp.z)
      tmp.copy(n).addScaledVector(side,((cleft?.081:.14)*f-roll*.39)*(.26+.74*t)).addScaledVector(dir,.11*t).normalize()
      normal.setXYZ(i,tmp.x,tmp.y,tmp.z)
      const light=mix(1,gain*(.88+.32*t+.06*f),smooth(0,.36,t))
      color.setXYZW(i,min(1,c.x*light),min(1,c.y*light),min(1,c.z*light),1)
      coat.setXYZW(i,.86,wet,lightAtRoot,thinAtRoot)
      uv.setXY(i,u+len*t*(sag?3.54:2.39),v+(sag?5.32:7.82)*x)
      tuft.setXYZW(i,.5+.5*f,t,opacityMix,min(1,sag*t*t))
      if(j>end){
        const mid=start+end
        index[offset++]=j===end+1?mid-2:mid
        index[offset++]=j===end+1?mid:mid-1
        index[offset++]=i
      }else if(j>=2){
        index[offset++]=i-2+(j%2)
        index[offset++]=i-1-(j%2)
        index[offset++]=i
      }
    }
    for(let i=start;i<vertex;i++){
      skinIndex.array.set(ids,4*i)
      skinWeight.array.set(mass,4*i)
    }
  }

  // Change the lay over the scapula and stifle, divide at the spine,
  // then sweep down the outside of each leg along its tendons.
  function winter(part,group,j) {
    const {x,y,z}=p,nape=g.nape[j]??0
    const neck=part==='neck'||part==='nape'
    const leg=smooth(1.015,.593,y)*smooth(.168,.317,abs(x))*smooth(.651,.441,x)
    const crest=smooth(.3,.91,n.y),belly=smooth(-.49,-.968,n.y)
    // Both the crest and throat are close to the midline, but only
    // the free hair on the underside should swing down in the sip.
    const mane=neck?smooth(.14,.02,abs(z))*smooth(1.587,1.286,y)*smooth(-.14,.36,n.x):0
    const wave=mottling(p,21),curl=.286*wave+.34*(random()-.5)
    const tuft=.78+.38*random()+.21*wave
    let length=mix(.028+.017*belly+.007*crest,.014+.01*smooth(.278,.644,y),leg)
    if(neck)length=.035+.018*crest+.048*mane
    // Lengthen over the whole fold between the cheek and the neck.
    if(nape)length=mix(.011,length,smooth(.05,.95,nape))
    length*=tuft*(group?1.03:.78+.37*random())*(1-.116*g.level)
    if(nape)lay(dir,p,tmp.copy(p).applyMatrix4(toFace),n,nape,curl,wave)
    else growth(dir,p,n,neck,curl,wave)
    side.crossVectors(dir,n).normalize()
    const width=length*(group?.046+.049*random():.012+.022*random())*(1+.36*g.level)
    const rise=(group?.074:.186)+(.146+.129*crest)*random()+.047*wave+.118*leg+.063*crest
    const gain=1+(.58*random()-.28+.29*wave)/(1+.67*g.level)
    ribbon(group?groupRows:1,length,width,rise,.51*(random()-.5),.18*curl,gain,neck?2.16*mane*length:0)
  }
  function fringe(part,p,j) {
    if(part==='nape')part='neck'
    if(part==='cheek')return .9*(g.nape[j]??0)
    if(part!=='body'&&part!=='leg'&&part!=='neck')return 0
    const edge=1-abs(normal.getZ(j))
    const nape=part==='neck'?1.67*smooth(-.06,.65,normal.getY(j)):0
    const shin=part==='leg'?1+1.5*smooth(.741,.446,p.y):.91+1.48*smooth(-.571,-.684,p.x)
    return (part==='neck'?.142+nape:shin)*(.303+4.49*edge*edge)
  }
  const density={cheek:13,tail:4,face:2.15,earInside:18,ear:3.64,pedicle:3}
  function fine(part,point,j){
    if(part==='face'){
      const q=tmp.copy(point).applyMatrix4(toFace)
      if(q.x>.3895-.03*smooth(.01,-.02,q.y)||abs(q.y-mouth(q.x))<.014&&q.x>.224)return 0
      if(q.x>.3)return 7
      const r=eyeRadius(q)
      if(r<2.1){
        const gland=smooth(.163,.19,q.x)*smooth(.015,.006,abs(q.y-.008+.57*(q.x-.194)))
        return 68*smooth(.972,1.202,r)*smooth(2.1,1.592,r)*(1-gland)
      }
      if(q.y>.057&&q.x<.166||q.x<.078)return 17
    }
    return density[part]??fringe(part,point,j)
  }
  function guard(part,j){
    if(part==='neck'||part==='nape'||part==='cheek'||part==='leg'||part==='body')return winter(part,false,j)
    const ear=part==='earInside',level=g.level
    if(part==='face'){
      const q=tmp.copy(p).applyMatrix4(toFace)
      if(eyeRadius(q)<2.13){
        // Sweep short hairs past the socket, across the pale boundary.
        const wave=.61*(random()-.5)+.17*mottling(p,158)
        const slope=(q.y-.021)*(14+22*smooth(.115,.194,q.x))+wave
        dir.set(-1,slope,.14*sign(q.z)).transformDirection(skull).projectOnPlane(n).normalize()
        side.crossVectors(dir,n).normalize()
        c.lerp(random()<.37?tmp.set(.36,.245,.149):tmp.set(.066,.041,.027),.12+.19*random())
        ribbon(1,.005+.008*random(),.00013+.00022*random(),.132+.198*random(),
          0,.22*wave,.842+.37*random(),0)
        return
      }
      if(q.x<.081||q.y>.057){
        const curl=q.y>.057
        const flow=mottling(p,43)
        // The tall guards lie back above the shorter rotating coat.
        // Keep their original envelope at the base of the rack.
        const slope=-.46*smooth(.012,-.086,q.y)*smooth(.3,.1,q.x)+.17*smooth(.036,.083,q.y)
        dir.set(-1,slope+.21*flow+.33*(random()-.5),.1*flow*sign(q.z))
          .transformDirection(skull).projectOnPlane(n).normalize()
        side.crossVectors(dir,n).normalize()
        ribbon(1,(curl?.013:.024)*(.64+.92*random()),.00023+.00057*random(),.13+.39*random(),
          0,.429*(random()-.5),.69+.67*random(),0)
        return
      }
    }
    const length=(ear?.023:part==='tail'?.024:.008)*(.53+.81*random())*(level===2?.73:1)
    const width=length*(ear?.012:.037)*(1+.39*level)
    const curl=.33*(random()-.5)+.086*cos(41*p.x+31*p.y)
    if(part==='tail')dir.set(-.119,-1,curl)
    else if(ear)dir.set(-.37+curl,.52+curl,Math.sign(p.z)*.78)
    else dir.set(-1,.386+curl,.061*curl)
    dir.projectOnPlane(n).normalize()
    side.crossVectors(dir,n).normalize()
    const gain=(1+(.61*random()-.29)/(1+.63*level))*(ear?1.37:1)
    ribbon(1,length,width,ear?.35:.265,0,0,gain,0)
  }
  function mane(part,p,j) {
    if(part!=='neck'&&part!=='nape')return 0
    const edge=smooth(.41,.961,p.x-.36*(p.y-1))
    const patch=1+.64*mottling(p,18)+.29*mottling(p,36)
    return (.26+edge+(1.27+.79*g.level)*smooth(.063,.81,normal.getX(j)))
      *smooth(1.61,1.387,p.y)*(1-smooth(.818,.912,p.x)*smooth(1.371,1.48,p.y))*patch
  }
  function lock(){
    const throat=smooth(.521,.886,p.x-.32*(p.y-1))
    const parting=Math.sign(p.z)*smooth(0,.048,abs(p.z))
    const wave=mottling(p,22),swirl=mottling(p,34)
    const flow=.64*sin(p.y*18+3.1*parting+23*p.z)+.39*cos(52*p.x-29*p.y)+.93*wave
    // Let the lower locks sweep into the shorter brisket coat before
    // the ventral curve turns back under the chest.
    const clump=mottling(p,8.3)
    const len=mix(.055,.15,throat)*(.72+.38*random()+.061*flow)*(1+.46*clump)
      *(.33+.67*smooth(1.561,1.344,p.y))*(.36+.3*max(0,clump)+.64*smooth(.728,.99,p.y))
    const band=random(),halfWidth=band<.28?.032:band<.76?.049:.072
    const low=smooth(.81,.698,p.y)*throat
    const width=len*(split?halfWidth:(.049+.062*band)*g.count(1,.944,1.402))*(1-.38*low)
    dir.set(-.64+.44*throat+.136*flow+.13*swirl,-1,.21*parting+.16*flow)
    // Wet, unkempt hair gathers into points. Each tip leans toward the
    // middle of its strand, in staggered rows down the throat.
    const row=floor(p.y/.083),middle=v=>{
      const k=floor(v/.043+.5*(row&1))
      return (k+.5-.5*(row&1)+.38*corner(k,row,9))*.043-v
    }
    const gather=.74*throat/max(.05,len)
    dir.x+=gather*middle(p.x)
    dir.z+=gather*middle(p.z)
    dir.projectOnPlane(n).normalize()
    side.crossVectors(dir,n).normalize()
    const drift=.24*(random()-.5)+.127*flow
    const curve=.64*(random()-.5)+.213*swirl,rise=.05+.134*random()+.27*throat+.108*wave
    const gain=split?.87+.27*random()+.071*swirl:.76+.49*random()+.113*swirl
    // At full reach the underside of the neck turns nearly vertical.
    // Let gravity pull the longer free ends away from its tangent.
    const fall=len*(4.86+.54*wave)*smooth(.74,1.06,p.y)
    const sag=fall*(1+.28*smooth(.113,.39,fall)*throat)+2.17*len*low
    const hook=.029+.048*swirl
    ribbon(rows,len,width,rise,curve,drift,gain,sag,0,hook,0,split)
    for(let j=0;j<forks+wisps;j++){
      const fine=j>=forks
      const scale=.762+.353*random()
      ribbon(fine?1:2,len*scale,width*(fine?.061:.314),rise+.211*(random()-.31),
        curve+.25*(random()-.5),drift+.195*(random()-.5),gain*(split?.91+.2*random():.81+.42*random()),sag*scale,
        (random()-.5)*width*2.97,hook)
    }
  }
  function brow(part,p) {
    if(part!=='face'&&part!=='pedicle')return 0
    const q=tmp.copy(p).applyMatrix4(toFace)
    return smooth(.199,.129,q.x)*smooth(.037,.074,q.y)*smooth(.079,.063,abs(q.z))
  }
  function curl() {
    const q=tmp.copy(p).applyMatrix4(toFace)
    const wave=mottling(q,58)
    const scale=smooth(.179,.094,q.x)
    lay(dir,p,q,n,0,.26*wave,wave)
    side.crossVectors(dir,n).normalize()
    const length=(.011+.014*random())*(.55+.45*scale)
    ribbon(curlRows,length,.00022+.00055*random(),.19+.23*random(),
      .56*(random()-.5)+.43*wave,.36*(random()-.5),.61+.84*random(),0,0,.036+.061*random())
  }
  const earAxes=[earAxis(-1),earAxis(1)]
  const earWidths=earAxes.map((u,i)=>vec().crossVectors(u,vec(.87,.026,i?.644:-.644)).normalize())
  function inner(part,p,j) {
    if(part!=='earInside')return 0
    const [t,,x]=g.ear[j]
    return (.29+abs(x))*smooth(.951,.747,t)*smooth(.016,.211,t)
  }
  function comb(part,j) {
    const [t,,x]=g.ear[j],k=p.z>0?1:0
    // The lining springs from the rolled margin and bends back into
    // the cup. Leave a darker well at the folded base of the ear.
    const wave=mottling(p,61),fluff=smooth(.15,.83,abs(x))
    c.lerp(tmp.set(.643,.512,.372),(.14+.42*random()+.21*fluff)*smooth(.132,.53,t))
    dir.copy(earAxes[k]).addScaledVector(earWidths[k],-.438*x+.148*wave+.34*(random()-.5))
      .projectOnPlane(n).normalize()
    side.crossVectors(dir,n).normalize()
    const length=(.026+.044*random())*(.27+.73*smooth(.923,.39,t))
    ribbon(earRows,length,.00011+.000344*random(),.17+.318*random(),.38*(random()-.5)+.174*wave,
      .29*(random()-.5),.87+.42*random(),0,0,.082+.05*fluff)
  }
  function tail() {
    const twist=mottling(p,34),edge=sign(p.z)
    dir.set(-.087-.94*smooth(1.058,1.167,p.y),-1,-.169*edge+.211*twist).projectOnPlane(n).normalize()
    side.crossVectors(dir,n).normalize()
    const len=(.029+.025*random()+.007*twist)*(.473+.527*smooth(1.151,1.093,p.y))
    ribbon(groupRows,len,len*(.024+.051*random()),.139+.12*random(),.31*twist,
      .241*(random()-.5),.84+.37*random(),0)
  }
  function chin(part,point){
    if(part!=='face')return 0
    const q=tmp.copy(point).applyMatrix4(toFace)
    return smooth(.29,.344,q.x)*smooth(.406,.39,q.x)*smooth(-.003,-.017,q.y-mouth(q.x))
  }
  function clump(){
    const wave=mottling(p,131),length=.006+.006*random()+.003*wave
    const curl=.21*wave+.24*(random()-.5)
    dir.set(-.37+curl,-1,-.28*sign(p.z)+curl).projectOnPlane(n).normalize()
    side.crossVectors(dir,n).normalize()
    ribbon(groupRows,length,.00014+.00042*random(),.28+.29*random(),.35*wave,curl,
      .73+.46*random(),0,0,0,.84+.16*wave)
  }
  function muzzleEdge(part,point,j){
    if(part!=='face'&&!(part==='wing'&&g.alar[j]===0))return 0
    const q=tmp.copy(point).applyMatrix4(toFace)
    if(q.x<.338||q.y<-.073)return 0
    const lip=smooth(.002,.011,abs(q.y-mouth(q.x)))
    return lip*smooth(.338,.387,q.x)*(1-nosePad(q))*(.62+smooth(.02,-.018,q.y))
  }
  function lipHair(){
    const q=tmp.copy(p).applyMatrix4(toFace),sideways=sign(q.z)
    const lip=q.y-mouth(q.x),edge=nosePad(q),wave=mottling(q,113)
    const slope=lip<0?-.63:mix(-.14,.26,smooth(-.015,.034,q.y))
    dir.set(-1,slope+.32*wave+.26*(random()-.5),sideways*(.15+.09*wave))
      .transformDirection(skull).projectOnPlane(n).normalize()
    side.crossVectors(dir,n).normalize()
    const length=(.004+.0057*random())*(1-.66*edge)*(.63+.37*smooth(0,.01,abs(lip)))
    c.lerp(tmp.set(.38,.275,.166),(.018+.078*random())*(1-edge))
    ribbon(1,length,(.00015+.000186*random())*(1+.47*g.level),.123+.213*random(),
      0,.18*(random()-.5),.64+.57*random(),0,0,0,.4)
  }
  function facial(part,point,j){
    if(part!=='face'&&part!=='cheek'&&part!=='lid')return 0
    const q=tmp.copy(point).applyMatrix4(toFace)
    if(q.x>.396||q.y<-.107||q.x<.026)return 0
    const orbit=eyeRadius(q)
    if(part==='lid')return 6.8*smooth(.59,.818,orbit)*smooth(1.13,.91,orbit)
    const lip=mix(1,smooth(.008,.025,abs(q.y-mouth(q.x))),smooth(.214,.298,q.x))
    const ridge=smooth(.062,.014,abs(q.z))*smooth(.017,.048,q.y)
    const brow=bell((orbit-1.42)/.51,(q.y-.047)/.034)
    const bridge=smooth(.181,.273,q.x)*smooth(.39,.363,q.x)*smooth(-.026,.018,q.y)
    const bank=glandDepth(q.x)*bell((abs(q.y-glandLine(q.x))-.0037)/.0038,0)
    return lip*(.73+2.31*ridge+2.94*brow+.86*bridge+6.6*bank)*smooth(.95,1.22,orbit)
      *smooth(.396,.352,q.x)*smooth(.62,.16,g.nape[j]??0)*smooth(-.107,-.048,q.y)
  }
  function brush(part,j){
    const q=tmp.copy(p).applyMatrix4(toFace)
    const close=smooth(.181,.374,q.x),brow=smooth(2,1.14,eyeRadius(q))
    const wave=mottling(q,84),curl=mottling(q,37)
    lay(dir,p,q,n,g.nape[j]??0,.23*wave+.15*curl+.29*(random()-.5),curl)
    if(part==='lid'){
      // Sweep around the opening. The down at the inner corner would
      // otherwise cross the wet line and stick out over the cornea.
      const dx=q.x-.15
      side.set(dx,2.47*(q.y-.021+.087*dx),0).transformDirection(skull).projectOnPlane(n).normalize()
      dir.addScaledVector(side,max(0,.34-dir.dot(side))).normalize()
    }
    side.crossVectors(dir,n).normalize()
    const fold=glandDepth(q.x)*bell((q.y-glandLine(q.x))/.009,0)
    const length=mix(.0145,.0094,close)*(.78+.46*random()+.21*curl)
      *(part==='lid'?.47:1-.29*brow-.31*fold)
    const width=(.00058+.00057*random())*(1+.31*g.level)*(part==='lid'?.68:1-.19*close)
    const rise=(.128+.24*random()+.063*wave)*(1-.63*fold)
    const tint=.54+.91*random()+.24*wave
    const scatter=min(1,lightAtRoot+.17+.128*random()),u=random(),v=random()
    // Alternating roots and tips make three narrow, independently
    // tapered triangles. Keep the root normal at the skin and let
    // individual tips catch the light as they separate from it.
    for(let k=0;k<7;k++){
      const i=vertex++,tip=k&1,len=length*tip*(.65+.54*random())
      const x=(k-3)*.5*width,fan=x+len*(.13*(random()-.5)+.023*(k-3))
      const height=len*(rise+.196*(random()-.5))-.00015
      tmp.copy(p).addScaledVector(dir,len).addScaledVector(n,height).addScaledVector(side,fan)
      position.setXYZ(i,tmp.x,tmp.y,tmp.z)
      tmp.copy(n).addScaledVector(side,tip*.38*(random()-.5)).addScaledVector(dir,.12*tip).normalize()
      normal.setXYZ(i,tmp.x,tmp.y,tmp.z)
      const light=tip?tint*(.74+.61*random()):.93
      color.setXYZW(i,min(1,c.x*light),min(1,c.y*light),min(1,c.z*light),1)
      coat.setXYZW(i,.86,0,scatter,0)
      uv.setXY(i,u+len*8.6,v+fan*10)
      tuft.setXYZW(i,k/6,tip,.04,0)
      skinIndex.array.set(ids,4*i)
      skinWeight.array.set(mass,4*i)
      if(k>0&&!tip){
        index[offset++]=i-2
        index[offset++]=i
        index[offset++]=i-1
      }
    }
  }
  function pedicle(part,point){
    if(part!=='pedicle')return 0
    const q=tmp.copy(point).applyMatrix4(toFace)
    // Exclude the end caps and the buried side of each stalk.
    return smooth(.066,.093,q.y)*smooth(.119,.101,q.y)*smooth(.014,.042,abs(q.z))
  }
  function coronet(){
    const q=tmp.copy(p).applyMatrix4(toFace)
    const wave=mottling(q,91)
    // Turn the common forehead lay up into the fringe below the burr.
    const up=smooth(.055,.098,q.y)
    lay(dir,p,q,n,0,.26*wave,wave)
    a.set(.12*wave+.46*(random()-.5),1,.16*sign(q.z)+.31*wave)
      .transformDirection(skull)
    dir.lerp(a,up).normalize()
    side.crossVectors(dir,n).normalize()
    c.lerp(tmp.set(.104,.066,.042),.38*up)
    ribbon(1,.011+.011*random()+.003*wave,.00027+.00049*random(),.33+.39*random(),
      0,.36*(random()-.5),.69+.67*random(),0)
  }
  function brisket(part,point,j,i){
    if(part!=='neck'&&part!=='body')return 0
    // At level 2 the first long face runs from the chest to the neck.
    // Weight its centre, not the corner on the chest side of the seam.
    if(point.y>.96||point.x<.28)return 0
    tmp.copy(point).add(b.fromBufferAttribute(position,source[i+1]))
      .add(c.fromBufferAttribute(position,source[i+2])).multiplyScalar(1/3)
    // Follow the centre of the breastbone between the forelegs. Keep a
    // few short wisps behind the deep chest where it meets the belly.
    return smooth(.356,.592,tmp.x)*smooth(.862,.732,tmp.y)*smooth(.119,.041,abs(tmp.z))
  }
  // The underside turns almost horizontal in the alert pose. A tangent
  // to the skin there would comb every lock flat against the chest.
  // Take gravity back through the same four bones as the follicle.
  const inverse=new Matrix4()
  function hang(){
    const e=inverse.elements
    e.fill(0)
    for(let k=0;k<4;k++)if(mass[k]){
      const m=raised[ids[k]].elements
      for(let j=0;j<16;j++)e[j]+=m[j]*mass[k]
    }
    const wave=mottling(p,23),parting=sign(p.z)
    const station=tmp.copy(p).applyMatrix4(inverse).x
    inverse.invert()
    const x=station+.031*wave+.25*abs(p.z)
    const group=floor(x/.047),centre=(group+.5+.26*corner(group,9,13))*.047
    const reach=corner(group,5,7),spread=centre-x
    const chest=smooth(.397,.818,station),loose=random()
    const length=(.02+.078*chest)*(.43+.74*loose+.13*reach+.2*wave)
      *(1-.39*smooth(.053,.108,abs(p.z)))
    const fan=parting*(.089+.117*wave)+.134*(random()-.5)
    dir.set(.26*spread/max(.039,length)-.69+.38*chest+.12*reach+.25*wave,-1,fan).transformDirection(inverse)
    const angle=1.96*(random()-.5)+.46*parting
    side.set(cos(angle),0,sin(angle)).transformDirection(inverse).projectOnPlane(dir).normalize()
    n.lerp(tmp.set(.41,-.09,.81*parting).transformDirection(inverse),.56).normalize()
    c.lerp(tmp.set(.078,.042,.024),.16+.13*wave)
    // Broad, short overlaps hide the roots. Fewer, much finer ends
    // reach the outline, even at the one-triangle level.
    const width=(.02+.061*chest)*(.041+.038*random())*(1-.59*loose)*g.count(1.05,1.27,1.61)
    const gain=.85+.49*random()+.16*reach
    ribbon(split?2:rows,length,width,.035,.317*wave,.196*(random()-.5),gain,
      length*.78*smooth(.66,.814,p.y),0,.031,0,split)
  }
  scatter(locks,mane,lock)
  scatter(curls,brow,curl)
  scatter(lining,inner,comb)
  scatter(groups,fringe,(part,j)=>winter(part,true,j))
  // Original body fractions of the density-weighted area at each level.
  // Keep the precision here as part of the seed for the follicle layout.
  scatter(singles,fine,guard,g.count(.5874624546519248,.5831581677927474,.6038353837299733))
  scatter(fringeTail,part=>part==='tail'?1:0,tail)
  scatter(beard,chin,clump)
  // Keep the new short coat independent of the number of long guides.
  seed=63179
  scatter(muzzle,muzzleEdge,lipHair)
  scatter(faceTufts,facial,brush)
  scatter(crown,pedicle,coronet)
  scatter(hanging,brisket,hang)
  muscleCoat(attrs)
  // Quantise only after interpolation, giving the largest influence
  // the remainder so four normalised weights still sum to exactly one.
  const packed=new Uint16Array(total*4)
  for(let i=0;i<packed.length;i+=4){
    let largest=i,left=65535
    for(let k=i;k<i+4;k++){
      packed[k]=Math.round(65535*skinWeight.array[k])
      left-=packed[k]
      if(packed[k]>packed[largest])largest=k
    }
    packed[largest]+=left
  }
  geo.setAttribute('skinWeight',new BufferAttribute(packed,4,true))
  geo.setIndex(new BufferAttribute(index,1))
}
