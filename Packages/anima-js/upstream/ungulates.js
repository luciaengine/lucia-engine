import {Matrix4,Vector2,Vector3} from 'three'
import {clamp,followPath,makeFrame,makeSurface,mod,offset,orient,smooth,TAU} from './frame.js'
import {greater,solver} from './joints.js'
import {makeRepose} from './stock-repose.js'
import {gallopLength,hoofMeasures,trotLength} from './wildlife-gaits.js'
import {horseJump,horseTrot,horseCanter,horseGallop} from './equine-strides.js'
import {bisonGallop} from './bison-strides.js'
import {cattleJump,cattleRun,calfRun,kidBound,camelRun,camelJump,pigRun,pigJump,cattleTrot,goatTrot,pigTrot,sheepTrot} from './stock-strides.js'
import {readTrack} from './stride-tracks.js'
import {pastureWalk,readPasture,PASTURE_BODY as back,PASTURE_LIMB as leg} from './pasture-tracks.js'
import {fallowTrot,stotProfile,deerJump,roeGather,kidReach,lambJump,caprineRun,ovineRun,fallowWalk,roeBack,roeFore,roeHind,trotRoll,horseBack,horseFore,horseHind,horseStepF,horseStepH,cattleCannon,cattleStepF,cattleStepH} from './hoof-tracks.js'
import {hoofBreed,nursingPitch} from './hoof-breeds.js'
import {boarMotion,grazingMotion,horseBite,horseRoll,jawMotion,milkMotion,pigRoll,rootMotion,stagCall} from './stock-actions.js'

// The only time we need the support hull is when a horse rolls or a
// pig wallows. Derive and cache it once from the CPU-side skin data. No
// additional per-animal payload or work for a walking herd.
const bathHulls=new WeakMap()
function bathHull(model){
  const g=model.parts?.[0]?.geo??model.geometry
  if(!g)return null
  if(bathHulls.has(g))return bathHulls.get(g)
  const {position:p,skinIndex:_id,skinWeight:_w,_bones,_blend}=g.attributes
  const id=_id??_bones,w=_w??_blend
  if(!id||!w)return null
  const directions=[[0,1,0],[0,-1,0],[0,0,1],[0,0,-1],
    [0,1,1],[0,1,-1],[0,-1,1],[0,-1,-1],
    [1,1,0],[-1,1,0],[1,-1,0],[-1,-1,0],[1,0,1],[1,0,-1],[-1,0,1],[-1,0,-1]]
  const groups=[]
  // A roll passes through all lateral normals. Resolve in-between
  // silhouettes as well as the axes, especially on a broad pig.
  for(let j=1;j<24;j++)if(j%3)directions.push([0,cos(j*TAU/24),sin(j*TAU/24)])
  for(let i=0;i<p.count;i++){
    let largest=0
    for(let j=1;j<4;j++)if(w.array[4*i+j]>w.array[4*i+largest])largest=j
    const bone=id.array[4*i+largest]
    // A soft socket rotates away from the adjacent rigid crest. Keep
    // both contours, even when they share the same dominant joint.
    const blend=bone===2||bone===3||bone===11
    const weight=w.array[4*i+largest],total=w.array[i*4]+w.array[i*4+1]+w.array[i*4+2]+w.array[i*4+3]
    const slot=bone*6+(blend?Math.floor(5*weight/(total||1)):0)
    const scores=groups[slot]??=directions.map(()=>({score:-Infinity,index:0,bone}))
    const x=p.getX(i),y=p.getY(i),z=p.getZ(i)
    for(let j=0;j<directions.length;j++){
      const d=directions[j],score=d[0]*x+d[1]*y+d[2]*z
      if(score>scores[j].score){scores[j].score=score;scores[j].index=i}
    }
  }
  const sources=new Map(groups.flatMap(rows=>rows.map(r=>[r.index,r.bone])))
  const hull=[...sources].map(([i,bone])=>{
    const ids=id.array.subarray(i*4,i*4+4),weights=w.array.subarray(i*4,i*4+4)
    const sum=weights[0]+weights[1]+weights[2]+weights[3]
    return {at:new Vector3().fromBufferAttribute(p,i),bone,ids,weights,inverse:sum?1/sum:0}
  })
  bathHulls.set(g,hull)
  return hull
}

const {sin,cos,hypot,sqrt,min,max,abs,atan2,PI}=Math
const v=p=>new Vector3().fromArray(p)
const pulse=(a,b,t)=>sin(PI*clamp((t-a)/(b-a)))**2
const mix=(a,b,t)=>a+(b-a)*t
const CYCLE=4,LAUNCH=.97
export const hoofActions=Object.freeze(['walk','trot','gallop','jump','graze','alert','idle','rest'])
const ridingActions=Object.freeze(['walk','trot','canter','gallop','jump','graze','alert','idle','rest','roll','rise'])
const rootActions=Object.freeze([...hoofActions.map(a=>a==='graze'?'root':a),'rise'])
const wallowActions=Object.freeze([...rootActions,'wallow'])
const ruminantActions=Object.freeze([...hoofActions,'ruminate','rise'])
const deerActions=Object.freeze([...hoofActions,'rise'])
const stagActions=Object.freeze([...deerActions,'roar'])
const fallowActions=Object.freeze([...deerActions,'pronk'])
const ridingKeys=new Set(['horse','grey-horse','draft-horse','pony','foal','donkey','haflinger','friesian','mule','donkey-foal','pony-foal'])
const pigKeys=new Set(['pig','saddleback-pig','piglet','mangalica','vietnamese-pig','miniature-pig'])
const deerKeys=new Set(['red-hind','red-deer-calf','roe-deer','roe-doe','roe-fawn','sika-deer','eurasian-elk','reindeer'])
const chewingKeys=new Set(['cow','simmental-cow','highland-cow','bull','calf','water-buffalo','sheep','ram','lamb','goat','billy-goat','goat-kid','alpaca','llama',
  'brown-swiss','angus','galloway','limousin','jersey','simmental-calf','highland-calf','buffalo-calf','heath-sheep','merino','blackhead-sheep','shorn-sheep','pygmy-goat','boer-goat','alpine-goat','alpaca-cria','llama-cria'])
export function hoofGaits(key) {
  if(ridingKeys.has(key))return ridingActions
  if(pigKeys.has(key))return wallowActions
  if(chewingKeys.has(key))return ruminantActions
  return ['wild-boar','wild-sow','boar-piglet'].includes(key)?rootActions:
    key==='red-deer'?stagActions:key==='fallow-deer'||key==='fallow-doe'?fallowActions:deerKeys.has(key)?deerActions:hoofActions
}

// Support order for the four hooves (left fore, right fore, left hind,
// right hind). A positive interval with no supporting limbs is ballistic.
const walk=[.237,.737,0,.5],trot=[.5,0,0,.5]
const pigWalk=[.164,.664,0,.5]
const cattleWalk=[.272,.772,0,.5]
const criaWalk=[.138,.638,0,.5]
const alpacaFast=[.127,.627,0,.5],llamaFast=[.084,.584,0,.5]
const warmbloodWalk=[.251,.751,0,.5],foalWalk=[.285,.785,0,.5],fawnWalk=[.263,.763,0,.5]
const gallop=[.238,.389,0,.159],lope=[.204,.417,0,.204],pronk=[.018,.018,0,0]
// The paired pushes of a running deer leave two short suspensions.
const deerRun=[.451,.584,0,.089]
function track(curve,t,index) {
  const x=clamp(t)*12,i=min(11,Math.floor(x)),f=x-i
  const a=curve[max(0,i-1)][index],b=curve[i][index],c=curve[i+1][index],d=curve[min(12,i+2)][index]
  return b+.5*f*(c-a+f*(2*a-5*b+4*c-d+f*(3*(b-c)+d-a)))
}
const pivot=[0,.5,.75,.25],TURN_START=2.147,TURN_END=3.981
const jumpDuration=(h,amount)=>sqrt(8*h*amount/9.81)
function ramp(t,flight,lead,brake) {
  const span=flight+(lead+brake)*.5
  return t<0?max(0,t+lead)**2/(2*lead*span):t<flight?(t+.5*lead)/span:
    1-max(0,brake+flight-t)**2/(2*brake*span)
}

export function makeUngulate({model,ground=makeSurface(),path,activity='walk',phase=0}={}) {
  const {key,anchors:m,foot}=model
  const {height:H,period:walkTime,type}=m
  const breed=hoofBreed(type),pig=breed.family==='pig',bison=type==='bison'
  const roe=type==='roe'||type==='doe'||type==='fawn'
  const cervid=roe||['red-deer','red-hind','red-deer-calf','fallow-deer','fallow-doe','sika-deer','eurasian-elk','reindeer'].includes(key)
  const boundScale=roe?.936:type==='elk'?.626:.789
  const young=breed.young||type==='fawn'||type==='calf'
  const horse=breed.family==='equine',ox=breed.family==='cattle'
  const camel=breed.family==='camelid',wool=breed.family==='sheep',goat=breed.family==='goat'
  const donkey=key==='donkey'||key==='donkey-foal'||key==='mule'
  const mountain=type==='chamois'||type==='ibex'
  const flock=goat||mountain?caprineRun:wool||key==='mouflon'?ovineRun:null
  const spring=cervid?(roe?.873:type==='elk'?.545:.767):
    pig?(young?.844:.738):ox?(young?.907:.824):bison?.614:camel?.635:
    flock===ovineRun?young?.94:.746:flock===caprineRun?young?.779:.574:0
  const collected=key==='roe-doe'||key==='roe-fawn'||key==='red-deer-calf'
  const herdRun=collected?roeGather:pig?pigRun:camel?camelRun:ox?(young?calfRun:cattleRun):goat&&young?kidBound:flock
  const jumpGuide=camel?camelJump:cervid?deerJump:pig?pigJump:ox||bison?cattleJump:lambJump
  const stockTrot=ox||bison?cattleTrot:pig?pigTrot:flock===caprineRun?goatTrot:flock===ovineRun?sheepTrot:null
  const brisk=key==='llama'||key==='llama-cria'?llamaFast:alpacaFast
  const deerWalk=key==='fallow-deer'||key==='fallow-doe'
  const wildPig=key==='wild-boar'||key==='wild-sow'||key==='boar-piglet'
  const trace=cervid?fallowWalk:ox&&young?pastureWalk.calf:wildPig?pastureWalk.wildBoar:
    pastureWalk[donkey?'donkey':goat&&!young?'adultGoat':breed.family]
  // On quartering views distal markers can cross. Keep the existing
  // footfall order when only the torso was clear.
  const influenceOf=level=>level==='high'?.817:level==='medium'?.681:0
  const scaleTrace=cervid&&!deerWalk?(roe?.61:.723):key==='mule'?.629:young&&trace!==pastureWalk.calf?.826:1
  const influence=trace?(influenceOf(trace.confidence)||.437)*scaleTrace:0
  const foreShare=trace?influenceOf(trace.frontConfidence??trace.confidence)*scaleTrace:0
  const hindShare=trace?influenceOf(trace.hindConfidence??trace.confidence)*scaleTrace:0
  const useTiming=trace&&influenceOf(trace.foreConfidence??trace.confidence)>0
  const gap=useTiming?clamp(mod(trace.foreTD,.5),.114,.299):0
  const tracedOrder=useTiming?[gap,gap+.5,0,.5]:null
  // Keep the relative pace of breeds and young animals. A host that
  // supplies distance or stance times still owns the speed of the walk.
  const source=cervid?'fallow-deer':wildPig?'wild-boar':donkey?'donkey':camel?'alpaca':wool?'sheep':goat?'pygmy-goat':'pig'
  const timeScale=(useTiming||trace===pastureWalk.adultGoat)&&trace.age==='adult'?clamp(trace.period/hoofMeasures[source][0],.75,1.22):1
  const previewWalk=trace===pastureWalk.calf?trace.period*walkTime/hoofMeasures.calf[0]:walkTime*mix(1,timeScale,cervid&&!deerWalk?0:key===source?1:influence)
  const milk={push:0,dip:0,pull:0,tail:0},root={pitch:0,reach:0,yaw:0,lift:0,bank:0,near:0,far:0}
  const browse={lift:0,reach:0,face:0,ear:0}
  const bath={turn:0,dip:0,yaw:0,a:0,b:0,poll:0,nose:0,fore:0,hind:0}
  // Fore and hind stance fractions. In particular cows load the front
  // longer, while a pig walks with less diagonal separation.
  const ponderous=['angus','galloway','buffalo','vietnamese','mangalica'].includes(type)
  const walkFore=deerWalk?.684:ox?young?.686:type==='jersey'?.664:ponderous?.697:.68:wool?type==='merino'?.66:.639:goat?type==='pygmy'?.655:type==='boer-goat'?.648:.621:wildPig?young?.606:.684:pig?young?.594:ponderous?.661:.628:horse?young?.643:type==='friesian'?.642:.625:.644
  const walkHind=deerWalk?.669:ox?young?.643:type==='jersey'?.62:ponderous?.654:.631:wool?type==='merino'?.639:.622:goat?type==='boer-goat'?.624:.598:wildPig?young?.575:.642:pig?young?.58:ponderous?.633:.608:horse?young?.61:type==='friesian'?.614:.598:.641
  const solid=ox||bison||type==='draft'||type==='haflinger'||type==='friesian'
  const chain=m.tailChain?.map(v)
  let bathPoints,bathSection
  const climber=mountain
  const grazer=climber?'climber':cervid?'cervid':bison?'cattle':breed.family
  const grazingLoops=goat?5:wool||camel||cervid||climber?2:1
  const tail=v(m.tail),jaw=v(m.jaw),nose=v(m.nose),head=v(m.head)
  const chest=v(m.chest),hips=v(m.hips),neck=v(m.neck),nape=v(m.nape)
  const spine=hips.clone().lerp(chest,.536)
  const ears=m.ears.map(v),eyes=m.eyes.map(v),feet=m.feet.map(v)
  const parts=m.legs.map(l=>l.map(v))
  // Print spacing is fixed per build. A short-backed foal must not
  // strike the heel of a departing forefoot with the following shoe.
  const shoe=m.toe??.045*H
  const trackSpace=feet[0].x-feet[2].x
  const trotDelay=stockTrot?.timing[3]??.476
  const trotBias=stockTrot?stockTrot.advance[0]-stockTrot.advance[2]:.085
  const trotSpace=horse||stockTrot?clamp(trotDelay*trotLength(key,m.stride)+(horse?2.53:3.425)*shoe
    -(trackSpace+trotBias*H),0,(horse?.254:.199)*H):0
  const toes=feet.map((f,i)=>{
    const tip=f.clone()
    tip.x+=m.toe??((f.x-parts[i][3].x)*(horse?1.983:pig?1.47:1.689))
    return tip
  })
  // A staggered stance leaves room for the muzzle to reach the ground.
  const brace=feet.map((f,i)=>f.clone().add(new Vector3(
    (i%2?1:-1)*H*(i<2?.112:.063),0,(i%2?1:-1)*H*.029)))
  const skin=Array.from({length:m.skin},()=>new Matrix4())
  const solve=solver(skin),{delta,segment,shaft,elbow,extend}=solve
  const paws=feet.map((f,i)=>({position:new Vector3(),up:new Vector3(),toe:new Vector3(),planted:true,toeDown:true,
    bindSole:f,bindToe:toes[i]}))
  const pose=Object.assign(makeFrame(),{phase,skin,transforms:{body:new Matrix4()},paws,rise:0,flight:0})
  const hip=new Vector3(),rib=hip.clone(),mid=hip.clone(),size=hip.clone()
  const poll=hip.clone(),base=hip.clone(),mane=hip.clone(),muzzle=hip.clone(),tmp=hip.clone(),dir=hip.clone()
  const A=hip.clone(),B=hip.clone(),C=hip.clone(),D=hip.clone(),K=hip.clone(),L=hip.clone()
  const u=hip.clone(),w=hip.clone(),point=hip.clone(),roof=hip.clone(),anchor=hip.clone(),target=hip.clone()
  const here=new Vector2(),before=here.clone(),after=here.clone(),then=here.clone(),sample=makeFrame()
  const yAxis=new Vector3(0,1,0),zAxis=new Vector3(0,0,1)
  const rollMatrix=new Matrix4(),rollRotation=new Matrix4()
  const flightTime=jumpDuration(H,pig?(young?.325:.271):bison||ox?.239:wool&&young?.249:camel?.301:climber?.626:roe?.597:horse?.293:.472)
  const jumpDistance=H*(pig?1.627:bison||ox?1.51:roe?2.871:wool&&young?1.731:camel?1.871:climber?2.03:horse?2.523:2.31)
  const leadTime=horse?.429*flightTime:.139,brakeTime=horse?.401*flightTime:.188
  const allowed=hoofGaits(key)
  let repose
  let mode,time,heading,period,speed,radius,turn,leap,airtime,launchAt
  // The study travels around a loop. A host path replaces horizontal
  // motion entirely, including the launch and landing points of a jump.
  function route(t,out) {
    if(path)return followPath(path,t,out)
    if(leap) {
      const yaw=launchAt==null?Math.floor(t/CYCLE)*PI/2:heading
      const elapsed=launchAt==null?mod(t,CYCLE)-LAUNCH:t-launchAt
      const f=ramp(elapsed,airtime,leadTime,brakeTime)-.5
      return out.set(f*cos(yaw)+.5*sin(yaw),f*sin(yaw)-.5*cos(yaw)).multiplyScalar(jumpDistance)
    }
    const a=phase+t*turn
    return out.set(radius*sin(a),-radius*cos(a))
  }
  function direction(t) {
    if(!path) return leap&&launchAt==null?(Math.floor(t/CYCLE)+smooth(2.254,3.854,mod(t,CYCLE)))*PI/2:
      speed?phase+t*turn:heading
    route(t-.005,before);route(t+.005,after)
    return after.distanceToSquared(before)>1e-14?atan2(after.y-before.y,after.x-before.x):heading
  }
  function support(t,f,out,normal,station,advance=0) {
    const a=station?.heading??direction(t),c=cos(a),s=sin(a)
    if(station)then.set(station.x,station.z)
    else route(t,then)
    const x=then.x+c*(f.x+advance)-s*f.z,z=then.y+c*f.z+s*(f.x+advance)
    if(!normal)return ground.point(x,z,time,out)
    ground.sample(x,z,time,sample)
    normal.copy(sample.up)
    return out.copy(sample.position)
  }
  function local(out,world) {
    tmp.subVectors(world,pose.position)
    return out.set(tmp.dot(pose.forward),tmp.dot(pose.up),tmp.dot(pose.across))
  }
  function relative(out,n) {
    return out.set(n.dot(pose.forward),n.dot(pose.up),n.dot(pose.across))
  }
  function gaitFor(frame) {
    mode=frame.gait??activity
    if(!allowed.includes(mode))mode=pig&&mode==='graze'?'root':'walk'
    leap=mode==='jump'
    airtime=frame.jumpSeconds??flightTime
    if(!(Number.isFinite(airtime)&&airtime>0))throw new RangeError('Expected positive jump duration')
    let length=0
    period=mode==='walk'&&!path?previewWalk:walkTime
    if(mode==='walk')length=m.stride
    if(mode==='trot'){
      period=horse?young?.621*Math.pow(H/1.074,.12):type==='draft'||type==='haflinger'?.746:type==='friesian'?.751:type==='mule'?.719:type==='pony'?.618:.688:
        type==='fawn'?.537:type==='calf'?.571:(solid?.631:pig?.564:wool?.552:.462)*Math.pow(H,.32)
      if(cervid)period=.625*Math.pow(H/.941,.224)
      if(ox||bison)period=(young?.627:.748)*Math.pow(H/(young?.848:1.482),.19)
      if(pig)period=young?.493:.624*Math.pow(H/.867,.237)
      if(flock===caprineRun)period=.441*Math.pow(H/.791,.206)
      if(flock===ovineRun)period=.62*Math.pow(H/.719,.276)
      if(camel)period=.728*Math.pow(H/.947,.342)
      length=trotLength(key,m.stride)
    }
    if(mode==='canter') {
      period=(type==='draft'?.616:.572)*Math.pow(H,.185)
      length=m.run*.747
    }
    if(mode==='gallop') {
      period=horse?(type==='draft'?.524:young?.493:.465)*Math.pow(H/1.617,.191):
        wool?.334*Math.pow(H/.416,.294):cervid?.469*Math.pow(H/.739,.191):(solid?.617:pig?.406:.478)*Math.pow(H,pig?.132:.191)
      // Playback periods remain independent of a supplied host clock.
      if(herdRun===kidBound)period=.408
      else if(collected)period=.518*Math.pow(H/.716,.219)
      else if(camel)period=.442*Math.pow(H/.947,.272)
      else if(pig)period=.283*Math.pow(max(H,.477)/.477,.394)
      else if(flock===caprineRun)period=.557*Math.pow(H/.791,.206)
      else if(ox)period=(young?.408:.476)*Math.pow(H/(young?.848:1.482),.184)
      else if(bison)period=.55*Math.pow(H/1.813,.191)
      length=gallopLength(key,m.run)
    }
    if(mode==='pronk') {
      period=.704*Math.pow(H,.265)
      length=1.417*H
    }
    if(!path)period=16/Math.round(16/period)
    speed=length/period
    // Close the 16 second clip while keeping the path tangent continuous.
    const turns=max(1,Math.round(16*speed/(TAU*H*(mode==='gallop'?4.83:2.619))))
    turn=turns*TAU/16
    radius=speed/turn
  }

  function twistNeck(id,a,b,angle){
    rollRotation.makeRotationAxis(dir.subVectors(b,a).normalize(),angle)
    rollRotation.setPosition(point.copy(a).applyMatrix4(rollRotation).negate().add(a))
    skin[id].premultiply(rollRotation)
  }
  // A sixteen second, directly seekable dust/mud bath. Rotate around the
  // barrel, fold the limbs first, and carry the lowest barrel point on the
  // soil. No root-motion integration or history is needed for replay.
  function bathe(mud,actionTime,remaining){
    const clock=actionTime??time,t=mod(actionTime??(time+phase*.14),16)
    const out=remaining==null?t:max(t,14-1.31*remaining)
    const release=remaining==null?1:1-smooth(8.76,9.86,out)
    if(mud)pigRoll(bath,t,remaining==null?1:release)
    else horseRoll(bath,t,out,release)
    const rising=smooth(9.43,10.48,out)
    const down=smooth(.41,2.77,t)*(mud?1-smooth(10.73,13.71,out):1-.29*bath.fore-.71*bath.hind)
    const folded=smooth(.09,2.06,t)*(mud?1-smooth(11.02,13.65,out):1-smooth(12.49,13.68,out))
    const fall=smooth(1.36,mud?2.585:3.19,t),up=mud?1-smooth(9.71,11.81,out):1-rising
    const rub=pulse(2.62,10.36,t)*release
    const oscill=mud?bath.dip:sin(PI*bath.turn)
    const angle=-(mud?bath.turn:PI*(.496+1.008*bath.turn))*fall*up
    const sway=(mud?.032:.019)*H*sin(2.31*clock)*rub+angle*H*(mud?.106:.141)
    // The cervical chain lies along the ground before the body rolls.
    // Leaving the standing neck pose intact would drive the poll and
    // muzzle through the floor as the back turns over.
    rollMatrix.copy(skin[4]).invert()
    A.copy(neck).applyMatrix4(skin[2])
    B.copy(nape).applyMatrix4(skin[3])
    C.copy(head).applyMatrix4(skin[11])
    const push=H*folded*(mud?.003-.028*oscill+.136*bath.nose:-.048+.119*oscill)
    const shake=H*(mud?-.086*bath.yaw:.036*rub*sin(clock*4.43))
    // The head braces against the ground, then lifts ahead of the
    // shoulder. Preserve both section lengths when changing posture.
    const nod=push*cos(angle),twist=shake-push*sin(angle)
    const start=mud?0:rising,arch=bath.poll+.19+.432*max(0,-bath.poll)
    target.set(A.x+neck.distanceTo(nape)*mix(.997,cos(arch),start),
      A.y+mix(nod,neck.distanceTo(nape)*sin(arch),start),A.z+twist)
    B.lerp(target,folded).sub(A).setLength(neck.distanceTo(nape)).add(A)
    target.set(B.x+nape.distanceTo(head)*mix(.997,cos(arch-.35),start),
      B.y+mix(H*.009+nod*.424,nape.distanceTo(head)*sin(arch-.35),start),B.z+twist*.653)
    C.lerp(target,folded).sub(B).setLength(nape.distanceTo(head)).add(B)
    segment(3,neck,nape,A,B)
    segment(11,nape,head,B,C)
    const counter=mud?-.714*angle:-.801*sin(angle)-.173*oscill
    twistNeck(3,A,B,counter*.24)
    twistNeck(11,B,C,counter*.72)
    delta(4,head,C,counter+.074*rub*sin(clock*2.7),mud?bath.yaw-.253*bath.turn:(-.244+.321*oscill)*fall*up,
      mud?(-.28*oscill+.27+bath.nose)*folded:
        mix(-.836*(m.skullTilt??-.976)-.193*oscill,bath.nose,start)*folded)
    rollMatrix.premultiply(skin[4])
    for(const id of [5,6,7,8,9,12,13])skin[id].premultiply(rollMatrix)
    if(horse)for(let i=0;i<2;i++)
      delta(5+i,ears[i],ears[i],0,(i?1:-1)*.18*folded,1.08*folded).premultiply(skin[4])
    for(let i=0;i<4;i++){
      const fore=i<2,sign=i%2?1:-1,id=18+i*4,[a,b,h,d]=parts[i],f=feet[i]
      A.copy(a).applyMatrix4(skin[fore?2:0])
      B.copy(b).applyMatrix4(skin[id])
      C.copy(h).applyMatrix4(skin[id+1])
      D.copy(d).applyMatrix4(skin[id+2])
      // Bend from the elbow through the carpus and pastern. Lead with
      // the front knees on the descent, then reach a forefoot out to rise.
      const offset=(fore?0:.45)+sign*.091
      const trail=fore?bath.fore:bath.hind
      const curl=smooth(.147+offset,1.947+offset,t)*
        (mud?1-smooth(10.981+offset,13.29+offset,out):1-trail-sign*.23*trail*(1-trail))
      const swing=i%2?bath.b:bath.a,pump=2*swing-1
      const reach=mud?swing*(fore?.801:.353):swing*(.64+.36*oscill)*fall*up*(fore?.76:1)
      const kick=H*(mud?.016*swing:.029)*fall*up*pump
      const upper=a.distanceTo(b),middle=b.distanceTo(h),lower=h.distanceTo(d)
      // One forefoot reaches forward while its partner still supports
      // the folded chest. The hind limbs extend only after that brace.
      const plant=!mud&&fore?smooth(12.211+sign*.091,12.694+sign*.091,out):0
      const bend=mud?fore?-.586+.417*reach:.679-.473*reach:
        fore?-.452+.361*reach-.243*plant:1.236-1.153*reach
      const pointing=mud?fore?1.046-.66*reach:-.99+.54*reach:
        fore?1.383-1.356*reach-.07*plant+.437*sin(PI*plant):-1.047+.959*reach
      const cannon=mud?fore?-1.773+1.231*reach:1.43-1.071*reach:
        fore?-1.825+1.589*reach+2.136*plant:1.256-1.207*reach-.184*smooth(12.229,12.524,out)
      target.set(A.x+upper*sin(bend),A.y-upper*cos(bend),A.z+sign*H*(.025+.021*reach))
      B.lerp(target,curl).sub(A).setLength(upper).add(A)
      target.set(B.x+middle*sin(pointing),B.y-middle*cos(pointing),B.z+sign*H*.016)
      C.lerp(target,curl).sub(B).setLength(middle).add(B)
      target.set(C.x+lower*sin(cannon),C.y-lower*cos(cannon)+kick,C.z+sign*H*.009)
      D.lerp(target,curl).sub(C).setLength(lower).add(C)
      segment(id,a,b,A,B)
      segment(id+1,b,h,B,C)
      segment(id+2,h,d,C,D)
      // Pivot the shoe with the fetlock. Turning it about the sole
      // would open a gap as the cannon folds back under the forearm.
      const tilt=(fore?-1.98+1.246*reach+1.836*plant:.189-.336*reach)*curl+.099*rub*sin(clock*4.3+i)
      delta(id+3,d,D,0,0,tilt)
      // The moving shoulder surface follows its folded upper arm.
      target.copy(a).applyMatrix4(skin[fore?2:0])
      delta(14+i,a,target,0,0,(fore?-.19:.14)*folded)
    }
    const center=spine.y+H*.026
    rollRotation.makeRotationX(angle)
    rollMatrix.makeTranslation(0,center,0).multiply(rollRotation)
    rollRotation.makeTranslation(0,-center,0)
    rollMatrix.multiply(rollRotation)
    for(const matrix of skin)matrix.premultiply(rollMatrix)
    const ry=m.barrel?.[0]??H*.205,rz=m.barrel?.[1]??H*.179
    const radiusY=sqrt((ry*cos(angle))**2+(rz*sin(angle))**2)
    const standing=-foot+center
    const clearance=mud?.008*H:.019*H
    const bodyHeight=mix(standing,radiusY+clearance,down)
    pose.position.addScaledVector(pose.up,bodyHeight-standing)
    pose.position.addScaledVector(pose.across,sway)
    // The projected forefoot reaches forward by ~0.4 wither heights.
    // Carry the shoulders over that support as the hind pair unfolds.
    if(!mud)pose.position.addScaledVector(pose.forward,
      -.414*H*smooth(.845,3.019,t)*(1-smooth(12.73,13.535,out)))
    ground.point(here.x,here.y,time,tmp)
    const floor=tmp.sub(pose.position).dot(pose.up)
    let low=Infinity
    for(let i=0;i<4;i++){
      target.copy(feet[i]).applyMatrix4(skin[21+4*i])
      low=min(low,target.y-.027*H*folded)
      target.copy(parts[i][2]).applyMatrix4(skin[19+4*i])
      low=min(low,target.y-.032*H)
    }
    target.copy(nose).applyMatrix4(skin[13]);low=min(low,target.y-.039*H)
    target.copy(head).applyMatrix4(skin[4]);low=min(low,target.y-.071*H)
    const correct=max(0,floor-low+H*.006*folded)
    pose.position.addScaledVector(pose.up,correct)
    bathPoints??=bathHull(model)
    let floorNow=floor-correct
    if(bathPoints&&folded>0){
      // Fit a common tangent under the front and back of the animal.
      // A height correction alone leaves the forelegs suspended while
      // the hind pair bears the full load during the kneel.
      bathSection??=new Float64Array(2*bathPoints.length)
      let n=0
      for(const row of bathPoints){
        if(chain&&(row.bone===10||row.bone>=34))continue
        let x=0,y=0
        for(let j=0;j<4;j++)if(row.weights[j]){
          const m=skin[row.ids[j]].elements,v=row.at
          x+=(m[0]*v.x+m[4]*v.y+m[8]*v.z+m[12])*row.weights[j]
          y+=(m[1]*v.x+m[5]*v.y+m[9]*v.z+m[13])*row.weights[j]
        }
        bathSection[n++]=x*row.inverse
        bathSection[n++]=y*row.inverse
      }
      let slope=0
      for(let pass=0;pass<3;pass++){
        let front=Infinity,rear=Infinity,fx=0,rx=0
        for(let k=0;k<n;k+=2){
          const x=bathSection[k],y=bathSection[k+1]+x*slope
          if(x>=0){if(y<front){front=y;fx=x}}
          else if(y<rear){rear=y;rx=x}
        }
        if(!Number.isFinite(front+rear)||fx-rx<H*.18)break
        slope=clamp(slope+(rear-front)/(fx-rx),-.31,mud?.31:.72)
      }
      const balance=smooth(.008,.193,folded)*(1-.37*smooth(.71,1.51,abs(angle)))
      const pitch=atan2(slope,1)*balance
      rollRotation.makeRotationZ(pitch)
      for(const matrix of skin)matrix.premultiply(rollRotation)
      const sn=sin(pitch),cs=cos(pitch)
      let minimum=Infinity
      for(let k=0;k<n;k+=2)minimum=min(minimum,bathSection[k]*sn+bathSection[k+1]*cs)
      const adjust=floorNow-minimum+H*.003
      const lift=max(0,adjust)+min(0,adjust)*smooth(.005,.159,folded)
      pose.position.addScaledVector(pose.up,lift)
      floorNow-=lift
    }
    // The projected reach ends at the plant. From there the shoe stays
    // fixed in the surface chart as the rest of the horse travels over
    // it. Re-solve the elbow from the shoulder and cannon, independently
    // on either side. Release gradually into the idle stance.
    if(!mud&&out>12.437&&out<13.75){
      for(let i=0;i<2;i++){
        const sign=i?1:-1,id=18+i*4,f=feet[i],[a,b,h,d]=parts[i]
        const lock=smooth(12.437+.167*i,12.646+.167*i,out)*(1-smooth(13.45,13.75,out))
        if(!lock)continue
        support(time,f,point,paws[i].up)
        local(K,point)
        relative(dir,paws[i].up)
        rollMatrix.copy(skin[id+3])
        delta(id+3,f,K,atan2(dir.z,dir.y),0,-atan2(dir.x,dir.y))
        A.copy(a).applyMatrix4(skin[id])
        B.copy(b).applyMatrix4(skin[id+1])
        C.copy(h).applyMatrix4(skin[id+2])
        D.copy(d).applyMatrix4(rollMatrix)
        target.copy(d).applyMatrix4(skin[id+3])
        // Interpolate around the fetlock rather than averaging matrices.
        const tilt=atan2(rollMatrix.elements[1],rollMatrix.elements[0])
        const goal=-atan2(dir.x,dir.y)
        target.lerp(D,1-lock)
        C.sub(D).add(target)
        extend(A,C,target,a.distanceTo(b)+b.distanceTo(h),h.distanceTo(d))
        elbow(a,b,h,A,C,tmp,true,sign,0,false,true)
        B.lerp(tmp,lock)
        segment(id,a,b,A,B)
        segment(id+1,b,h,B,C)
        segment(id+2,h,d,C,target)
        delta(id+3,d,target,lock*atan2(dir.z,dir.y),0,mix(tilt,goal,lock))
      }
    }
    if(chain&&down>0){
      A.copy(chain[0]).applyMatrix4(skin[0])
      const start=A.y
      let tangent=0
      for(let j=0;j<chain.length-1;j++){
        const id=j?33+j:10,length=chain[j].distanceTo(chain[j+1])
        B.copy(chain[j+1]).applyMatrix4(skin[id])
        const floorY=floorNow+H*(.071-j*.0042)
        const y=max(A.y-length*.866,floorY+max(0,start-floorY)*(1-(j+1)*.25)**3)
        const run=sqrt(max(length*length*.19,length*length-(A.y-y)**2))
        target.set(A.x-run,y,A.z+H*(.016+.012*sin(clock*2.7-j)))
        B.lerp(target,down)
        // The croup can still be low after the chest has risen.
        // Settle each link on the soil and let its tip continue the arc.
        B.y=max(B.y,floorY)
        tangent=atan2(B.x-A.x,A.y-B.y)
        shaft(id,chain[j],chain[j+1],A,B)
        A.copy(B)
      }
      delta(37,chain[4],A,0,.03*sin(clock*2.7),tangent)
    }
    pose.state=mud?'wallowing':'rolling'
    pose.action=mud?'Wallowing':'Rolling'
    pose.rise=pose.flight=0
    for(let i=0;i<4;i++){
      const contact=paws[i],id=21+4*i
      target.copy(feet[i]).applyMatrix4(skin[id])
      offset(contact.position,pose,target.x,target.y,target.z)
      target.copy(toes[i]).applyMatrix4(skin[id])
      offset(contact.toe,pose,target.x,target.y,target.z)
      contact.planted=contact.toeDown=folded<.002||!mud&&i<2&&out>=12.646+.167*i
    }
  }

  return function samplePose(frame) {
    time=frame.seconds
    heading=frame.heading??phase
    gaitFor(frame)
    // An explicit phase also seeks the hoof stations, independently of
    // the lab loop. A host path keeps its own clock and heading.
    launchAt=leap&&!path&&frame.jumpPhase!=null?time-frame.jumpPhase*airtime:null
    route(time,here)
    heading=direction(time)
    const actual=path?before.distanceTo(after)*100:speed
    const pace=speed>0?clamp(frame.strideWeight??smooth(.003*H,.164*H,actual)):0
    const hostStep=frame.pathDistance
    if(path&&frame.strideSeconds!=null&&speed)period=frame.strideSeconds
    else if(path&&hostStep!=null&&speed&&actual>.045*H) period=clamp(speed*period/actual,period*.7,period*1.52)
    const c=cos(heading),s=sin(heading),dx=H*.274,dz=H*.117
    const x=here.x,z=here.y
    ground.point(x,z,time,pose.position)
    ground.point(x+dx*c,z+dx*s,time,u).sub(ground.point(x-dx*c,z-dx*s,time,tmp))
    ground.point(x-dz*s,z+dz*c,time,w).sub(ground.point(x+dz*s,z-dz*c,time,tmp))
    orient(pose,roof.crossVectors(w,u),u)
    const localClock=mod(time,CYCLE)
    const jump=frame.jumpPhase!=null?frame.jumpPhase*airtime:localClock-LAUNCH
    const transfer=jump/airtime
    // Synchronise the last hind release and first front contact to
    // the host's flight. The pig film ends early in the landing.
    const jumping=leap?spring:0
    const filmed=!jumping?0:camel?(6.7+4.35*transfer)/16:cervid?(6+7*transfer)/16:pig?(5.48+7.61*transfer)/16:
      jumpGuide===cattleJump?(transfer+1.11)/2.77:(6.8+6.2*transfer)/16
    const skip=clamp(filmed)
    const jumpFit=jumping?smooth(0,.163,skip)*(1-smooth(pig?.802:.863,pig?1.158:cervid?1.12:1,filmed))*jumping:0
    const rocky=flock===caprineRun&&jumpFit?jumpFit*(young?.958:mountain?.691:.746):0
    const stretchPhase=rocky?clamp((transfer+.587)/1.603):0
    const hurdle=leap&&horse
    const clearance=hurdle?clamp((transfer+.914)/2.655):0
    const hurdleFit=hurdle?smooth(0,.141,clearance)*smooth(1,.861,clearance)*(young?.886:1):0
    const coil=leap?pulse(-.383,.077,jump):0
    const air=leap?smooth(-.119,.092,jump)*(1-smooth(airtime-.062,airtime+.105,jump)):0
    // Fast impact, a short hold and a longer recovery, timed against
    // UAL Jump_Land. A quadruped loads the forefeet before the pelvis.
    const impact=(jump-airtime)/Math.pow(H,.29)
    const hit=leap?smooth(-.027,.09,impact)*(1-smooth(.108,.451,impact)):0
    const hindHit=leap?smooth(.063,.192,impact)*(1-smooth(.193,.474,impact)):0
    const pivoting=leap&&!path&&launchAt==null&&localClock>=TURN_START&&localClock<TURN_END
    // The host's intermediate speed slot stays compatible with 'trot'.
    // Llamas and alpacas keep the lateral sequence of a fast walk.
    const fastWalk=camel&&mode==='trot'
    const fast=mode==='gallop',bouncy=mode==='pronk',trotNow=mode==='trot'&&!fastWalk
    const cantering=mode==='canter',drive=fast||bouncy||cantering
    const racingHorse=horse&&fast,heavy=bison&&fast,bounding=cervid&&fast&&!herdRun
    const stride=horse?(fast?horseGallop:cantering?horseCanter:trotNow?horseTrot:null):heavy?bisonGallop:trotNow?stockTrot:null
    const strideGain=!stride?0:heavy?pace:horse?pace*(young?.762:donkey?.715:type==='draft'?.814:.954):
      pace*(young?.654:bison||mountain?.591:stride===sheepTrot?.574:pig?.703:.851)
    const deerTrot=cervid&&trotNow
    const run=deerTrot?fallowTrot:fast?herdRun:null
    const guidePower=run?pace*(deerTrot?(deerWalk?.914:.641):
      run===kidBound?.891:collected?(roe?.771:.611):pig?(young?.779:.658):camel?.74:ox?(young?.827:.671):
      young&&wool?.918:goat?.82:mountain?.619:.724):0
    const weight=mode==='walk'?pace*influence:fastWalk?pace*influence*.814:0
    const timing=stride?stride.timing:fastWalk?brisk:run?run.timing:bouncy?pronk:trotNow?trot:bounding?deerRun:fast?solid||pig?lope:gallop:
      tracedOrder??(pig?pigWalk:ox?cattleWalk:horse?young?foalWalk:warmbloodWalk:camel&&young?criaWalk:type==='fawn'||type==='calf'?fawnWalk:walk)
    const frontContact=run?run.foreDuty:fastWalk?.559:bouncy?.27:trotNow?solid?.519:goat?.378:young?.526:.461:
      bounding?.247:fast?pig||solid?.278:.222:walkFore
    const hindContact=run?run.hindDuty:fastWalk?.549:mode==='walk'?walkHind:bounding?.254:trotNow&&ox?.487:frontContact
    const cycle=frame.stridePhase??time/period+phase/TAU
    const beat=TAU*cycle,step=mod(cycle,1),launch=timing[1]+(stride?stride.duty[1]:frontContact)
    const guidePhase=deerTrot?mod(step*2,1):step
    const axialPhase=stride&&trotNow?mod(2*step,1):step
    const flying=drive?max(0,(step-launch)*period):0
    const suspended=bounding||run&&fast?max(0,(step-max(timing[2],timing[3])-hindContact)*period):0
    const airborneLegs=4.905*suspended*max(0,(timing[0]-step)*period)
    const ballistic=drive?(airborneLegs+4.905*flying*max(0,(1-launch)*period-flying))*pace:
      leap?max(0,4.905*jump*(airtime-jump)):0
    const ruminating=mode==='ruminate'
    const suckle=frame.suckle??0,age=frame.actionTime??localClock
    if(suckle)milkMotion(milk,breed.family,age,suckle)
    const kneel=wool?suckle:0
    // Close the 16 s preview at the nearest complete chewing cycle.
    const jawCycle=ruminating?mod(age*(ox?25:wool?31:goat?26:25)/16+phase/TAU,1):0
    const swallow=ruminating?pulse(10.49,12.31,mod(age+phase*.31,16)):0
    const opening=ruminating?clamp(jawMotion(jawCycle,ox?0:wool?1:2))*(1-.92*swallow):0
    const cross=ruminating?jawMotion(jawCycle,3)*(1-swallow):0
    const soft=mode==='rest'?1:ruminating?.37:0
    const wave=TAU*time/16
    pose.uv??=new Vector2()
    pose.uv.copy(here)
    pose.heading=heading
    const breath=sin(wave*(young?8:pig?7:5)+phase)
    const noseWork=mode==='root',browsing=mode==='graze'||noseWork
    if(noseWork){
      if(wildPig)boarMotion(root,mod(age/8,1))
      else rootMotion(root,mod(age*3/16,1))
    }
    const pasture=mode==='graze'&&grazer!=='wild'
    if(pasture)grazingMotion(browse,mod(age*grazingLoops/16+phase/TAU,1),grazer)
    const bitePhase=pasture?mod(age*(horse?18:wool?31:goat?26:25)/16+phase/TAU,1):0
    const feed=clamp(frame.lookDown??(noseWork?.991-1.91*max(0,root.lift):pasture?
      .993-max(0,browse.lift-(horse?.012:.018))*.789:browsing?
      .995-.034*cos(15*wave)-.335*pulse(2.92,4.317,mod(time+phase,16/3)):0))
    const call=mode==='roar'?clamp((age-.238)*15/38):0
    const roar=call?stagCall(call,0):0,gape=call?stagCall(call,2):0
    const alert=mode==='alert'?1:clamp(frame.alarm??0)
    // Withers rise over the loaded forelimb. The pelvic crest reaches
    // its high point near the trough of the thorax in a walk, while the
    // whole back rebounds together in a diagonal trot.
    const riding=horse&&mode==='walk',foal=type==='foal',isFawn=type==='fawn'||type==='calf'
    const attention=(.5+.5*sin(wave*3+phase-.93))**3
    const relaxed=riding?pace*(foal?.817:type==='draft'?.819:type==='donkey'?.709:.977)*
      (1-.594*attention):0
    const frontRise=riding?readTrack(horseBack,step,0,true)*.001399:0
    const backRise=riding?readTrack(horseBack,step,1,true)*.000817:0
    const diagonal=horse&&trotNow
    const cowWalk=ox&&mode==='walk'
    let bob=pace*(riding?.53*frontRise+.47*backRise:
      drive?-(cantering?.037:.046)*pulse(.031,launch-.017,step):cowWalk?.00157*cos(2*beat):
      trotNow&&horse?.034*cos(2*beat+.173):trotNow?-.018*sin(2*beat-1.5):-.0101*sin(beat*2-.46))
    const boundWeight=bounding?pace*boundScale:0
    let push=pace*(riding?(frontRise-backRise)*H/(chest.x-hips.x):
      bounding?readTrack(roeBack,step,0,true)*.001*boundScale:
      bouncy?.000629*readTrack(stotProfile,step,0,true):
      drive?(cantering?.103:horse?.083:.112)*sin(beat+.491):
      cowWalk?.0336*H/(chest.x-hips.x)*cos(beat*2+.047):trotNow?.018*sin(beat*2):.024*sin(beat+.32))
    if(run){
      const elevation=readTrack(run.body,guidePhase,1,true)*.001
      bob=mix(bob,pace*(deerTrot?.816*elevation:elevation-.016),guidePower)
      push=mix(push,pace*readTrack(run.body,guidePhase,0,true)*.001,guidePower)
    }
    if(stride){
      // A paired trot preserves the independently measured pelvic roll.
      // Keep the rise ballistic in suspension and fit the loaded back.
      const level=.001*readTrack(stride.body,axialPhase,1,true)
      if(heavy)bob=pace*level-ballistic/H
      else if(!trotNow)bob=mix(bob,pace*(level-.017)-ballistic/H,.813*strideGain)
      else if(!horse)bob=mix(bob,pace*level,strideGain)
      push=mix(push,.001*readTrack(stride.body,axialPhase,0,true)*pace,heavy?1:.812*strideGain)
    }
    // The projected shoulder and hip track includes camera drift.
    // Dampen the common rise and preserve the uneven beats.
    let faceTravel=0
    if(weight){
      const pelvis=readPasture(trace.body,step,back.pelvisY)
      const shoulder=readPasture(trace.body,step,back.shoulderY)
      const noseLift=readPasture(trace.body,step,back.noseY)
      const gain=trace.age==='juvenile'&&!young?.757:1
      const lean=readPasture(trace.body,step,back.pitch)
      const pitchGuide=.5*((shoulder-pelvis)*H/(chest.x-hips.x)+lean)
      bob+=weight*(.032*Math.tanh((.53*shoulder+.47*pelvis)*gain/.038)-bob)
      push+=weight*(.069*Math.tanh(pitchGuide*gain/.085)-push)
      faceTravel=.074*Math.tanh((noseLift-shoulder)*gain/.094)
    }
    const bow=air*(.292-.556*smooth(-.04,1.04,transfer))+.079*coil-.104*hit+.046*hindHit
    let stance=hurdleFit?mix(bow,.001*readTrack(horseJump.body,clearance,0),hurdleFit):
      jumpFit?mix(bow,readTrack(jumpGuide,skip,0)*.001-(jumpGuide===lambJump?.058:0)-.049*hit,jumpFit):bow
    if(rocky)stance=mix(stance,.001*track(kidReach,stretchPhase,5),.418*rocky)
    const pitch=push+stance-.056*feed
      -(suckle?milk.dip+.29*kneel:0)*H/(chest.x-hips.x)
    // The sacrum rolls once per stride. Pitch follows both diagonal
    // supports. Keep the two signals separate from the thoracic sway.
    const rocking=diagonal?pace*(foal?.793:type==='draft'?.86:1):0
    const tuck=rocking*(.079*sin(2*beat-.411)-.012*sin(4*beat+.041))
    const rock=diagonal?readTrack(trotRoll,step,0,true)*.001*rocking:riding?readTrack(horseBack,step,2,true)*.0037*pace:
      cowWalk?.036*pace*sin(beat-.234):.0285*pace*sin(beat+.558)
    const bend=diagonal?-.042*rocking*cos(beat+.097):riding?-readTrack(horseBack,step,3,true)*.0034*pace:
      cowWalk?-.041*pace*cos(beat+.337):(drive?.054:.026)*pace*sin(beat+.229)
    // The sacrum starts rising before the hind hooves leave. A pure
    // rotation about mid-back would compress the hocks at maximum push.
    const thrust=jumping?smooth(-.23,-.006,jump)*(1-smooth(.019,airtime*.82,jump)):0
    // Continue the flight velocity into extension and compression.
    // The hooves oppose that impulse until the last hind toe releases
    // and again as the first front shoe meets the landing station.
    const loadTime=airtime*.194
    const springRise=hurdle?2.4525*airtime*loadTime*
      clamp(1+min(jump,airtime-jump)/loadTime)**2:0
    // On short pig legs a nose-down landing pivots about the loaded
    // shoulders. A mid-back pivot alone forces the wrist into the chest.
    const braceRise=pig&&leap?max(0,-sin(pitch))*.29*(chest.x-hips.x)*
      smooth(.806,1.121,transfer)*smooth(1.622,1.229,transfer):0
    const settle=springRise+braceRise+H*(.163*jumping*thrust+.0028*breath+bob-(hurdle?.052:.094)*coil-(hurdle?.027:.063)*hit-(hurdle?.009:.042)*hindHit-.026*feed-.008*soft)
    const rise=ballistic+settle-H*(suckle?.53*milk.dip+.144*kneel:0)
    pose.position.addScaledVector(pose.up,-foot+rise)
    pose.rise=ballistic
    pose.flight=ballistic>1e-6?1:0
    pose.seconds=time
    pose.state=leap?jump<0&&coil>.12?'gathering':jump>=0&&jump<airtime?'leaping':hit>.025?'landing':pivoting?'turning':'alert':
      ({walk:'walking',trot:'trotting',canter:'cantering',gallop:'galloping',pronk:'pronking',rest:'resting',root:'rooting',graze:'grazing',roar:'roaring',ruminate:'ruminating',idle:'watching'})[mode]??'alert'
    if(fastWalk)pose.state='walking'
    if(mode==='rise')pose.state='standing'
    pose.action=fastWalk?'Fast walk':pose.state[0].toUpperCase()+pose.state.slice(1)
    // The pelvis tucks under while both hind hooves reach forward and
    // opens as the forelegs take over. The back carries the difference.
    const axis=lane=>heavy?pace*readTrack(stride.body,step,lane,true)*.001:0
    const tuckUnder=axis(4),chestTilt=axis(5),croupShift=axis(6),chestShift=axis(7)
    const spread=heavy?H*(chestShift-croupShift):H*((run===roeGather||run===pigRun||run===ovineRun||run===kidBound||deerTrot?.000418*guidePower*readTrack(run.body,guidePhase,4,true):bounding?.000493*boundWeight*readTrack(roeBack,step,1,true):drive?.038*sin(beat+1.559)*pace:0)+air*.027-.029*coil)
      -(jumpFit+hurdleFit)*(chest.x-hips.x)*(1-cos(pitch))
    hip.copy(hips)
    rib.copy(chest)
    if(heavy){hip.x+=H*croupShift;rib.x+=H*chestShift}
    else{hip.x-=spread*.42;rib.x+=spread*.58}
    if(suckle){
      hip.x+=H*.63*milk.push
      rib.x+=H*milk.push
    }
    hip.y-=.53*(chest.x-hips.x)*sin(pitch);rib.y+=.47*(chest.x-hips.x)*sin(pitch)
    rib.z+=rock*H*(diagonal?.138:.44);hip.z-=rock*H*(diagonal?.236:.42)
    mid.copy(hip).lerp(rib,.536)
    mid.y+=H*(.019*coil+.005*breath+pace*(cowWalk?.0074*cos(2*beat+.831):.008*cos(beat+.597)))
    if(bouncy)mid.y+=H*pace*.000343*(readTrack(stotProfile,step,1,true)-91)
    if(cowWalk)mid.z+=.019*H*pace*sin(beat+.159)
    delta(0,hips,hip,rock,bend,pitch*(heavy?1:.802)-.09*coil+tuck+tuckUnder)
    delta(1,spine,mid,rock*.5,bend*.186,pitch,size.set(1+spread/(chest.x-hips.x),1+.011*breath,1+.012*breath))
    delta(2,chest,rib,diagonal?-.337*rock:-rock,-bend,pitch*(heavy?1:.879)+chestTilt)
    let lying=null
    if(mode==='rise'||mode==='rest'&&frame.actionRemaining!=null&&allowed.includes('rise')){
      repose??=makeRepose({m,key,cervid,pose,feet,toes,parts,hips,chest,spine,chain,solve,support,local,relative})
      lying=repose?.(time,mode,age,frame.actionRemaining)
    }

    // The cervical chain rotates from the withers. Counterrotation at
    // the poll damps the head travel. When grazing, solve to the actual
    // soil below the nose, including the incline in the direction of food.
    base.copy(neck).applyMatrix4(skin[2])
    const search=sin(wave*2+phase)*.121+sin(wave*6+.7*phase)*.093+(call?.359*stagCall(call,1):0)
    let scan=(1-suckle)*(frame.lookYaw??(noseWork?root.yaw:pasture?
      (horse?.482:.171)*search+(horse?.4:goat||climber?.889:camel?.52:-1.207)*browse.reach:
      (.943-.644*pace)*search+alert*.244*sin(5*wave+phase)+.087*feed*sin(wave*7)))
    const nod=(cantering?-.073*sin(beat-1.973):-.055*cos(2*beat+.792)+.032*sin(beat))*pace*(pig?.646:trotNow?.316:horse?1.219:1)
    let pitchHead=(.024*sin(wave*4+phase)+nod+.14*alert+.811*roar-.163*soft-.089*air-
      .149*pace*Number(drive)+.128*pitch)*(1-feed)-feed*(pig?.318:bison?.365:ox?.504:horse?.337:camel?1.007:.789)
    if(pasture)pitchHead+=feed*(horse?.423*browse.face:ox||bison?.264*browse.ear:
      (camel?.291:wool?.372:.276)*browse.face)
    if(ruminating)pitchHead+=-.041+.014*(opening-.5)+.034*swallow
    if(riding)pitchHead=mix(pitchHead,(foal?-.166:-.259)+.027*cos(2*beat-.343)+.074*alert,relaxed)
    const lift=(.044*sin(wave*3+phase)+(.049*(trotNow?.38:horse?1.263:1))*pace*cos(2*beat+.831)+.196*alert-(racingHorse?.426:cantering?.172:.303)*pace*Number(drive)
      -.126*soft+.149*roar+pitch*.45-.208*air-.056*coil)
    const span=neck.distanceTo(nape)+nape.distanceTo(head)
    const restAngle=atan2(head.y-neck.y,head.x-neck.x)
    let neckAngle=restAngle+lift,extension=1
    if(bouncy){
      // A stiff-legged bound arches the spine while the muzzle drops.
      // Keep the longer antelope's head motion inside the deer's reach.
      const dip=.001*readTrack(stotProfile,step,2,true)
      neckAngle=mix(neckAngle,restAngle-.553+.81*dip,pace)
      pitchHead+=pace*(-.271+.745*dip-.417*pitch)
    }
    if(hurdleFit){
      const high=.001*readTrack(horseJump.body,clearance,1)
      neckAngle=mix(neckAngle,restAngle-.163+high,hurdleFit)
      extension+=hurdleFit*.001*readTrack(horseJump.body,clearance,2)
      pitchHead=mix(pitchHead,.001*readTrack(horseJump.body,clearance,3),hurdleFit)
    }
    if(jumpFit){
      const high=readTrack(jumpGuide,skip,1)*.001
      const length=readTrack(jumpGuide,skip,2)*.001
      if(jumpGuide===pigJump){
        neckAngle=mix(neckAngle,restAngle+.391*high*H/span,jumpFit)
        pitchHead+=jumpFit*(.736*high-.278*pitch)
        extension+=jumpFit*.271*length
      }else if(jumpGuide===camelJump){
        neckAngle=mix(neckAngle,restAngle-.163+high,jumpFit)
        pitchHead+=jumpFit*(.716*high-.129*pitch)
        extension+=jumpFit*.327*length
      }else if(jumpGuide===deerJump){
        neckAngle=mix(neckAngle,restAngle-.163+high*H/span,jumpFit)
        pitchHead+=jumpFit*(.587*high-.297*pitch)
        extension+=jumpFit*.319*length
      }else if(jumpGuide===cattleJump){
        neckAngle=mix(neckAngle,restAngle-.231+high*H/span,jumpFit)
        extension+=.317*length*jumpFit
        pitchHead+=jumpFit*(high-.243*pitch)
      }else{
        const shortened=.553-length
        neckAngle=mix(neckAngle,restAngle-.151+1.068*high+.687*shortened,jumpFit)
        extension-=.439*shortened*jumpFit
        pitchHead+=jumpFit*(.741*high-.297*pitch)
      }
      if(rocky){
        const ahead=.001*track(kidReach,stretchPhase,3)
        const lowered=.001*track(kidReach,stretchPhase,4)
        neckAngle=mix(neckAngle,restAngle-.124-lowered,rocky)
        extension+=.586*rocky*(ahead-.455)
      }
    }
    if(bounding){
      const high=readTrack(roeBack,step,2,true)*.001
      const reach=readTrack(roeBack,step,3,true)*.001
      neckAngle=mix(neckAngle,restAngle-.27+high*1.387,boundWeight)
      extension-=reach*.632*boundWeight
      pitchHead+=boundWeight*(.063-.49*pitch+.337*high)
    }else if(run){
      const high=readTrack(run.body,guidePhase,2,true)*.001
      const forward=readTrack(run.body,guidePhase,3,true)*.001
      neckAngle=mix(neckAngle,restAngle+(deerTrot?.039:pig?-.109:-.245)+high*H/span*(pig?.541:1),guidePower)
      pitchHead+=guidePower*((deerTrot?.021:.051)-.417*pitch+.514*high)
      extension+=guidePower*.397*forward
    }
    if(riding){
      const vertical=readTrack(horseBack,step,4,true)*.001
      const length=readTrack(horseBack,step,5,true)*.001
      neckAngle=mix(neckAngle,(foal?.379:.164)+(vertical-frontRise)*H/span+.066*alert,relaxed)
      extension+=(length*.796-(foal?.042:.076))*relaxed
    }else if(cowWalk){
      const look=(1-.401*attention*attention)*(1-alert)*pace
      // Low, forward neck. The poll follows the thoracic motion with
      // a smaller independent bob instead of nodding around a long lever.
      const relaxedAngle=(young?.239:type==='highland'?.148:.086)+.008*cos(2*beat+.874)
      neckAngle=mix(neckAngle,relaxedAngle,look)
      pitchHead=mix(pitchHead,-.092+.041*cos(2*beat-.181)+.026*sin(beat+.7),look)
      extension+=look*(young?.037:.059)
    }else if(diagonal){
      neckAngle-=pace*(foal?.087:.173)
      pitchHead-=pace*(foal?.038:.103)
    }
    if(stride){
      const high=.001*readTrack(stride.body,axialPhase,2,true)
      const reach=heavy?0:.001*readTrack(stride.body,axialPhase,3,true)
      const head=.001*readTrack(stride.body,axialPhase,heavy?3:4,true)
      const tilt=!horse?(ox||bison?-.241:pig?-.086:-.12):racingHorse?-.404:cantering?-.138:-.164
      // The bison track stores the angle of the neck itself.
      neckAngle=mix(neckAngle,heavy?restAngle+.19+high:restAngle+tilt+high*H/span,strideGain)
      extension+=strideGain*.61*reach
      pitchHead=mix(pitchHead,(heavy?0:trotNow?-.081:-.128)+head,strideGain)
    }
    if(weight){
      // A long camelid neck needs less rotation for the same nose travel.
      const neutral=horse?mix(restAngle,.201,relaxed):cowWalk?neckAngle:restAngle
      const follow=weight*(1-.65*attention)*(1-alert)*(wool?.46:1)
      neckAngle=mix(neckAngle,neutral+faceTravel*H/span,follow)
      pitchHead+=follow*(.628*faceTravel-.21*pitch)
    }
    if(feed>0) {
      if(noseWork){
        pitchHead+=feed*root.pitch
        base.x+=H*feed*root.reach
      }
      const projected=(pig?.849:solid?.84:horse?1.031:.94)*H
      ground.point(x+c*projected,z+s*projected,time,tmp)
      const floor=tmp.sub(pose.position).dot(pose.up)
      if(ox||horse){
        // Draw the base of the neck out over the leading foreleg. The
        // poll needs horizontal clearance as well as a target height.
        base.x+=H*feed*((ox?.063:.052)+(pasture?(ox?.119:.375)*browse.reach:0))
        base.y-=H*feed*(ox?.067:.041)
        if(ox)pitchHead+=feed*.138
      }
      muzzle.subVectors(nose,head).applyAxisAngle(zAxis,pitchHead)
      const height=floor+H*((m.muzzleClearance??(pig?.057:bison?.081:.039))+
        (noseWork?.58*root.lift:pasture?.496*browse.lift:.012*sin(15*wave)))-muzzle.y-base.y
      const forward=ox?.305*H:horse?.348*H:0
      const stretch=max(1,abs(height)/(span*.962),sqrt(height*height+forward*forward)/span)
      const reach=min(ox?1.235:1.181,stretch)
      const angle=Math.asin(clamp(height/(span*reach),-.987,.989))
      neckAngle=mix(neckAngle,angle,feed)
      extension=mix(1,reach,feed)
    }
    if(lying){
      const blend=lying.weight
      neckAngle=mix(neckAngle,restAngle+lying.neck+.027*sin(wave*5+phase),blend)
      pitchHead=mix(pitchHead,lying.face+.019*sin(wave*3+phase),blend)
      scan=mix(scan,lying.turn+.12*scan,blend)
      // The dairy cow crops close to the grass before going down. A
      // buffalo has more nose beyond its poll, and a calf less neck.
      const reaching=cervid||horse
      if(lying.grazing>0||reaching){
        muzzle.subVectors(nose,head).applyAxisAngle(zAxis,pitchHead).applyAxisAngle(yAxis,scan)
        const reach=span*cos(neckAngle)
        const X=base.x+reach*cos(.63*scan)+muzzle.x,Z=base.z-reach*sin(.63*scan)+muzzle.z
        ground.point(x+c*X-s*Z,z+s*X+c*Z,time,tmp)
        const floor=tmp.sub(pose.position).dot(pose.up)
        const dy=floor+.092*H-muzzle.y-base.y
        const grazing=Math.asin(clamp(dy/span,-.935,.939))
        if(reaching)neckAngle=greater(neckAngle,mix(-1.5,grazing,smooth(0,.41,blend)),.071)
        else{
          const guide=mix(neckAngle,grazing,.758*lying.grazing)
          neckAngle=greater(guide,grazing-.044-.86*(1-lying.grazing),.092)
        }
      }
    }
    const tilt=neckAngle-restAngle
    const headLean=noseWork?root.bank:(.092*scan+.032*sin(5*wave+phase))*(1-suckle)
    let yawHead=scan
    const flex=noseWork?.37*root.bank-.52*root.lift:.024*feed*sin(wave*9)
    mane.subVectors(nape,neck).multiplyScalar(extension).applyAxisAngle(zAxis,tilt+flex).applyAxisAngle(yAxis,.472*scan).add(base)
    poll.subVectors(head,nape).multiplyScalar(extension).applyAxisAngle(zAxis,tilt-flex).applyAxisAngle(yAxis,.747*scan).add(mane)
    if(suckle>0&&frame.milkPoint){
      // The lips reach up to the dam from the flank. Solve along the
      // two cervical segments and retain a little flexion at the poll.
      const suck=milk.pull
      const height=frame.milkPoint.y+foot-rise-base.y
      const length=nose.distanceTo(head)
      let pitch=nursingPitch(height,span,length)+.026*(suck-.5)
      const turn=clamp(1.38*atan2(frame.milkPoint.z,frame.milkPoint.x-base.x),-.471,.471)
      yawHead=mix(scan,-turn,suckle)
      if(kneel){
        // A kneeling lamb pushes its chest under the ewe. Solve the
        // muzzle angle on the higher branch of the reach circle before
        // that push can telescope the neck into the shoulder.
        const x=frame.milkPoint.x-base.x,z=frame.milkPoint.z-base.z
        const y=height-H*(.018-.011*suck)
        const along=x*cos(yawHead)-z*sin(yawHead)
        const ratio=(x*x+y*y+z*z+length*length-(.896*span)**2)/(2*length*max(.001,hypot(along,y)))
        pitch=max(pitch,min(1.16,atan2(y,along)+Math.acos(clamp(ratio,-1,1))))
      }
      pitchHead=mix(pitchHead,pitch-atan2(nose.y-head.y,nose.x-head.x),suckle)
      muzzle.subVectors(nose,head).applyAxisAngle(zAxis,pitchHead).applyAxisAngle(yAxis,yawHead)
      target.copy(frame.milkPoint)
      target.y-=-foot+rise+H*(.018-.011*suck)
      target.sub(muzzle)
      const reach=target.distanceTo(base)
      if(reach>span*1.14)target.sub(base).setLength(span*1.14).add(base)
      poll.lerp(target,suckle)
      target.copy(base).lerp(poll,.498)
      target.y-=H*(.047+.017*suck)
      mane.lerp(target,suckle)
    }
    // A flexed neck retains its girth. Compress along the shaft only.
    const cervical=suckle?shaft:segment
    cervical(3,neck,nape,base,mane)
    cervical(11,nape,head,mane,poll)
    delta(4,head,poll,headLean,yawHead,pitchHead)
    skin[12].copy(skin[4])
    delta(13,nose,nose,0,.018*sin(23*wave),.124*flex).premultiply(skin[4])
    // A lateral grind closes under load and then returns with an opening
    // jaw. A short bolus pause breaks the mechanical metronome.
    const cropping=pasture&&horse
    const chewing=suckle?suckle*(.16+.42*milk.pull):ruminating?opening:
      feed*(cropping?clamp(horseBite(bitePhase,0)):pasture?clamp(jawMotion(bitePhase,ox||bison?0:wool?1:2)):.5+.5*cos(wave*(pig?37:18)))
    const grind=ruminating?(goat?.074:wool?.051:.038)*cross:cropping?.034*feed*horseBite(bitePhase,1):.028*chewing
    target.copy(jaw)
    if(cropping)target.x+=H*.008*feed*horseBite(bitePhase,2)
    if(ruminating){
      target.z+=H*.0047*cross
      target.x-=H*.0053*jawMotion(jawCycle,4)*(1-swallow)
    }
    delta(9,jaw,target,.021*cross,grind,-(ruminating?goat?.119:wool?.096:.085:.066)*chewing-.321*gape-.006).premultiply(skin[4])
    const blink=max(lying?.eyes??0,pulse(0,.162,mod(time+phase+.348,4)),pulse(0,.185,mod(time+phase+1.528,16/3)))
    for(let i=0;i<2;i++) {
      const side=i*2-1,listen=pulse(.068,.552,mod(time+phase+i*1.456,4))
      delta(5+i,ears[i],ears[i],side*(.08*sin(10*wave+i)+alert*.127-.228*air),
        side*(.47*listen-.39*alert-.271*feed)+.203*cos(wave*7+3.99*i),
        (noseWork?(i?root.near:root.far):pasture?.263*listen+.67*browse.ear*feed:listen*.414)-.114*alert+.473*air+.184*pace*Number(drive)).premultiply(skin[4])
      delta(7+i,eyes[i],eyes[i],0,0,0,size.set(1,1-.963*blink,1)).premultiply(skin[4])
    }
    const flick=pulse(.15,.691,mod(time+.62*phase,3.2))
    if(chain){
      target.copy(chain[0]).applyMatrix4(skin[0])
      // The dock rises before take-off so the last links clear the
      // ground as the haunches compress, even on a short pony.
      const fan=leap?smooth(-.421,-.134,jump)*(1-smooth(.039,.342,jump)):0
      const trailing=(drive?(cantering?.746:horse?1.061:.814):trotNow?.33:.111)*pace+
        .562*air+.411*hit+(horse?.578:.783)*fan
      for(let j=0;j<chain.length;j++){
        const id=j?33+j:10,f=j/(chain.length-1)
        const delay=.189*f
        const swish=pulse(.15,.691,mod(time+.62*phase-delay,3.2))
        const counter=pulse(.551,1.076,mod(time+.62*phase-delay,3.2))
        const roll=(.11+.283*f)*(sin(10*wave-1.837*f)*.49+pace*.536*cos(beat-1.12*f))+
          (.344+.539*f)*(swish-.622*counter)
        // The dock is restrained by the croup. Let the free hair catch
        // up over the next links instead of hinging the entire tail.
        const sweep=horse?.692+.347*smooth(.0,.646,f):1-.277*f
        let trail=(-.171*swish+.049*sin(beat-1.814*f)*pace-trailing*sweep-
          .233*alert)*(horse?1:.709)
        if(hurdle){
          // The recorded horse has a short tail. Pass the dock's upward
          // impulse down the longer locks with lag and increasing droop.
          const follow=clamp(clearance-.146*f)
          const swing=.001*readTrack(horseJump.body,follow,4)
          const carry=smooth(0,.224,follow)*smooth(1,.847,clearance)
          const dock=min(1.429,swing*(.683+.173*sin(f*PI)))
          trail=mix(trail,-dock+.397*f*f,carry)
        }
        delta(id,chain[j],target,roll,bend*(1-f),trail+.047*sin(wave*8-1.162*f))
        if(j+1<chain.length)target.copy(chain[j+1]).applyMatrix4(skin[id])
      }
    }else{
      target.copy(tail).applyMatrix4(skin[0])
      const liftTail=kneel*(1.015+.758*milk.tail)
      delta(10,tail,target,.13*sin(wave*10)+.469*flick,kneel*.38*sin(13*age),
        -.139*flick-(pig?.531:.26)*alert-.188*air-liftTail+(lying?.dock??0))
    }

    if(lying){
      lying.legs(time)
      return pose
    }
    // Sample both ends of a swing in the chart. The stance midpoint stays
    // fixed while the body travels, even on a turning path or moving ground.
    for(let i=0;i<4;i++) {
      const fore=i<2,sign=i%2?1:-1,id=18+i*4
      const [a,b,h,d]=parts[i],f=feet[i],contact=paws[i]
      const carpus=fore&&kneel?kneel+sign*.214*sin(PI*kneel):0
      const gaitPhase=mod(cycle-timing[i],1)
      const share=weight?(fore?foreShare:hindShare)*pace:0
      const limb=share?(fore?trace.front:trace.hind):null
      const duty=stride?stride.duty[i]:fore?frontContact:hindContact
      const spreadPrint=trotNow&&stride?trotSpace:pig&&fast?.047*H:
        riding&&young?(foal?.145:.094)*H:mode==='walk'&&cervid?.058*H:0
      const advance=(stride?H*stride.advance[i]:0)+spreadPrint*(fore?.578:-.422)
      const stroke=stride?.limbs[i]
      const station=time+(.5*duty-gaitPhase)*period
      const pin=pace>0&&!leap?path?.stance?.(i,gaitPhase,duty,station):null
      let roll=0,flex=0,planted=true,liftFoot=0,fold=0,free=0,yaw=0,tipRoll=0,swing=0
      let arc=0,arcTime=0
      const jointTrack=hurdle?(fore?horseJump.fore:horseJump.hind):null
      const flightPhase=hurdle?clamp(fore?(transfer+.794)/1.864:(transfer+.052)/1.674):0
      let reaching=0
      if(leap&&!path&&launchAt==null&&localClock>=TURN_END) {
        support(time,f,point,contact.up)
        local(K,point)
      } else if(pivoting) {
        // Three short steps per limb. At each end of the turn all four
        // anchors agree with the static pose, even for the longest jump.
        const lap=time-localClock,span=.551,stepTime=TURN_START+span*pivot[i]
        const q=(localClock-stepTime)/span,index=Math.floor(q)
        const at=index<=0?TURN_START:index>=3?TURN_END:stepTime+span*(index-.275)
        support(lap+at,f,point,contact.up)
        if(q>=0&&q<3&&q-index<.49) {
          const to=index===2?TURN_END:stepTime+span*(index+.725)
          const swing=(q-index)/.49,a=smooth(0,1,swing)
          support(lap+to,f,target,dir)
          point.lerp(target,a)
          contact.up.lerp(dir,a).normalize()
          fold=sin(swing*PI)**1.5
          liftFoot=H*.055*fold
          fold*=.28
          roll=-.24*fold
          planted=false
        } else if(q>=0&&q<3) {
          const to=index===2?TURN_END:stepTime+span*(index+.725)
          support(lap+to,f,point,contact.up)
        }
        local(K,point)
      } else if(leap) {
        const off=hurdle?(fore?-.726+.057*sign:-.026+.026*sign)*airtime:
          fore?mix(-.171+.012*sign,(-.628+.067*sign)*airtime,jumping):0
        const lag=fore?.024*(1+sign):(pig?.529:cervid?.483:camel?.382:.157)+.036*sign
        const land=airtime+(hurdle?(fore?.047*(1+sign):.472+.041*sign)*airtime:
          mix(fore?0:.131+.013*sign,lag*airtime,jumping))
        const part=clamp((jump-off)/(land-off))
        const lift=smooth(0,fore?.231:.181+.103*jumping,part),place=smooth(fore?.819:.759,1,part)
        const launchTime=time-jump
        support(launchTime-leadTime,f,point,contact.up)
        local(K,point)
        if(part>0&&part<1) {
          // A raised carpus still sits below the brisket. The hind legs trail
          // after lift-off, then swing beneath the pelvis before landing.
          const gather=pulse(.023,1.031,part),reach=smooth(.517+.025*sign,.949,part)
          const draw=smooth(.256+.039*sign,.801,part)
          const limb=a.y-foot
          fold=(fore?.89*gather:.51*lift*(1-draw))*(1-place)
          const extension=fore?mix(-.031,.461,reach):mix(-.608,.196,draw)
          const depth=fore?.867-.171*gather+.023*reach:.845-.133*pulse(.294,.901,part)
          A.copy(a).applyMatrix4(skin[fore?2:0])
          target.set((extension+.038*sign*gather)*limb,-depth*limb,sign*.012*H).add(A)
          if(jumpFit){
            const lane=fore?3:6
            const stride=readTrack(jumpGuide,skip,lane)*.001
            const depth=readTrack(jumpGuide,skip,lane+1)*.001
            target.x=mix(target.x,A.x+stride*(chest.x-hips.x)+sign*.036*H*gather,jumpFit)
            const below=pig?1-(1-depth)*(fore?.73:.719):cervid&&fore?.261+.739*depth:depth
            target.y=mix(target.y,A.y-limb*below,jumpFit)
            if(rocky&&fore){
              reaching=part
              const x=.001*track(kidReach,part,0)
              const y=.001*track(kidReach,part,1)
              target.x=mix(target.x,A.x+(chest.x-hips.x)*x+sign*.026*H*gather,rocky)
              target.y=mix(target.y,A.y-limb*y,rocky)
            }
          }
          if(jointTrack){
            const along=readTrack(jointTrack,flightPhase,0)+sign*readTrack(jointTrack,flightPhase,4)
            const below=readTrack(jointTrack,flightPhase,1)+sign*readTrack(jointTrack,flightPhase,5)
            // The camera resolves the shoe in profile. The deeper flank
            // on this rig needs room for the hock to pass behind the rump.
            const tuck=fore?0:smooth(.708,.414,below*.001)
            target.x=mix(target.x,A.x+(along*.001-.065*tuck)*H,hurdleFit)
            target.y=mix(target.y,A.y-limb*(below*.001+.069*tuck),hurdleFit)
          }
          K.lerp(target,lift)
          roll=fore?-.79*fold+.161*reach*(1-place):-.987*lift*(1-place)*(1-.743*draw)
          planted=false
          free=smooth(0,.055,min(land-jump,jump-off))
          if(jointTrack)roll=mix(roll,.001*readTrack(jointTrack,flightPhase,3),hurdleFit)*lift*(1-place)
          liftFoot=H*.011*(pulse(0,1,lift)+pulse(0,1,place))
        }
        if(part>=.699) {
          support(launchTime+airtime+brakeTime,f,point,contact.up)
          local(L,point)
          K.lerp(L,place)
        }
      } else if(pace>0) {
        support(station,f,point,contact.up,pin,advance)
        const begin=pin?.heading??direction(station)
        // Breakover rolls the heel clear before the hoof leaves the
        // ground. In a turn the toe also keeps its own planted heading.
        const end=(riding?fore?.638:.543:cowWalk?fore?.432:.399:(fore?.31:.422)*(drive?1.46:trotNow?1.19:1))*pace
        const release=smooth(duty*(riding?fore?.892:.929:drive?horse?fast?.704:.793:.84:.822),duty,gaitPhase)
        yaw=heading-begin
        roll=-end*release
        tipRoll=release>0?1:0
        if(release>0)planted=false
        if(gaitPhase>duty) {
          const t=(gaitPhase-duty)/(1-duty)
          const measured=cowWalk?fore?cattleStepF:cattleStepH:fore?horseStepF:horseStepH
          swing=riding||cowWalk?readTrack(measured,t,0)*.001:smooth(0,1,t)
          if(stroke)swing=mix(swing,.001*readTrack(stroke,t,0),strideGain)
          if(limb){
            // Convert relative hoof reach to progress between the two
            // prints. Ease the correction to zero at both contacts.
            const start=readPasture(limb,duty,leg.reach),span=limb[0][leg.reach]-start
            const x=readPasture(limb,gaitPhase,leg.reach)
            const p=t*(1-duty)+duty*clamp((x-start)/max(.14,span))
            swing=mix(swing,p,.637*share*sin(PI*t)**2)
          }
          const swingAngle=direction(station+period)-begin
          yaw-=swing*Math.atan2(sin(swingAngle),cos(swingAngle))
          tipRoll=1-smooth(.011,.413,t)
          support(station+period,f,target,dir,null,advance)
          point.lerp(target,swing)
          contact.up.lerp(dir,swing).normalize()
          flex=sin(t*PI)**1.493
          fold=flex*(1-.83*smooth(.28,.92,t))
          roll=roll*tipRoll+(fore?-.881:-1.043)*fold+.216*flex*smooth(.49,.8,t)
          const cattleRunNow=fast&&(ox||bison)
          const height=bouncy?.041:cattleRunNow?(fore?.182:.139):
            fast?fore?.268:.235:cantering?fore?.214:.174:trotNow?.131:.076
          // The pig's delayed toe clearance moves toward mid-swing as
          // cadence rises. Phase skew preserves both touchdown stations.
          const liftPhase=pig?t-(fast?.092:trotNow?.226:.486)*t*(1-t):t
          const clearance=pig?sin(PI*liftPhase)**1.493:flex
          liftFoot=H*height*clearance*(pig?.748:1)*pace+(bouncy?ballistic:0)
          if(riding||cowWalk) {
            tipRoll=1-smooth(.012,.311,t)
            roll=readTrack(measured,t,2)*.001*pace
            const under=(fore?.045:.046)*max(0,-sin(roll))
            const flightArc=readTrack(measured,t,1)*.001*(foal?1.281:type==='friesian'?1.18:type==='mule'?.91:1)
            liftFoot=H*max(under,flightArc)*pace*(1-tipRoll)
          }
          if(limb){
            // Camera roll biases both end heights. Transfer only the
            // rise above the chord in free swing.
            const baseline=mix(readPasture(limb,duty,leg.clearance),limb[0][leg.clearance],t)
            const dy=readPasture(limb,gaitPhase,leg.clearance)-baseline
            const lift=.108*Math.tanh(max(0,dy)/.118)
            liftFoot+=H*share*lift*flex*(1-tipRoll)*.572
          }
          if(bounding){
            const curve=fore?roeFore:roeHind
            arcTime=t
            arc=smooth(0,.271,t)*smooth(1,.739,t)*boundWeight
            // Depth below the shoulder falls as the carpus folds.
            // Retain room for unseen grass and for the rotating toe.
            const depth=.001*track(curve,t,1)
            const groundLift=max(.049,.15+.858*(.472-depth))*H
            liftFoot=mix(liftFoot,groundLift,.706*arc)
          }else if(run){
            const curve=fore?run.fore:run.hind
            arcTime=t
            arc=smooth(0,.204,t)*smooth(1,.786,t)*guidePower
            const floor=H*.055*abs(sin(roll))
            // The long white markings reach well above the actual toes
            // in the grainy calf film. Scale that upper envelope to
            // the exposed shank so the wrist stays below the brisket.
            const gain=cattleRunNow?(bison?.418:fore?.543:.561):pig?.716:collected?.821:1
            liftFoot=mix(liftFoot,max(floor,gain*.001*H*track(curve,t,1)),.782*arc)
            // Clear the other heel during the very first part of the
            // fold, before the free hock can widen the landing track.
            if(fore&&run===ovineRun)liftFoot+=H*.018*pace*pulse(.0,.326,t)
          }else if(stroke){
            arcTime=t
            arc=smooth(0,.176,t)*smooth(1,.839,t)*strideGain
            roll=mix(roll,readTrack(stroke,t,2)*.001,arc)
            const clear=max(.051*abs(sin(roll)),.001*readTrack(stroke,t,1))
            liftFoot=mix(liftFoot,clear*H,arc)
          }
          if(bouncy){fold*=.174;roll*=.341}
          planted=false
        }
        local(K,point)
      } else {
        let rest=browsing&&!path?brace[i]:f
        if(suckle){
          // A foal takes one short step under the shoulder. A kid sets
          // its hocks behind the hips. The lamb lowers onto the carpi,
          // keeping each folded hoof clear below the abdomen.
          const step=horse&&i===0?smooth(1.284,1.606,age)*suckle:
            goat&&!fore?suckle:carpus
          if(step){
            rest=tmp.copy(f)
            if(kneel){
              rest.x-=.206*H*step
              rest.z+=sign*.023*H*step
              roll=-1.98*step
              liftFoot=H*(.095*step+.037*sin(PI*step))
            }else{
              rest.x+=H*step*(fore?.115:sign>0?-.099:-.129)
              liftFoot=.051*H*sin(PI*step)
            }
            planted=step===1&&!kneel
          }
        }
        support(time,rest,point,contact.up)
        local(K,point)
      }
      K.y+=liftFoot
      if(!planted&&!tipRoll) {
        // A rolled toe needs clearance above the terrain between contacts.
        ground.point(x+c*K.x-s*K.z,z+s*K.x+c*K.z,time,anchor)
        const low=anchor.sub(pose.position).dot(pose.up)+H*.058*abs(sin(roll))
        K.y=max(K.y,low)
      }
      if(swing>0) {
        // A straight chord between ground contacts cuts into the turn.
        // Steer only the airborne hoof beneath its own hip. The world
        // stations and their tangents stay intact at either end.
        const lateral=smooth(0,.134,swing)*smooth(1,.866,swing)
        const outward=!fore&&isFawn?.071:!fore&&foal?.054:fore?.011:.018
        // Let the carpus fold inside the hock before the hindlimb
        // recovers. Both corrections vanish before ground contact.
        const freePhase=(gaitPhase-duty)/(1-duty)
        const inside=fore&&!horse?H*(cervid?.038:wool?.055:pig&&fast?.057:.031)*
          smooth(0,.134,freePhase)*smooth(.651,.193,freePhase)*pace:0
        K.z=mix(K.z,f.z+sign*H*outward*flex,lateral)-sign*inside
        if((!horse||!riding||young)&&!fore){
          // A gathered gallop brings the two shoes close enough to
          // overlap in profile. Only the free hind foot can move out.
          local(L,paws[i-2].position)
          const side=sign*(K.z-L.z)
          const near=horse?smooth(.317,.092,abs(K.x-L.x)/H)*smooth(.323,.119,abs(K.y-L.y)/H):
            smooth(.437,.109,abs(K.x-L.x)/H)*smooth(.35,.113,abs(K.y-L.y)/H)
          const passage=horse?smooth(0,.204,freePhase)*smooth(1,.876,freePhase):
            smooth(0,.211,freePhase)*smooth(1,.882,freePhase)
          K.z+=sign*clamp((horse?2.35:2.656)*shoe-side,0,.137*H)*near*pace*passage
        }
        if(bouncy){
          const reach=H*.000782*readTrack(stotProfile,step,fore?3:4,true)
          const steer=smooth(0,.29,freePhase)*smooth(1,.719,freePhase)
          K.x=mix(K.x,f.x+reach,.871*pace*steer)
        }
        if(arc>0&&!stroke){
          if(bounding){
            const ref=fore?neck.x:hips.x
            const along=.001*track(fore?roeFore:roeHind,arcTime,0)
            K.x=mix(K.x,ref+(neck.x-hips.x)*along,.729*arc)
          }else if(run){
            const projection=run===ovineRun||deerTrot?chest.x-hips.x:H
            const along=track(fore?run.fore:run.hind,arcTime,0)*.001
            // A forward-folded calf hock can otherwise push the
            // stifle through the flank on a broad adult build.
            if(!fore&&(ox||bison)){
              const guided=hips.x+H*(along<=.321?along:.321+.056*(1-Math.exp((.321-along)/.056)))
              K.x=mix(K.x,guided,.837*arc)
            }else
              K.x=mix(K.x,(deerTrot?f.x:fore?chest.x:hips.x)+projection*along,(pig&&fore?.536:.697)*arc)
          }
        }
      }
      const n=relative(dir,contact.up)
      const slopeX=atan2(n.z,n.y),slopeZ=-atan2(n.x,n.y)
      if(tipRoll){
        // Blend the sole-centred target into a rotation about the
        // world-space toe. This also follows a curved moving surface.
        support(station,toes[i],target,null,pin,advance)
        local(L,target)
        delta(id+3,toes[i],L,slopeX,yaw,slopeZ+roll)
        u.copy(f).applyMatrix4(skin[id+3])
        support(station,f,target,null,pin,advance)
        local(L,target)
        K.addScaledVector(u.sub(L),tipRoll)
      }
      delta(id+3,f,K,slopeX,yaw,slopeZ+roll)
      D.copy(d).applyMatrix4(skin[id+3])
      // The hoof's orientation follows the soil. Flex the pastern about
      // its base independently of that contact, especially when loaded.
      if(m.coronet&&pace>0){
        const rest=atan2(f.x-d.x,d.y-f.y)
        let angle
        if(riding){
          const observed=readTrack(fore?horseFore:horseHind,gaitPhase,5,true)*.001
          angle=clamp(((observed-rest)*pace-roll)*1.448,-.887,.937)
        }else{
          // Ease into loading and onto the toe. The pastern must not
          // change angles at the switch from sole to toe support.
          if(leap)angle=0
          else {
            const u=clamp(gaitPhase/duty)
            const load=sin(PI*u)**1.813
            angle=pace*(.273*load-.117*smooth(.53,1,u)*(u<1?1:tipRoll)+.389*fold)
          }
        }
        tmp.copy(f).lerp(d,m.coronet/(d.y-f.y))
        D.copy(d).sub(tmp).applyAxisAngle(zAxis,angle).add(tmp).applyMatrix4(skin[id+3])
      }
      A.copy(a).applyMatrix4(skin[fore?2:0])
      const reach=a.distanceTo(b)+b.distanceTo(h),lower=h.distanceTo(d)
      // During a stot the feet hang below a bowed back. Open the knee
      // and the hock up to the individual chain's reach, easing out in
      // time to meet the next print on the actual terrain.
      const stiff=bouncy?smooth(.27,.463,step)*smooth(1,.773,step)*pace:0
      if(stiff&&swing>0){
        const span=(reach+lower)*(fore?.996:.957)
        const height=sqrt(max(0,span*span-(A.x-D.x)**2-(A.z-D.z)**2))
        ground.point(x+c*K.x-s*K.z,z+s*K.x+c*K.z,time,anchor)
        const space=K.y-anchor.sub(pose.position).dot(pose.up)-H*.062*abs(sin(roll))
        const drop=max(0,min(space,height+D.y-A.y))*stiff
        K.y-=drop
        D.y-=drop
        delta(id+3,f,K,slopeX,yaw,slopeZ+roll)
      }
      const load=clamp((D.x-d.x)/H,-.42,.42)
      // In a walk the observed shoulder blade travels before the elbow.
      // Use the fitted joint track to move the socket over the loaded
      // foot and steer the cannon, leaving terrain contact authoritative.
      const reachPhase=mod(cycle-timing[i],1)*TAU
      if(riding){
        const curve=fore?horseFore:horseHind
        const reachX=readTrack(curve,gaitPhase,0,true)*.001
        const reachY=readTrack(curve,gaitPhase,1,true)*.001
        const share=pace*(foal?.819:.947)
        A.x=mix(A.x,a.x+reachX*H,share)
        A.y=mix(A.y,a.y+reachY*H-rise,share)
        A.z+=sign*H*(fore?.014:.009)*fold
      }else{
        const slide=fore?horse?(hurdle?.158:.244):.216:.076
        A.x+=H*load*slide
        A.y+=H*pace*(fore?.018:.009)*sin(reachPhase-2.27)
        A.z+=sign*H*(fore?.01:.008)*fold
      }
      if(limb){
        // The socket follows the upper limb above the planted toe.
        const tilt=readPasture(limb,gaitPhase,leg.upperAngle)-readPasture(limb,duty*.5,leg.upperAngle)
        A.x+=H*share*(fore?.041:.022)*Math.tanh(tilt*1.72)
      }
      if(free>0) {
        // A ballistic torso can be well above the landing pad. Until the
        // hoof reaches it, keep the wrist within the free limb's reach.
        const span=reach+lower-H*.009,distance=D.distanceTo(A)
        // Ease into the reach limit, otherwise the extending carpus
        // changes speed abruptly when the cannon lines up for landing.
        const margin=hurdle?.051*H:pig?.039*H:cervid||camel?.05*H:0,extra=distance-span+margin
        if(extra>0){
          const excess=margin?extra-margin*(1-Math.exp(-extra/margin)):extra
          target.subVectors(A,D).multiplyScalar(free*excess/distance)
          D.add(target)
          K.add(target)
          delta(id+3,f,K,slopeX,0,slopeZ+roll)
        }
      }
      let angle=atan2(h.x-d.x,h.y-d.y)+(fore?1.09:-.83)*fold-(fore?1.748:.991)*load
      if(carpus)angle=mix(angle,1.938,carpus)
      if(!fore&&thrust)angle+=.331*jumping*thrust*(1-free)
      if(free&&jointTrack){
        const measured=.001*readTrack(jointTrack,flightPhase,2)
        angle=mix(angle,measured,.914*free*hurdleFit)
      }
      if(free&&jumpFit){
        const measured=.001*readTrack(jumpGuide,skip,fore?5:8)
        angle=mix(angle,measured,.791*free*jumpFit)
        if(reaching)angle=mix(angle,.001*track(kidReach,reaching,2),free*rocky)
      }
      if(riding) angle=mix(angle,readTrack(fore?horseFore:horseHind,gaitPhase,4,true)*.001,pace)
      if(cowWalk){
        // The IMU zero is midstance. A standing cow's rear cannon is
        // raked forward. Lead the measured retraction a little where
        // straightening of the arm would otherwise absorb the peak.
        const arc=readTrack(cattleCannon,gaitPhase,fore?0:1,true)*.001
        const reach=fore?.139*pulse(.602,.856,gaitPhase):.044*pulse(.498,.795,gaitPhase)
        angle=mix(angle,(fore?-.008:-.086)+arc+reach,pace)
      }
      if(limb){
        // The solver measures upwards from the hoof. Reverse the
        // direction of the distal angle relative to midstance.
        const mid=readPasture(limb,.5*duty,leg.lowerAngle)
        const drift=mid-readPasture(limb,gaitPhase,leg.lowerAngle)
        const targetAngle=atan2(h.x-d.x,h.y-d.y)+.647*Math.tanh(drift/.712)
        angle=mix(angle,targetAngle,share*(fore?.72:.607))
      }
      if(arc>0)angle=run?mix(angle,.001*track(fore?run.fore:run.hind,arcTime,2),.738*arc):
        bounding?mix(angle,.001*track(fore?roeFore:roeHind,arcTime,2),.772*arc):
        mix(angle,.001*readTrack(stroke,arcTime,3),arc)
      if(stiff)angle=mix(angle,atan2(A.x-D.x,A.y-D.y),stiff*(fore?.791:.439))
      C.set(sin(angle)*lower,cos(angle)*lower,h.z-d.z).add(D)
      if(riding){
        // The elbow / stifle was visible even when the lower leg passed
        // behind its partner. Guide the carpus / hock from both ends of
        // the chain and retain the original lengths after retargeting.
        const curve=fore?horseFore:horseHind
        target.copy(b)
        target.x+=H*.001*readTrack(curve,gaitPhase,2,true)
        target.y+=H*.001*readTrack(curve,gaitPhase,3,true)-rise
        target.sub(A).setLength(a.distanceTo(b)).add(A)
        elbow(b,h,d,target,D,tmp,!fore,sign,0,false,true)
        const ready=smooth(1.039,.924,D.distanceTo(target)/(lower+h.distanceTo(b)))
        const mixIn=pace*ready*(fore?.217:.532)
        C.lerp(tmp,mixIn).sub(D).setLength(lower).add(D)
      }
      extend(A,C,D,reach,lower)
      elbow(a,b,h,A,C,B,fore,sign,.19,false,true)
      // Bound the stifle arc in the torso frame. A high knee is
      // resolved by folding the hock to keep the knee inside the flank.
      // Preserve the length of the cannon.
      if(!fore&&!racingHorse&&!riding&&!cowWalk&&(jumpFit||hurdleFit||drive||trotNow||mode==='walk')){
        const thigh=a.distanceTo(b),swingMax=horse?.876:pig?.912:.9
        const reachAngle=atan2(B.x-A.x,A.y-B.y)
        const angle=clamp(reachAngle,hurdle?.098-.563*free:.098,swingMax)
        const limit=smooth(0,.27,abs(angle-reachAngle))
        if(limit>0){
          const z=B.z-A.z,flat=sqrt(max(0,thigh*thigh-z*z))
          target.set(flat*sin(angle),-flat*cos(angle),z).add(A)
          elbow(b,h,d,target,D,tmp,true,sign,0,false,true)
          const prepared=1-smooth(.796,.987,D.distanceTo(target)/(lower+h.distanceTo(b)))
          if(tmp.y>D.y&&prepared>0){
            C.lerp(tmp,prepared*limit*smooth(0,.116*H,tmp.y-D.y)).sub(D).setLength(lower).add(D)
            elbow(a,b,h,A,C,B,fore,sign,.19,false,true)
          }
        }
      }
      // The scapula glides under the withers. A separate, less mobile
      // hamstring volume carries the same movement into the rump.
      u.copy(a).applyMatrix4(skin[fore?2:0])
      u.lerp(A,fore?.846:.661)
      u.y+=H*(fore?.017:.01)*fold
      delta(14+i,a,u,fore?diagonal?-.337*rock:-rock:rock,fore?-bend:bend,
        pitch*.826+(fore?.55:.264)*load+(fore?chestTilt:.56*tuck+tuckUnder))
      segment(id,a,b,A,B)
      segment(id+1,b,h,B,C)
      segment(id+2,h,d,C,D)
      contact.planted=planted
      contact.toeDown=planted||tipRoll>0&&gaitPhase<=duty
      target.copy(toes[i]).applyMatrix4(skin[id+3])
      offset(contact.toe,pose,target.x,target.y,target.z)
      offset(contact.position,pose,K.x,K.y,K.z)
    }
    if(mode==='roll'||mode==='wallow')bathe(mode==='wallow',frame.actionTime,frame.actionRemaining)
    return pose
  }
}
