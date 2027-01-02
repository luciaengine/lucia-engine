import {smooth,TAU} from './frame.js'
import {vec,section} from './stag-shape.js'
import {face,HEAD} from './stag-skeleton.js'

const {sin,cos,abs,min,max,round,floor,atan2}=Math
const stations=[1,3,6,9,11]

// Six points per side. The beam itself is the back of the cup. Its
// other two points turn forward and medially in different planes.
export function rack(s) {
  const root=face(.056,.118,.053*s)
  const beam=[[0,-.021,0,.031],[-.009,.036,.012,.03],[-.024,.098,.044,.026],
    [-.064,.154,.097,.025],[-.127,.203,.151,.023],[-.195,.25,.209,.022],
    [-.263,.313,.264,.024],[-.302,.376,.303,.021],[-.324,.439,.323,.019],
    [-.352,.503,.334,.021],[-.375,.557,.324,.022],[-.402,.604,.319,.021],
    [-.446,.634,.33,.017],[-.491,.679,.346,.012],[-.515,.731,.331,.007],
    [-.508+.017*s,.78-.01*s,.298,.0015]]
  const points=[
    [[.045,.032,.019,.022],[.111,.036,.019,.018],[.178,.062,.013,.012],
      [.215,.104,0,.007],[.233+.014*s,.163-.014*s,-.013,.0013]],
    [[-.024,.166,.11,.016],[.012,.192,.117,.012],[.035,.231,.108,.007],
      [.052-.008*s,.271+.021*s,.082,.0016]],
    [[-.189,.321,.279,.019],[-.109,.348,.266,.014],[-.051,.394,.239,.01],
      [-.027,.442,.206,.006],[-.024+.012*s,.493-.022*s,.18,.0013]],
    [[-.302,.542,.352,.017],[-.251,.594,.36,.013],[-.222,.659,.342,.008],
      [-.215-.009*s,.724+.016*s,.284,.0015]],
    [[-.402,.634,.269,.015],[-.391,.669,.218,.011],[-.363,.711,.189,.006],
      [-.322+.017*s,.745,.184+.013*s,.0015]]
  ]
  for(let i=0;i<points.length;i++)points[i].unshift(beam[stations[i]])
  return [beam,...points].map(line=>line.map(([x,y,z,r])=>[
    root.x+x*(s<0?.958:1)+.018*s*y,root.y+y*(s<0?.961:1),root.z+s*z*(s<0?1.054:1),r
  ]))
}

function frames(track,steps,start=0,first=vec(0,0,1)) {
  const u=first.clone()
  return Array.from({length:steps+1},(_,i)=>{
    const t=start+(1-start)*i/steps,row=section(track,t)
    const axis=vec().fromArray(section(track,t+.002)).sub(vec().fromArray(section(track,t-.002))).normalize()
    u.projectOnPlane(axis).normalize()
    return {p:vec().fromArray(row),u:u.clone(),v:vec().crossVectors(axis,u),axis,r:row[3],t}
  })
}

// The major axis travels around the beam. Flutes split and rejoin as
// they run along it. Smooth the last few centimetres of worn bone.
function bonePoint(g,f,a,s,main,web=0,origin=0) {
  const {p,u,v,t,r}=f
  const raw=smooth(main?.949:.863,.434,t)
  const twist=2.84*t+.41*sin(9*t+s)
  const groove=cos((main?7:5)*a+twist+.79*sin(3*a+4*t)+.21*cos(24*t-a))
  const relief=.056*sin(4*a+5*t+s)-.125*max(0,groove)**3+.027*sin(13*a-8*t)
  const oval=(main?.132:.071)*cos(2*(a-twist))
  const radius=r*(1+raw*(oval+relief))
  const q=p.clone().addScaledVector(u,radius*cos(a)*(1+.257*web))
    .addScaledVector(v,radius*sin(a)*(1-.24*web))
  g.antler[g.pos.length/3]=[t,a,r,raw*relief,origin,web]
  return g.vertex(q,HEAD)
}

// Cut five windows in the actual beam. Walk their perimeters in winding
// order so the web shares its vertices with both beam and tine.
function windows(beam,paths,n,step) {
  return stations.map((k,i)=>{
    const row=k*step,{p,u,v}=beam[row]
    const axis=vec().fromArray(paths[i+1][1]).sub(p)
    const j=round(n*atan2(axis.dot(v),axis.dot(u))/TAU)
    const h=step>2?2:1,w=max(1,round(n*(i<3?.149:.126)))
    const lo=row-h,hi=row+h,left=(j-w+n)%n
    return {lo,hi,left,width:2*w}
  })
}

function edge(window,grid,n) {
  const {lo,hi,left,width}=window,loop=[]
  for(let j=0;j<width;j++)loop.push(grid[lo][(left+j)%n])
  for(let k=lo;k<hi;k++)loop.push(grid[k][(left+width)%n])
  for(let j=width;j>0;j--)loop.push(grid[hi][(left+j)%n])
  for(let k=hi;k>lo;k--)loop.push(grid[k][left])
  // Begin the loop on the beam side towards the crown.
  const shift=width+hi-lo+width/2
  return loop.slice(shift).concat(loop.slice(0,shift))
}

function tine(g,track,s,loop,root) {
  const reach=vec().fromArray(track[1]).distanceTo(root.p)*(track.length-1)
  const start=min(.399,root.r*g.count(2.77,3.7,4.7)/reach)
  const path=frames(track,g.count(15,8,3),start,root.axis)
  const n=g.count(14,8,6),a=vec(),b=vec()
  // Round the corners of the rectangular cut before lofting the web.
  const cut=loop.map(i=>vec().fromArray(g.pos,i*3))
  for(let i=0;i<loop.length;i++){
    const m=cut.length
    a.lerpVectors(cut[(i+m-1)%m],cut[(i+1)%m],.5)
    a.lerp(cut[i],g.level===2?.7:.44).toArray(g.pos,loop[i]*3)
  }
  let prev=loop
  for(let j=0;j<path.length;j++){
    const f=path[j],ring=[]
    const webbing=smooth(start+.179,start,f.t)*(.96-.58*abs(f.axis.dot(root.axis)))
    for(let i=0;i<n;i++)ring.push(bonePoint(g,f,TAU*i/n,s,false,webbing,root.t))
    if(!j){
      const web=[]
      for(let k=0;k<loop.length;k++){
        const t=k*n/loop.length,m=floor(t)
        const q=vec().fromArray(g.pos,3*loop[k])
        a.fromArray(g.pos,3*ring[m]).lerp(b.fromArray(g.pos,3*ring[(m+1)%n]),t-m)
        // Flare the shared lip towards the branch. Short triangles on
        // its underside would otherwise turn inside the beam normals.
        q.lerp(a,.165).toArray(g.pos,3*loop[k])
        if(g.level)continue
        q.lerp(a,.437)
        // Pull the flanks tight while leaving a thin buttress under
        // the branch in the plane of the parent beam.
        q.addScaledVector(f.v,-.116*a.sub(root.p).dot(f.v))
        g.antler[g.pos.length/3]=[.5*start,TAU*k/loop.length,f.r,0,root.t,1]
        web.push(g.vertex(q,HEAD))
      }
      if(web.length){
        g.bridge(loop,web)
        prev=web
      }
    }
    g.bridge(prev,ring)
    prev=ring
  }
  g.antler[g.pos.length/3]=[1,0,0,0,root.t]
  g.cap(prev,path.at(-1).p,HEAD,false)
}

function pearl(g,anchor,f,noise,base=false) {
  const p=vec().fromArray(g.pos,3*anchor)
  const axis=p.clone().sub(f.p).normalize(),u=f.axis.clone().projectOnPlane(axis).normalize()
  const v=vec().crossVectors(axis,u),size=base?.0032+.0029*noise:.0014+.0027*noise
  const rounded=base&&!g.level
  const foot=rounded?.0018:base?.0038:.00164,stretch=base?1.32:1.75
  p.addScaledVector(u,(base?.0021:.0034)*sin(noise*316)).addScaledVector(v,.0011*cos(noise*87))
  const ring=[],top=[],n=rounded?8:5
  for(let i=0;i<n;i++){
    const a=TAU*i/n,d=size*(1+(rounded?.064:.217)*sin(3*a+noise*91))
    ring.push(g.vertex(p.clone().addScaledVector(axis,-foot).addScaledVector(u,d*cos(a)*stretch)
      .addScaledVector(v,d*sin(a)),HEAD))
    if(rounded||!g.level&&noise>.63)top.push(g.vertex(p.clone().addScaledVector(axis,d*(rounded?.27:.35))
      .addScaledVector(u,d*(.63*stretch*cos(a)+.14)).addScaledVector(v,.64*d*sin(a)),HEAD))
  }
  if(top.length)g.bridge(ring,top)
  g.cap(top.length?top:ring,p.addScaledVector(axis,size*(rounded?.46:.44+.27*noise)).addScaledVector(u,size*.291),HEAD,false)
  g.pearls.push([anchor,ring[0],g.pos.length/3-1])
}

export function antlers(g,s) {
  const root=face(.056,.118,.053*s)
  g.mark('pedicle')
  g.tube([[...face(.059,.024,.033*s).toArray(),.043],[...face(.059,.055,.04*s).toArray(),.042],
    [...face(.058,.083,.047*s).toArray(),.034],[...root.toArray(),.031]],g.count(9,5,3),g.count(18,12,7),HEAD,
    (_,t)=>g.margins.push([g.pos.length/3,smooth(1,.8,t),.048]))
  g.mark('burr')
  // Spend the fine grid around the silhouette rather than on a boss
  // at every sample. Use two staggered rows of rounded bosses.
  const sides=g.count(56,18,8)
  const coronet=[],axis=vec(-.15,1,.34*s).normalize()
  g.tube([[-.012,.031],[-.005,.041],[.005,.043],[.011,.036],[.022,.03]].map(([h,r])=>
    [root.x-.15*h,root.y+h,root.z+.34*h*s,r]),g.count(9,5,2),sides,HEAD,(p,t,a,row)=>{
      const f=g.level?1+.101*sin(13*a+t*3+s)+.061*sin(7*a-4*t)+.039*sin(19*a+.83*sin(4*a))
        :1+.026*sin(10*a+t*3+s)+.041*sin(6*a-3*t)
      const center=vec().fromArray(row)
      const radius=g.level?row[3]:.0305+.0125*sin(Math.PI*t)**1.08
      p.sub(center).multiplyScalar(f*radius/row[3]).add(center)
      p.y+=.0031*sin(a*5+s+.3*t)+(g.level?.0018:.00075)*sin(a*12)
      // Take anchors from the actual uneven rim. Alternate the height
      // so the burr reads as a cluster of bosses at the pedicle.
      if(g.level<2&&t>.36&&t<.64&&(g.level||round(a*sides/TAU)%3===0)){
        const noise=.5+.5*sin(a*17+s+2.36*sin(7*a))
        if((t<.5)===(sin(13*a+s)>.11))coronet.push([g.pos.length/3,{p:vec().fromArray(row),axis},noise])
      }
    })
  const paths=rack(s),pearls=[],grid=[]
  const n=g.count(28,12,5),step=g.count(5,2,2)
  const beam=frames(paths[0],step*(paths[0].length-1)),holes=windows(beam,paths,n,step)
  g.mark('beam')
  for(let i=0;i<beam.length;i++){
    const f=beam[i],row=[]
    for(let j=0;j<n;j++){
      const gap=holes.some(h=>i>h.lo&&i<h.hi&&(j-h.left+n)%n>0&&(j-h.left+n)%n<h.width)
      if(gap){row.push(-1);continue}
      const a=TAU*j/n,id=bonePoint(g,f,a,s,true)
      row.push(id)
      if(g.level===2||f.t<.033||f.t>.565||
        holes.some(h=>i>=h.lo&&i<=h.hi&&(j-h.left+n)%n<=h.width))continue
      const value=sin(349.19*i+17.26*j+3.32*s)*4123.841,noise=value-floor(value)
      const band=.81+.32*sin(4*a+13*f.t)+.2*sin(12*a-29*f.t)
      if(noise<band*(g.level?.45:.288)*smooth(.565,.089,f.t))
        pearls.push([id,f,abs(sin(value*81.2))])
    }
    if(i)for(let j=0;j<n;j++){
      if(holes.some(h=>i>h.lo&&i<=h.hi&&(j-h.left+n)%n<h.width))continue
      const prev=grid[i-1],k=(j+1)%n
      g.tri(prev[j],prev[k],row[j])
      g.tri(prev[k],row[k],row[j])
    }
    if(!i||i===beam.length-1){
      g.antler[g.pos.length/3]=[f.t,0,0,0]
      g.cap(row,f.p,HEAD,!i)
    }
    grid.push(row)
  }
  g.mark('tine')
  for(let i=0;i<holes.length;i++)tine(g,paths[i+1],s,edge(holes[i],grid,n),beam[step*stations[i]])
  g.mark('pearl')
  for(const [id,f,noise] of pearls)pearl(g,id,f,noise)
  for(const [id,f,noise] of coronet)pearl(g,id,f,noise,true)
}
