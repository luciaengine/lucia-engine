import { Vector3 } from 'three'
import { hoofBreed } from './hoof-breeds.js'
import { pastureRest, restTempo } from './wildlife-gaits.js'
import { clamp, mod, offset, smooth } from './frame.js'
import { readTrack } from './stride-tracks.js'
import { greater } from './joints.js'

const {sin,cos,sqrt,atan2,max,min,asin,PI}=Math
const mix=(a,b,t)=>a+(b-a)*t

// Wageningen, 25 Hz. Fourth-frame intervals. Separate descent and
// ascent, including the pause on the carpi and the small second dip.
// The first two channels are fractions of the available sacral and
// thoracic travel. The remaining channels steer translation and pitch
// of the neck and head. See docs/MOTION.md for views and inferred parts.
const lie=[
  [0,0,0,-936,-498], [0,0,24,-947,-515], [0,0,67,-898,-485],
  [0,49,116,-824,-421], [0,58,162,-837,-429], [18,61,239,-879,-448],
  [35,119,284,-831,-457], [31,128,349,-849,-447], [18,164,407,-791,-403],
  [9,272,474,-694,-363], [18,423,522,-653,-347], [35,553,554,-596,-291],
  [88,718,574,-552,-246], [140,754,606,-509,-227], [193,758,641,-498,-208],
  [263,819,685,-465,-213], [439,851,755,-444,-198], [632,881,848,-383,-173],
  [912,937,924,-288,-149], [1000,971,980,-134,-124], [1000,991,996,7,-90],
  [1000,1000,1000,103,-63], [1000,1000,1000,132,-48]
]
const rise=[
  [1000,1000,1000,132,-48], [1000,975,1011,144,-74], [1000,843,1043,83,-115],
  [1000,757,1043,62,-57], [975,657,983,-26,21], [924,643,839,-216,56],
  [797,700,717,-335,29], [570,686,642,-282,66], [367,686,623,-249,104],
  [228,671,623,-207,66], [101,629,623,-188,17], [25,600,632,-159,-68],
  [0,557,642,-164,-109], [0,529,670,-139,-129], [0,514,698,-108,-139],
  [0,457,717,-151,-36], [0,414,698,-103,41], [0,343,632,-29,107],
  [13,229,557,-39,124], [25,129,491,-91,64], [25,57,406,-118,23],
  [51,14,349,-129,-34], [57,0,311,-127,-55], [42,0,236,-105,-57],
  [38,8,170,-98,-49], [21,0,123,-68,-35], [4,0,75,-44,-13],
  [0,0,38,-27,-6], [0,0,0,0,0]
]

// Vertical room below the pelvis and brisket, and carpal padding,
// in thousandths of wither height. Measured on the weighted coat,
// including the udder. Do not transfer a dairy calf’s clearance to a Highland cow.
const travel={
  holstein:[377,463,31],fleck:[322,418,32],highland:[181,277,36],
  bull:[315,287,39],'dairy-calf':[502,493,29],buffalo:[253,302,39],
  swiss:[336,429,32],angus:[287,338,37],galloway:[255,302,38],
  limousin:[347,392,33],jersey:[382,459,29],'fleck-calf':[516,510,29],
  'highland-calf':[413,398,30],'buffalo-calf':[488,474,31],
  sheep:[316,353,33],'wool-ram':[344,316,37],lamb:[428,402,32],
  heath:[355,378,31],merino:[279,316,36],blackhead:[315,348,34],
  shorn:[393,453,32],dairy:[401,477,30],billy:[404,419,34],
  kid:[505,544,30],pygmy:[294,371,39],'boer-goat':[339,418,37],
  'alpine-goat':[430,505,30],alpaca:[406,425,32],llama:[428,448,30],
  'alpaca-cria':[524,525,29],'llama-cria':[542,554,28],
  sow:[326,287,40],boar:[331,296,40],piglet:[403,388,37],
  mangalica:[282,248,43],vietnamese:[170,142,47],'miniature-pig':[282,247,40],
  'wild-boar':[351,288,42],'wild-sow':[375,330,41],'boar-piglet':[399,339,39],
  stag:[560,516,25],hind:[582,551,25],calf:[605,580,26],
  roe:[603,573,25],doe:[601,576,25],fawn:[621,604,26],
  fallow:[558,521,25],dama:[583,554,25],sika:[541,503,25],
  elk:[571,553,25],caribou:[520,459,28],
  bay:[487,487,32],grey:[500,502,32],draft:[430,424,37],
  pony:[402,393,35],foal:[608,622,31],donkey:[473,471,31],
  haflinger:[453,449,35],friesian:[470,468,33],mule:[522,510,31],
  'donkey-foal':[585,597,31],'pony-foal':[555,555,32]
}

// Efrem Efre, 25 Hz. Frames 246–338, every fourth frame.
// A separate back contour helps where the coat hides the sacrum.
// The two extra channels describe the tail and the turn of the head.
const goatLie=[
  [0,0,0,-937,-147,1764,-34],[10,29,19,-966,-172,1732,-107],[14,48,29,-983,-197,1625,-266],
  [32,48,55,-995,-200,1449,-427],[53,91,135,-890,-165,1522,-512],[95,126,245,-798,-136,1609,-523],
  [130,139,328,-767,-116,1483,-445],[147,169,365,-743,-105,1496,-391],[171,224,369,-687,-97,1250,-327],
  [205,313,332,-604,-85,1046,-254],[244,422,295,-471,-65,773,-291],[304,498,292,-447,-102,649,-348],
  [424,561,379,-491,-178,569,-398],[596,675,509,-430,-201,538,-440],[776,806,686,-231,-157,461,-451],
  [882,868,804,-84,-104,543,-414],[962,884,881,-46,-74,653,-403],[1000,893,954,-21,-44,867,-432],
  [1000,895,999,5,-5,943,-418],[1000,898,1006,63,48,919,-405],[1000,896,983,115,57,918,-429],
  [995,927,974,105,57,887,-442],[996,983,991,95,22,876,-438],[1000,1000,1000,132,-48,879,-413]
]
// Zoo Augsburg, 25 Hz. Frames 148–200 then a return to the
// upright neck instead of continuing onto the side to dust bathe.
const alpacaLie=[
  [0,0,0,-391,-63],[0,28,10,-300,-9],[0,5,13,-230,73],
  [50,126,99,-177,-50],[152,395,271,-107,-41],[142,569,357,-219,-88],
  [141,728,407,-341,-190],[215,797,441,-497,-206],[432,912,588,-722,-146],
  [707,932,751,-951,-212],[796,851,788,-925,-240],[841,893,869,-824,-245],
  [900,900,933,-829,-216],[988,971,1000,-825,-201],[1000,995,1000,-741,-127],
  [1000,1000,1000,-538,-65],[1000,1000,1000,-204,-46],[1000,1000,1000,-11,-62],
  [1000,1000,1000,82,-34]
]
// Ira Lem, 29.97 Hz. Frames 326–398 and a brief exit to neutral.
const llamaRise=[
  [1000,1000,1000,82,-34],[927,1000,939,-9,126],[871,947,863,-100,222],
  [843,885,805,-182,211],[820,795,704,-291,181],[780,640,568,-461,110],
  [700,547,447,-614,95],[619,583,347,-651,94],[496,592,271,-595,92],
  [338,535,217,-499,110],[219,489,183,-392,123],[137,423,160,-304,137],
  [74,336,147,-265,133],[45,258,140,-274,136],[27,173,117,-307,114],
  [22,111,74,-333,99],[32,59,52,-350,117],[18,22,32,-375,100],
  [0,0,0,-384,76],[0,0,0,-227,-24],[0,0,0,-42,0],
  [0,0,0,0,0]
]

// Channels are indexed by actual trial time. Each pair marks release
// and transfer of support for one foot, far fore, near fore, far hind,
// near hind. A carpus can support the chest while the hoof is folded.
const cattle={
  down:lie,up:rise,lead:.94,...pastureRest.bull,
  fold:[.136,1.404,1.412,1.891,-.168,.313,.361,.795],
  stand:[2.79,3.425,2.04,2.68,3.184,3.578,3.873,4.391]
}
const caprine={
  down:goatLie,up:rise,lead:.793,...pastureRest['billy-goat'],
  fold:[.72,1.247,1.491,1.797,.054,.422,.628,1.013],
  stand:[1.417,1.743,1.032,1.348,1.593,1.816,1.957,2.211]
}
const ovine={...caprine,...pastureRest.ram}
const camelid={
  down:alpacaLie,up:llamaRise,lead:.469,...pastureRest.alpaca,
  fold:[.254,.739,.783,1.244,-.201,.237,.334,.753],
  stand:[1.617,2.146,1.192,1.456,1.156,1.491,1.595,1.974]
}
// USDA pasture sequence. Frames 7468–7555 at 30000/1001 fps,
// every third frame and a short return to the resting head position.
// The last column follows the turn of the snout.
const pigRise=[
  [1000,1000,1000,-86,-77,96],[1000,989,1000,-78,-72,100],[1000,945,1000,-72,-80,110],
  [1000,906,995,34,12,137],[1000,883,959,63,36,199],[1000,872,890,6,-13,261],
  [1000,868,839,-24,-39,325],[1000,846,865,109,77,376],[996,806,919,248,197,409],
  [992,773,922,278,223,382],[998,780,897,255,203,340],[993,767,810,277,222,243],
  [980,697,708,351,290,168],[971,553,613,377,326,109],[980,370,509,330,271,54],
  [990,215,403,229,181,36],[998,121,318,165,125,39],[994,57,252,57,31,56],
  [961,15,182,-115,-118,79],[804,9,85,-320,-296,116],[551,46,33,-450,-408,159],
  [419,46,49,-349,-320,169],[418,8,67,-211,-201,166],[378,11,41,-181,-175,210],
  [251,80,40,-191,-184,291],[103,164,65,-140,-139,277],[19,170,69,-18,-34,238],
  [1,184,55,136,99,188],[0,120,9,74,47,119],[0,73,0,-38,-53,77],
  [0,28,0,-32,-28,43],[0,6,0,-11,-7,14],[0,0,0,0,0,0]
]
// Stabilized side view, 60 Hz, frames 84-184 of a pig that lies down
// while it is rubbed. It supplies the order and the shape: the shoulder
// drops onto the carpi, pauses, and the croup follows. The interval is
// stretched for voluntary rest, with the longer kneeling phase from
// Mumm et al. (2020). Neck and snout channels are inferred.
const pigLie=[
  [0,0,0,0,0,0],[0,12,24,-61,-73,71],[4,71,66,-117,-128,119],
  [11,214,118,-97,-88,128],[23,391,169,-42,-31,116],[41,489,214,3,8,101],
  [68,537,262,21,29,89],[104,571,313,29,38,74],[163,604,367,37,46,61],
  [251,641,431,42,49,52],[367,692,511,45,47,47],[493,751,603,44,41,46],
  [631,816,702,39,34,51],[768,883,801,27,21,61],[879,938,887,6,1,72],
  [953,976,951,-28,-29,83],[991,995,988,-62,-58,91],[1000,1000,1000,-86,-77,96]
]
const porcine={
  down:pigLie,up:pigRise,lead:.428,...pastureRest.pig,
  fold:[.284,.793,.846,1.397,2.063,2.571,2.718,3.264],
  stand:[.762,1.098,1.174,1.574,1.413,1.738,2.034,2.455]
}
// Bui My, red deer, trail camera, 30 Hz. Frames 340–436, every fourth.
// The shoulder drops in two stages, one for each carpus, before the
// croup follows. Shoulder and eye are traced, the croup is estimated.
// The kneeling shoulder is raised so the pelvis can stay over the hocks.
const deerLie=[
  [0,0,0,-800,-60], [2,35,48,-867,-77], [4,95,95,-890,-93], [6,215,142,-870,-110],
  [9,400,190,-823,-133], [11,545,245,-820,-156], [13,575,300,-860,-179], [15,575,343,-807,-196],
  [40,630,387,-733,-207], [62,745,430,-640,-218], [85,810,473,-747,-229],
  [125,825,517,-860,-240], [165,833,560,-980,-235], [218,842,617,-1033,-230],
  [270,850,673,-1058,-225], [385,870,730,-1055,-220], [560,890,787,-1052,-198],
  [720,920,843,-1017,-175], [870,950,900,-950,-152], [960,975,950,-843,-130],
  [1000,1000,1000,-713,-114], [1000,1000,1000,-560,-97], [1000,1000,1000,-313,-81],
  [1000,1000,1000,-83,-64], [1000,1000,1000,132,-48]
]
// Inferred descent. The horse gathers its hind feet, sinks onto both
// carpi and drops the croup soon after.
const horseLie=[
  [0,0,0,-1010,-260], [18,14,27,-1007,-252], [36,27,54,-1003,-243], [63,65,81,-998,-235],
  [92,110,108,-944,-226], [126,190,155,-890,-218], [164,298,218,-835,-209],
  [208,425,281,-772,-198], [262,546,352,-709,-186], [339,621,449,-677,-174],
  [440,673,546,-650,-163], [602,732,643,-623,-151], [754,801,732,-563,-135],
  [892,875,813,-499,-117], [957,934,894,-435,-100], [992,978,965,-324,-82],
  [1000,995,992,-209,-65], [1000,1000,1000,-94,-52], [1000,1000,1000,-41,-42],
  [1000,1000,1000,9,-31], [1000,1000,1000,60,-20]
]
// Hanging With Horses, “Bob”, 30 Hz. Both shoes are braced ahead of the
// chest before it lifts. One quick push raises the pelvis. Intervals
// of 0.1 s with the lead-in, neck and hidden feet inferred.
const horseRise=[
  [1000,1000,1000,60,-20], [1000,1000,1000,40,-28], [1000,1000,1000,20,-36],
  [1000,1000,1000,-50,-44], [1000,1000,1000,-120,-52], [1000,1000,1000,-190,-60],
  [1000,1000,1000,-225,-53], [1000,1000,1000,-260,-47], [1000,970,975,-205,-40],
  [1000,940,950,-150,-7], [1000,865,925,-60,27], [1000,790,900,30,60], [1000,700,850,50,53],
  [992,610,800,70,47], [985,515,750,-10,40], [940,420,700,-90,10], [830,327,600,-215,-20],
  [660,235,500,-340,-50], [470,172,400,-375,-80], [300,110,317,-410,-70], [170,72,233,-345,-60],
  [80,35,150,-280,-50], [25,17,107,-200,-40], [0,0,63,-120,-30], [0,0,20,-80,-20],
  [0,0,10,-40,-10], [0,0,0,0,0]
]
const cervine={
  down:deerLie,up:rise,lead:.533,...pastureRest['red-deer'],
  fold:[.27,.67,.87,1.27,1.58,1.99,2,2.43],
  stand:[1.509,1.856,1.099,1.436,1.696,1.934,2.084,2.355]
}
const equine={
  down:horseLie,up:horseRise,lead:.63,...pastureRest.horse,
  fold:[.33,.83,.84,1.3,-.23,.12,.13,.49],
  stand:[.32,.76,.93,1.39,1.13,1.39,1.4,1.66]
}
const byFamily={cattle,sheep:ovine,goat:caprine,camelid,pig:porcine,equine,deer:cervine}

export function makeRepose({m,key,cervid,pose,feet,toes,parts,hips,chest,spine,chain,solve,support,local,relative}){
  const {height:H,type}=m,fit=travel[key]??travel[type]
  if(!fit)return null
  const {delta,shaft,elbow,extend}=solve
  const {skin,paws}=pose
  const breed=hoofBreed(type),track=byFamily[cervid?'deer':breed.family]??cattle
  const pig=track===porcine,young=breed.young||cervid&&(type==='calf'||type==='fawn')
  const {upTime,downTime,lead}=track
  const tempo=restTempo(track,young)
  const A=new Vector3(),B=A.clone(),C=A.clone(),D=A.clone(),K=A.clone(),point=A.clone(),tmp=A.clone()
  const bodyLength=chest.x-hips.x
  const headDrop=key==='boar-piglet'?.255:young?.166:type==='vietnamese'?.183:
    key==='wild-boar'||key==='wild-sow'?.091:type==='miniature-pig'?.069:type==='mangalica'?.033:0
  const slide=min((pig?.271:.466)*H,.583*bodyLength)
  const wrist=fit[2]*.001*H
  const posture={eyes:0,neck:0,face:0,weight:0,grazing:0,turn:0,dock:0,legs}
  let back,front,clock,up,phase,weight,roll,lean
  function move(age,left){
    const scale=clamp((age+left-.51)/((upTime+downTime)*tempo),.572,1)*tempo
    up=left<=upTime*scale
    clock=up?upTime-left/scale:age/scale-lead
    phase=clamp(clock/(up?upTime:downTime-lead))
    const curve=up?track.up:track.down
    back=clamp(.001*readTrack(curve,phase,0))
    // The short rise has more pelvic travel per second. Spread the
    // main push over the adjacent phases while both wrists support it.
    if(up&&(track===caprine||track===ovine||track===cervine)&&phase<.5){
      const blend=.265*(1-smooth(.393,.5,phase))
      const sides=readTrack(curve,max(phase-.079,0),0)+readTrack(curve,phase+.079,0)
      back=clamp(back+blend*(.001*sides-2*back))
    }
    front=clamp(.001*readTrack(curve,phase,1))
    weight=up?1-smooth(upTime-.43,upTime,clock):smooth(-lead,-.082,clock)
    if(weight<=0)return null
    const retreat=slide*(pig?.536*.001*readTrack(curve,phase,2)+.464*back:.001*readTrack(curve,phase,2))
    const beats=up?track.stand:track.fold
    const lock=up?1-smooth(.002,.1295*upTime,clock):smooth(.799,.977,phase)
    const sway=up?.052*sin(PI*smooth(beats[2]-.16,beats[3]+.106,clock))-.036*sin(PI*smooth(beats[0]+.08,beats[1]+.047,clock)):
      .046*sin(PI*smooth(beats[0]-.073,beats[1]-.068,clock))-.043*sin(PI*smooth(beats[2]-.149,beats[3]+.052,clock))
    const hipDrop=H*fit[0]*.001*back,ribDrop=H*fit[1]*.001*front
    const bend=.117*H*front*(1-front)
    const pitch=asin(clamp((hipDrop-ribDrop-bend)/bodyLength,-.74,.74))
    const shorten=.5*bodyLength*(1-cos(pitch))
    lean=pitch
    roll=.049*lock+sway
    A.copy(hips).applyMatrix4(skin[0])
    B.copy(chest).applyMatrix4(skin[2])
    A.x+=shorten-retreat
    B.x-=shorten+retreat
    A.y-=hipDrop
    B.y-=ribDrop+bend
    A.z+=roll*.33*H
    B.z+=sway*.684*H
    delta(0,hips,A,roll,0,pitch*.663)
    K.copy(A).lerp(B,.536)
    if(type==='vietnamese'){
      // Under load the low belly broadens without pulling the back
      // towards the ground. Keep the two limb girdles rigid.
      const compress=.159*(.51*back+.49*front)
      K.y+=.36*H*compress
      delta(1,spine,K,.66*roll,0,pitch,tmp.set(1,1-compress,1+.637*compress))
    }else delta(1,spine,K,.66*roll,0,pitch)
    delta(2,chest,B,.76*sway,0,pitch*.826)
    posture.neck=.001*readTrack(curve,phase,3)-(pig?0:.137*front*(1-back))
    posture.face=.001*readTrack(curve,phase,4)
    // The goat turns its head as the far carpus drops and briefly
    // raises the tail. Only the goat builds have an upright dock.
    const turning=curve===goatLie
    posture.turn=pig?.001*readTrack(curve,phase,5):turning?.001*readTrack(curve,phase,6):track===caprine||track===ovine?-.413*lock-.61*sway:.413*lock-.61*sway
    posture.dock=track===caprine?weight*(up?.879*(1-smooth(.067,.626,phase)):.001*readTrack(curve,phase,5)):0
    posture.grazing=up||track!==cattle?0:weight*(1-smooth(2.31,3.535,clock))
    if(pig){
      const tuck=headDrop*front
      posture.neck-=tuck
      posture.face-=.862*tuck
      posture.eyes=up?1-smooth(.011,.248,clock):smooth(.846,1,phase)
    }
    posture.weight=weight
    pose.state=up?'rising':phase>=1?'resting':'settling'
    pose.action=up?'Getting up':phase>=1?'Resting':'Lying down'
    return posture
  }
  return (time,mode,age,left)=>{
    if(mode==='rise'){
      const t=mod(time,16)
      age=t-.38
      left=8.41+upTime*tempo-t
    }else if(left==null||age+left<.572*(downTime+upTime)*tempo+.51)return null
    return move(age,left)
  }

  // The barrel moves past three different supports. A flexed front
  // cannon points backwards from a fixed carpus. On the way out the hoof
  // swings forwards beyond the wrist before taking the load from it.
  function legs(time){
    const t=clock,beats=up?track.stand:track.fold
    for(let i=0;i<4;i++){
      const fore=i<2,near=i%2,side=near?1:-1,id=18+i*4
      const [a,b,h,d]=parts[i],f=feet[i],contact=paws[i]
      const lower=h.distanceTo(d),upper=b.distanceTo(a)+h.distanceTo(b)
      const theta=atan2(h.x-d.x,h.y-d.y)
      const swingPhase=smooth(beats[2*i],beats[2*i+1],t)
      const step=up?1-swingPhase:swingPhase
      const folded=fore?step:0
      const swing=sin(PI*step)
      const spread=fore?.024:track===cattle?.036:.018
      point.copy(f)
      point.x-=slide*step*(fore?pig?.763:.362:track===cattle?.468:pig?.309:.415)
      point.z+=H*step*side*spread
      support(time,point,K,contact.up)
      local(point,K)
      relative(tmp,contact.up)
      const tiltX=atan2(tmp.z,tmp.y),tiltZ=-atan2(tmp.x,tmp.y)
      const loaded=step<=0||!fore&&step===1
      const kick=up&&fore?swing*smooth(.87,.211,step):0
      const pitch=fore?tiltZ*(1-folded)-1.967*folded+.326*kick:
        tiltZ-.471*swing
      let angle=fore?mix(theta,1.818,folded)-1.314*kick:
        mix(theta,-1.318,back)-.169*swing-.256*front*(1-back)
      // Work from the individual sloping print. Move only the swinging
      // foot off the soil. All four links share exact end points.
      K.copy(point)
      if(!fore)K.y+=H*.094*swing
      delta(id+3,f,K,tiltX*(1-folded),0,pitch)
      D.copy(d).applyMatrix4(skin[id+3])
      // The hind cannon folds along the ground. Work back from the
      // planted toe so the hock can settle without the hoof sliding.
      if(!fore){
        const y=point.y+wrist+(pig?-.009*H:0)+H*(young&&track===cattle?.017:.004)
        const flank=-Math.acos(clamp((y-D.y)/lower,-.42,.997))
        angle=mix(angle,flank,smooth(.282,.953,back))
      }
      C.set(sin(angle)*lower,cos(angle)*lower,h.z-d.z).add(D)
      if(fore&&folded>0){
        const lift=.078*swing+.026*kick
        const height=point.y+mix(h.y-f.y,wrist,folded)+H*lift
        const x=point.x+(h.x-f.x)*(1-folded)+H*(.043*swing+.054*kick)
        tmp.set(x-C.x,height-C.y,0)
        K.add(tmp);C.add(tmp);D.add(tmp)
        // Keep the outside of the cloven tip above the pasture as it
        // turns through the vertical on the way to the ground.
        const extent=H*.069*(Math.hypot(sin(pitch),.065)-.065)
        const clearance=greater(0,point.y-K.y+extent,H*.096*swing)
        C.y+=clearance;D.y+=clearance;K.y+=clearance
        delta(id+3,f,K,tiltX*(1-folded),0,pitch)
      }
      A.copy(a).applyMatrix4(skin[fore?2:0])
      if(fore){
        A.y+=H*(.118*back+.016*swing)
        A.x+=H*(.053*folded-.053*back+.041*kick)
      }else A.y+=H*(young&&track!==cattle?.046:.019)*back
      if(pig&&!fore){
        // Keep the folded stifle above the hock as the upper body
        // braces. A raised chest changes the effective thigh clearance.
        A.y+=.045*H*back*(1-front)
      }
      A.z+=H*(fore?.005*front:.034*back)*side
      if(fore){
        const dist=A.distanceTo(C)
        if(dist>upper*.911){
          const soft=upper*(.911+.077*(1-Math.exp((.911-dist/upper)/.077)))
          A.lerp(C,1-soft/dist)
        }
      }else extend(A,C,D,upper,lower)
      elbow(a,b,h,A,C,B,fore,side,.19,false,true)
      tmp.copy(a).applyMatrix4(skin[fore?2:0]).lerp(A,fore?.846:.661)
      delta(14+i,a,tmp,roll,0,.673*lean+(fore?-.214*folded:.386*back))
      shaft(id,a,b,A,B)
      shaft(id+1,b,h,B,C)
      shaft(id+2,h,d,C,D)
      contact.planted=contact.toeDown=loaded
      tmp.copy(toes[i]).applyMatrix4(skin[id+3])
      offset(contact.toe,pose,tmp.x,tmp.y,tmp.z)
      offset(contact.position,pose,K.x,K.y,K.z)
    }
    // From the tail head to the switch, keep each joint attached as
    // the hair settles to one side of the hocks.
    if(chain&&back>0){
      A.copy(chain[0]).applyMatrix4(skin[0])
      let angle=0
      for(let j=0;j<chain.length-1;j++){
        const id=j?33+j:10,length=chain[j].distanceTo(chain[j+1])
        B.copy(chain[j+1]).applyMatrix4(skin[id]).sub(A).setLength(length).add(A)
        const floor=feet[0].y+H*(.062-j*.009)
        const y=max(floor,B.y)
        const tilt=clamp((y-A.y)/length,-.996,.45)
        const run=length*sqrt(1-tilt*tilt)
        const bend=1.122+.101*sin(time*1.573-j*.39)
        C.set(-run*cos(bend),length*tilt,run*sin(bend)).add(A)
        B.lerp(C,smooth(.044,.751,back)).sub(A).setLength(length).add(A)
        angle=atan2(B.x-A.x,A.y-B.y)
        shaft(id,chain[j],chain[j+1],A,B)
        A.copy(B)
      }
      delta(37,chain[4],A,0,.28*back,angle)
    }
  }
}
