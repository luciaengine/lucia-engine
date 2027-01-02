import {smooth,TAU} from './frame.js'
import {vec,blend,mix,bell,section} from './stag-shape.js'
import {neck,legs,LEG,TAIL,WITHERS,THROAT,NAPE,COLLAR,dock} from './stag-skeleton.js'

const {cos,sin,abs,pow,PI,min,max}=Math

// From the croup to the withers. Stations give X, top, sternum or
// abdominal wall, and half breadth at the ribs, all in metres.
const barrel=[
  [-.728,1.008,1.006,.002],[-.717,1.082,.929,.067],[-.682,1.148,.834,.123],
  [-.605,1.204,.758,.173],[-.501,1.237,.721,.193],[-.395,1.24,.729,.19],[-.258,1.218,.753,.164],
  [-.166,1.219,.738,.173],[-.05,1.216,.701,.193],[.083,1.228,.66,.202],[.226,1.272,.638,.195],
  [.293,1.305,.635,.191],[.358,1.317,.636,.187],[.424,1.312,.643,.182],[.477,1.302,.655,.178],
  [.504,1.305,.671,.178]
]

function body(g) {
  const half=g.count(32,16,10),sides=2*half,steps=g.count(14,8,4)
  const rear=g.count(8,3,2),fore=rear+steps+g.count(26,9,5),end=fore+steps+g.count(5,2,1)
  const inside=half-g.count(3,1,1),outside=inside-steps
  const grid=[]
  for(let i=0;i<=end;i++){
    const u=i<rear?2*i/rear:i<rear+steps?2+4*(i-rear)/steps:
      i<fore?6+4*(i-rear-steps)/(fore-rear-steps):
      i<fore+steps?10+4*(i-fore)/steps:14+(i-fore-steps)/(end-fore-steps)
    const [x0,hi,lo,r]=section(barrel,u/(barrel.length-1))
    const row=[]
    for(let j=0;j<sides;j++){
      const side=j<half?1:-1,k=min(j,sides-j)
      const inHole=(i>rear&&i<rear+steps||i>fore&&i<fore+steps)&&k>outside&&k<inside
      if(inHole){row.push(-1);continue}
      const a=j*TAU/sides,h=cos(a),l=abs(sin(a))
      const x=x0-.047*h*smooth(.28,.504,x0)
      const y=mix(lo,hi,.5+.5*h)
      // Block in the croup and shoulder before rounding the leg openings.
      const hip=bell((x+.483)/.145,(y-1.026)/.172)
      const shoulder=bell((x-.446+.61*(y-.948))/.117,(y-.989)/.222)
      const relief=.017*hip+.016*shoulder
      const z=side*(r*pow(l,.89)*(1-.065*h)+relief*l*smooth(.504,.413,x0))
      row.push(g.vertex(vec(x,y,z)))
    }
    if(i){
      const prev=grid[i-1]
      for(let j=0;j<sides;j++){
        const k=(j+1)%sides,l=min(j,sides-1-j)
        if((i>rear&&i<=rear+steps||i>fore&&i<=fore+steps)&&l>=outside&&l<inside)continue
        g.tri(prev[j],prev[k],row[j])
        g.tri(prev[k],row[k],row[j])
      }
    }
    grid.push(row)
  }
  g.cap(grid[0],vec(-.729,1.007,0),0,true)
  for(let i=0;i<4;i++){
    const x=i<2?fore:rear,edge=[]
    // Unroll the opening starting at the front of the upper arm.
    for(let j=0;j<4*steps;j++){
      const t=(j+steps/2)%(4*steps),k=t%steps,side=Math.floor(t/steps)
      const a=x+[steps,steps-k,0,k][side]
      const b=[inside-k,outside,outside+k,inside][side]
      edge.push(grid[a][i%2?b:sides-b])
    }
    limb(g,i,edge)
  }
  return grid[end]
}

// Progressively narrow rings down the forearm, extend over the back of
// the hock, then separate the extensor ridge and the flexor tendons.
// Height, posterior edge, anterior edge, transverse radius.
const foreleg=[
  [.639,.297,.449,.062],[.613,.308,.444,.056],[.562,.333,.434,.043],
  [.482,.36,.431,.031],[.431,.37,.434,.028],[.412,.371,.442,.031],
  [.389,.368,.445,.033],[.37,.376,.441,.031],[.346,.382,.434,.025],
  [.312,.379,.429,.022],[.208,.373,.42,.019],[.169,.37,.421,.021],
  [.143,.363,.425,.026],[.126,.361,.427,.03],[.107,.369,.426,.027],
  [.088,.38,.432,.026],[.064,.392,.451,.028],[.042,.395,.459,.028]
]
const hindleg=[
  [.646,-.578,-.289,.071],[.609,-.567,-.332,.058],[.565,-.566,-.389,.046],
  [.524,-.576,-.433,.04],[.483,-.593,-.48,.033],[.461,-.605,-.499,.035],
  [.439,-.602,-.509,.036],[.414,-.59,-.518,.033],[.385,-.576,-.52,.027],
  [.343,-.569,-.517,.024],[.221,-.553,-.502,.02],[.169,-.547,-.495,.021],
  [.143,-.551,-.489,.027],[.126,-.553,-.486,.03],[.108,-.545,-.487,.027],
  [.088,-.534,-.481,.026],[.064,-.521,-.462,.028],[.042,-.518,-.455,.028]
]
function limb(g,i,edge) {
  g.mark('leg')
  const s=i%2?1:-1,fore=i<2,base=LEG+i*5,z=abs(legs[i][0].z)
  const rows=fore?foreleg:hindleg,flip=s<0
  const n=edge.length,m=n/2,steps=g.count(10,4,2)
  let last=edge
  for(let k=1;k<=steps;k++){
    const t=k/(steps+1),ring=[]
    for(let j=0;j<n;j++){
      const a=TAU*j/n,f=cos(a),b=sin(a)
      const p=vec().fromArray(g.pos,edge[j]*3)
      const lo=fore?.299:-.551,hi=fore?.435:-.276
      const endX=mix(lo,hi,.5+.5*f)
      const bulge=sin(t*PI)
      const x=mix(p.x,endX,t)+bulge*(fore?-.014+.014*f:.008+.028*f)
      const y=mix(p.y,rows[0][0],t)
      const out=mix(s*p.z,z+rows[0][3]*b,t)
      const width=fore?.023:.03
      const muscle=fore?.005*bell((f-.28)/.49,(t-.46)/.34):
        .009*bell((f-.45)/.42,(t-.44)/.41)-.014*bell((f+.12-.43*t)/.19,(t-.46)/.44)
      const zz=out+bulge*(width*b+.007+.009*f*b+muscle*b)
      ring.push(g.vertex(vec(x,y,s*zz)))
    }
    g.bridge(last,ring,flip)
    last=ring
  }
  const rings=g.count(29,19,12)
  for(let k=0;k<=rings;k++){
    const [y,lo,hi,r]=section(rows,k/rings),ring=[]
    const joint=smooth(fore?.435:.502,fore?.349:.397,y),ankle=smooth(.165,.092,y)
    const bone=y>.2?blend(base+1,base+2,joint):y>.085?blend(base+2,base+3,ankle):blend(base+3,base+4,smooth(.087,.043,y))
    for(let j=0;j<m;j++){
      const a=TAU*j/m,f=cos(a),b=sin(a)
      const tendon=smooth(.39,.331,y)*smooth(.127,.177,y)
      const groove=.29*bell((f+.445)/.205,0)
      // The calcaneal cord pinches in above the heel, clear of the
      // broad plane of the shin. The hock itself remains a blunt point.
      const heel=fore?0:smooth(.429,.478,y)*smooth(.645,.55,y)
      const split=.41*bell((f+.494)/.268,0)-.138*bell((f+.881)/.104,0)
      const x=mix(lo,hi,(f+1)*.5)-.011*heel*smooth(-.29,-1,f)
      const zz=z+r*b*(1+tendon*(.077*f-groove)-heel*split)
      // Distance around the two sides from the lateral midline. Using
      // X alone stretches fibres over the front and back of the hock.
      g.cannon[g.pos.length/3]=(Math.acos(f)-PI/2)*(.54*r+.23*(hi-lo))
      ring.push(g.vertex(vec(x,y,s*zz),bone))
    }
    g.bridge(last,ring,flip)
    last=ring
  }
  g.cap(last,legs[i][4],base+4,flip)
  hoof(g,i)
}

function hoof(g,i) {
  g.mark('hoof')
  const p=legs[i][4],base=LEG+i*5,rows=g.count(5,3,2),sides=g.count(14,10,7)
  const shape=[[.061,-.012,.024,.011,.011],[.052,-.007,.03,.014,.013],[.03,-.002,.038,.016,.016],
    [.008,.002,.044,.017,.017],[0,.002,.044,.016,.017]]
  for(const s of [-1,1]){
    let last
    for(let k=0;k<=rows;k++){
      const [y,x,r,w,z]=section(shape,k/rows),ring=[]
      for(let j=0;j<sides;j++){
        const a=TAU*j/sides,f=cos(a),b=sin(a)
        const xx=x+r*f,zz=z+w*b*(1-.26*f)+.0035*f
        ring.push(g.vertex(vec(p.x+xx,y,p.z+s*zz),base+4))
      }
      if(last)g.bridge(last,ring,s<0)
      if(!k||k===rows)g.cap(ring,vec(p.x+x,y,p.z+s*z),base+4,(s<0)===!!k)
      last=ring
    }
    const a=legs[i][3]
    g.tube([[a.x-.019,.125,p.z+.017*s,.011],[a.x-.035,.106,p.z+.019*s,.009],
      [a.x-.04,.091,p.z+.021*s,.001]],g.count(4,2,1),g.count(7,5,4),base+3)
  }
}

// Surface of the neck at a station and an angle from the crest. The
// fringe of the cheek lies on the same formula and the same bones.
export function neckAt(u,a) {
  const t=u/9,[x0,y0,x1,y1,r]=section(neck,t)
  const h=cos(a),b=sin(a),f=(1-h)*.5
  // The splenius crests behind the poll. The strap from the ear
  // to the sternum crosses the cheek of the neck above the jugular.
  const raised=sin(PI*t),throat=raised*smooth(-.51,-1,h)
  const x=mix(x0,x1,f)+.016*throat,y=mix(y0,y1,f)-.016*throat
  const strap=h-.29*t+.41
  const muscle=(.018*bell((h-.51)/.34,(t-.51)/.45)
    +.017*bell(strap/.23,(t-.46)/.51)-.013*bell((strap+.28)/.183,(t-.41)/.48)
    +.012*bell((h+.78)/.19,(t-.34)/.44))*raised
  return vec(x,y,Math.sign(b)*(r*pow(abs(b),.89)*(1-.065*h)+abs(b)*muscle))
}
export const neckEdge=h=>h>0?smooth(.61,.97,h):smooth(-.352,-.988,h)

// The attachment over the spine takes less of the scapula's downward
// slide than the outer shoulder when the animal reaches for the water.
function witherWeight(x,y,z) {
  const support=smooth(.358,.438,x)*smooth(.486,.448,x)*smooth(.145,.038,abs(z))
  return smooth(1.05,1.278,y)*(1-.32*support)
}

function throat(g,start) {
  g.mark('neck')
  const n=start.length,steps=g.count(26,12,6)
  let last=start
  for(let i=1;i<=steps;i++){
    const u=COLLAR*i/steps,index=min(COLLAR-1,Math.floor(u)),ring=[]
    for(let j=0;j<n;j++){
      const a=TAU*j/n,h=cos(a),p=neckAt(u,a)
      const w=u-index,edge=h>0?NAPE:THROAT,contour=neckEdge(h)
      const wither=witherWeight(p.x,p.y,p.z)
      const bind=index?
        [index+1,(1-w)*(1-contour),index+2,w*(1-contour),edge+index-1,(1-w)*contour,edge+index,w*contour]:
        [0,(1-w)*(1-wither),WITHERS,(1-w)*wither,2,w*(1-contour),edge,w*contour]
      ring.push(g.vertex(p,bind))
    }
    g.bridge(last,ring)
    last=ring
  }
  // The head continues from this loop with the skin of the cheek.
  g.collar=last
}

function tail(g) {
  g.mark('tail')
  // The dock sits in the sacral groove. The short tail fans over it
  // and folds back in against the rump at the end.
  const track=[[.031,-.003,.022,.024],[-.007,.003,.033,.041],[-.037,-.009,.034,.05],
    [-.058,-.031,.031,.048],[-.069,-.064,.025,.044],[-.076,-.096,.019,.036],
    [-.078,-.131,.013,.028],[-.073,-.147,.008,.017],[-.069,-.154,.003,.006]]
  const steps=g.count(18,10,5),sides=g.count(20,12,8)
  let last
  for(let k=0;k<=steps;k++){
    const u=k/steps,offset=.006*u*u
    const [x,y,a,b]=section(track,u),ring=[]
    const bind=blend(TAIL,TAIL+1,smooth(.2,.8,k/steps))
    for(let j=0;j<sides;j++){
      const f=TAU*j/sides,fold=.11*cos(3*f+1.6*u)*sin(PI*u)
      ring.push(g.vertex(vec(x+a*(1+fold)*cos(f),y-.018*cos(f)*(1-u),
        b*sin(f)*(1+.12*cos(f))+offset).add(dock),bind))
    }
    if(last)g.bridge(last,ring)
    if(!k||k===steps)g.cap(ring,vec(x,y,offset).add(dock),bind,!k)
    last=ring
  }
}
// Round the rectangular saddle patches into the surrounding skin. The
// cannon, foot, neck profile and all secondary pieces are left alone.
function relax(g) {
  const {pos,indices}=g,buffer=new Float64Array(pos.length),count=new Uint16Array(pos.length/3)
  const iterations=g.count(8,4,2)
  for(let k=0;k<iterations;k++){
    buffer.fill(0)
    count.fill(0)
    for(let i=0;i<indices.length;i+=3)for(let j=0;j<3;j++){
      const a=indices[i+j],b=indices[i+(j+1)%3]
      count[a]++
      for(let d=0;d<3;d++)buffer[3*a+d]+=pos[3*b+d]
    }
    for(let i=0;i<count.length;i++){
      const x=pos[3*i],y=pos[3*i+1]
      const t=.59*smooth(.514,.658,y)*smooth(.117,.228,abs(x))*smooth(1.11,.96,y)
        +.47*smooth(.27,.415,x)*smooth(.67,.54,x)*smooth(1.053,1.21,y)
      if(t>0)for(let d=0;d<3;d++)pos[3*i+d]=mix(pos[3*i+d],buffer[3*i+d]/count[i],t)
    }
  }
}
// Restore the surface landmarks after smoothing the sockets. The spine
// of the scapula leads into the point of the shoulder. The hamstrings
// extend down and back from the hip, behind the line of the quadriceps.
function anatomy(pos,i) {
  const x=pos[i],y=pos[i+1],z=pos[i+2],l=abs(z)
  const lateral=smooth(.038,.142,l)
  const blade=x-.453+.624*(y-.944)
  const triceps=x-.337+.17*(y-.82)
  const upper=x-.431-.51*(y-.894)
  const elbow=bell((x-.297)/.054,(y-.7)/.051)
  const shoulder=.028*bell(blade/.049,(y-1.108)/.137)
    -.012*bell((blade-.076)/.038,(y-1.119)/.117)
    -.008*bell((blade+.061)/.04,(y-1.084)/.1)
    +.014*bell((blade+.109)/.072,(y-1.026)/.122)
    -.014*bell((x-.206+.243*(y-.94))/.058,(y-.982)/.196)
    +.028*bell(triceps/.077,(y-.877)/.133)
    -.008*bell((triceps+.084)/.042,(y-.812)/.116)
    -.009*bell((upper+.034)/.027,(y-.882)/.079)
    +.019*bell(upper/.045,(y-.881)/.129)
    +.022*bell((x-.441)/.067,(y-.967)/.057)+.026*elbow

  const thigh=x+.407+.32*(y-.865)
  const stifle=bell((x+.297)/.082,(y-.735)/.072)
  const haunch=.026*bell((thigh-.057)/.069,(y-.914)/.177)
    -.018*bell((thigh+.035)/.041,(y-.839)/.172)
    +.029*bell((thigh+.128)/.08,(y-.844)/.177)
    -.011*bell((x+.591-.18*(y-.899))/.036,(y-.86)/.116)
    +.019*bell((x+.414)/.067,(y-1.141)/.068)
    -.012*bell((x+.368)/.091,(y-1.058)/.046)+.017*stifle
  const flank=x+.229+.47*(y-.984)
  const hollow=-.024*bell(flank/.078,(y-1.008)/.127)+.012*bell((flank+.09)/.055,(y-.919)/.122)
  const rib=x+.175-.254*(y-.879)-1.21*(y-.879)**2
  const ribs=.007*bell(rib/.047,(y-.951)/.148)+.0027*bell((rib-.115)/.131,(y-.971)/.129)*cos(83*rib)
  const crest=bell((x-.309)/.152,(y-1.284)/.08)*smooth(.015,.083,l)
  pos[i+2]+=Math.sign(z)*lateral*(shoulder*smooth(.578,.405,x)+haunch+hollow+ribs-.012*crest)
  const rear=smooth(-.486,-.703,x)
  const cleft=.031*bell(l/.044,(y-.966)/.171)+.031*bell(l/.034,(y-.826)/.095)
  const seat=.036*bell((l-.094)/.058,(y-1.024)/.157)
    +.032*bell((l-.114)/.05,(y-.839)/.126)
    -.012*bell((l-.131+.214*(y-.948))/.038,(y-.953)/.092)
  pos[i]+=(.013*stifle-.011*elbow)*lateral+rear*(cleft-seat)
  pos[i+1]+=.011*bell((x+.419)/.084,(l-.101)/.044)*smooth(1.088,1.2,y)-.014*crest
    +rear*(.012*bell((l-.078)/.051,(y-1.146)/.071)-.018*bell((l-.099)/.068,(y-.814)/.088))
  const inner=bell((x+.526)/.189,(y-.697)/.143)
  pos[i+2]-=z*.239*inner*smooth(.112,.034,l)
  pos[i+1]+=.026*inner*bell(l/.04,0)
}

// The inner arm meets the sternum almost tangentially. Blending by
// loop number there would move adjacent points by several centimetres
// during a long step. Fit a single weight field over the relaxed skin.
function bindTrunk(g) {
  const {pos,regions}=g
  for(let j=0;j<regions.length;j++){
    const {name,start}=regions[j]
    // Let the shoulder run under the mantle. A sudden end to this
    // muscle at the last rib-cage ring catches a hard strip of light.
    if(name==='neck'){
      for(let i=start;i<pos.length/3;i++)if(pos[3*i]<.58)anatomy(pos,i*3)
      continue
    }
    if(name!=='body'&&name!=='leg')continue
    for(let i=start;i<regions[j+1].start;i++){
      if(pos[3*i+1]<.506)continue
      anatomy(pos,3*i)
      const x=pos[3*i],y=pos[3*i+1],z=pos[3*i+2]
      const front=x>0,leg=LEG+5*((front?0:2)+(z>0?1:0))
      const muscle=front?bell((x-.398+.22*(y-.88))/.173,(y-.88)/.259)
        :bell((x+.439-.09*(y-.89))/.216,(y-.913)/.302)
      const shift=.503*muscle*smooth(.012,.148,abs(z))*smooth(.133,.306,abs(x))
        *(front?smooth(.58,.417,x):1)
      const muscleEnd=front?smooth(.665+.024*smooth(.036,.14,abs(z)),.506,y):smooth(.871,.506,y)
      // Pick up the inside of the thigh gradually below the groin.
      // A hard change of slope at the stifle folds it on a high step.
      const inner=abs(z)+(front?max(0,.65-y):max(0,.79-y)**2/.284)
      const amount=mix(shift,1,muscleEnd*smooth(.148,.285,abs(x))*smooth(0,.094,inner))
      const joint=smooth(front?.791:.831,.542,y)
      const breathe=.85*bell((x-.085)/.26,(y-.92)/.29)*smooth(.56,.73,y)
      const wither=smooth(.278,.47,x)*witherWeight(x,y,z)
      const still=(1-amount)*(1-breathe)
      g.bind(i,[0,still*(1-wither),1,breathe*(1-amount),leg,amount*(1-joint),
        wither?WITHERS:leg+1,wither?still*wither:amount*joint])
    }
  }
}
// The back continues into the mass of the neck above the shoulder.
// Fill the narrow hollow left by the two meeting sections. The lift
// starts ahead of the highest part of the withers and falls away on
// either side of the spine, well above the moving shoulder.
function mantle(x,y,z,level) {
  if(x<=.345||x>=.555||y<=1.154||abs(z)>=.142)return 0
  const along=smooth(.358,.446,x)*smooth(.555,.449,x)
  // The coarser rings lose a little more height during relaxation.
  const broad=.0022*level*smooth(.345,.395,x)*smooth(.515,.411,x)
  return (.0143*along+broad)*smooth(.142,.026,abs(z))*smooth(1.154,1.254,y)
}

export function settleCoat(g,geo) {
  const {position,normal}=geo.attributes,n=vec(),step=.0001
  for(let i=0;i<position.count;i++){
    const x=position.getX(i),y=position.getY(i),z=position.getZ(i)
    const lift=mantle(x,y,z,g.level)
    if(!lift)continue
    if(i>=g.pos.length/3)position.setY(i,y+lift)
    // Transport the follicle normal through the same local shear.
    const dx=mantle(x+step,y,z,g.level)-mantle(x-step,y,z,g.level)
    const dy=mantle(x,y+step,z,g.level)-mantle(x,y-step,z,g.level)
    const dz=mantle(x,y,z+step,g.level)-mantle(x,y,z-step,g.level)
    n.fromBufferAttribute(normal,i)
    n.y/=1+dy/(2*step)
    n.x-=n.y*dx/(2*step)
    n.z-=n.y*dz/(2*step)
    n.normalize()
    normal.setXYZ(i,n.x,n.y,n.z)
  }
  for(const [index] of g.guide)position.array[index]=g.pos[index]
  geo.computeBoundingSphere()
}

export function buildBody(g) {
  throat(g,body(g))
  relax(g)
  bindTrunk(g)
  tail(g)
  // Keep the unshaped chart for the stratified hair sampler. Moving a
  // vertex in that chart would reseed the whole back, face and legs.
  for(let i=0;i<g.pos.length;i+=3){
    const y=g.pos[i+1],lift=mantle(g.pos[i],y,g.pos[i+2],g.level)
    if(lift){
      g.guide.push([i+1,y])
      g.pos[i+1]+=lift
    }
  }
}
