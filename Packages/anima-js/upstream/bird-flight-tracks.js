import { readTrack } from './stride-tracks.js'
import { TAU, clamp, smooth } from './frame.js'

// The two rigid parts rotate about the shoulder, then the moving wrist.
// Radians × 1000 in local XYZ order: elevation, sweep, chord pitch at each
// joint, plus head and tail deviations where those markers were present.
// See docs/MOTION.md for fits, rejected channels and species transfers.
const level = [
  [229,-177,138,-920,-860,350,-4,-22],[447,-192,127,-798,-896,330,-1,-28],
  [644,-184,115,-679,-897,295,5,-32],[801,-151,99,-570,-864,246,16,-33],
  [881,-99,89,-472,-797,191,24,-32],[882,-44,79,-364,-703,132,26,-27],
  [820,3,61,-224,-585,74,26,-20],[696,33,40,-64,-452,19,28,-10],
  [528,48,21,89,-309,-28,27,-1],[340,57,10,195,-160,-64,25,7],
  [151,70,9,230,-29,-86,25,17],[-29,83,14,189,60,-97,17,26],
  [-190,99,19,90,107,-97,2,33],[-329,113,28,-40,119,-87,-7,35],
  [-448,124,42,-179,109,-65,-15,34],[-545,134,64,-316,79,-33,-21,30],
  [-603,139,92,-446,27,10,-25,22],[-612,133,120,-574,-53,59,-27,14],
  [-577,114,144,-704,-155,111,-27,8],[-514,86,162,-829,-267,164,-26,4],
  [-426,45,172,-937,-391,217,-24,0],[-311,-13,172,-1019,-527,271,-20,-4],
  [-165,-74,165,-1051,-663,318,-16,-9],[16,-136,153,-1016,-780,347,-10,-15]
]
const launch = [
  [715,169,323,-1100,-620,430],[1001,73,149,-989,-808,414],
  [1258,68,-49,-790,-923,374],[1400,143,-182,-543,-923,309],
  [1400,175,-175,-279,-765,204],[1340,143,-165,-20,-549,81],
  [1195,87,-176,207,-352,-35],[923,16,-175,361,-165,-119],
  [614,-47,-162,459,22,-176],[313,-73,-143,504,208,-211],
  [35,-56,-122,504,380,-227],[-203,-6,-91,379,515,-215],
  [-373,70,-32,102,593,-164],[-499,142,56,-275,611,-82],
  [-638,182,145,-635,611,10],[-808,203,208,-895,601,98],
  [-931,219,260,-1036,572,195],[-921,245,320,-1094,536,307],
  [-855,356,342,-1100,474,408],[-733,513,342,-1100,377,430],
  [-523,650,342,-1100,247,430],[-142,584,342,-1100,60,430],
  [199,438,342,-1100,-170,430],[475,296,342,-1100,-394,430]
]
const brake = [
  [664,319,342,-1100,-774,430],[981,118,248,-1025,-920,430],
  [1288,12,55,-796,-923,396],[1400,-2,-76,-491,-832,296],
  [1400,-6,-126,-204,-640,177],[1317,-31,-134,28,-440,66],
  [1138,-72,-125,204,-293,-23],[895,-103,-111,341,-168,-93],
  [639,-105,-102,446,-36,-148],[391,-74,-95,504,118,-193],
  [151,-35,-85,504,287,-221],[-53,30,-74,428,445,-229],
  [-210,142,-48,192,566,-202],[-342,265,11,-183,611,-132],
  [-482,348,92,-562,611,-45],[-628,371,170,-844,582,44],
  [-764,395,235,-1036,513,156],[-792,408,300,-1100,416,280],
  [-740,489,342,-1100,300,387],[-640,645,342,-1100,158,430],
  [-470,801,342,-1100,-17,430],[-147,833,342,-1100,-219,430],
  [197,747,342,-1100,-425,430],[446,555,342,-1100,-609,430]
]

// Centre of the two shoulder markers during the initial climb in flight 02.
// 24-frame samples at 240 Hz. Rescale the ascent to the specimen loop.
const climb=[[0],[101],[201],[305],[396],[476],[529],[562],[576]]
export function pigeonClimb(seconds) {
  return readTrack(climb,clamp(seconds/.8),0)/576
}

const columba=Object.freeze({wingbeatHz:6.59,launchHz:8.28})
const rate=wingbeatHz=>Object.freeze({wingbeatHz})
const tracks=Object.freeze({
  'domestic-pigeon':columba,
  'feral-pigeon':columba,
  // Horizontal flight, Williamson et al. Chick and gosling cannot fly.
  mallard:Object.freeze({wingbeatHz:8.4,launchHz:8.9}),
  // Observed flapping in free flight, Pennycuick, table 2.
  'mute-swan':rate(3.38),'wood-pigeon':rate(5.61),cormorant:rate(4.83),
  'black-headed-gull':rate(3.27),'carrion-crow':rate(3.84),
  'red-kite':rate(2.88),sparrowhawk:rate(5.1),starling:rate(10.6),chaffinch:rate(18.2),
  'barn-swallow':rate(7.8),'house-martin':rate(10),swift:rate(8.6),
  'barn-owl':rate(4.15),
  // Native frame timing matters here. Sampling this clip at 10 Hz
  // aliases the faster hovering bout down to about 2.4 Hz.
  kestrel:Object.freeze({wingbeatHz:6.75,hoverHz:7.57}),
  // About one short active stroke followed by four beats' worth of
  // gliding. Do not treat the whole interstroke interval as a flap.
  buzzard:Object.freeze({wingbeatHz:1.953125,soarCycles:5}),
  'grey-heron':Object.freeze({wingbeatHz:2.4}),
  'great-egret':Object.freeze({wingbeatHz:2.4}),
})

export function birdFlightTrack(key) {
  return tracks[key]??null
}

// Integrate the extra frequency over one cycle of surplus work. It
// decays to zero speed without a phase discontinuity on returning to level flight.
export function launchSurplus(age,deltaHz) {
  const x=clamp(.5*age*deltaHz,0,1)
  return TAU*x*(2-x*x*(2-x))
}

export function buzzardGlide(stroke) {
  const q=stroke/TAU
  // Active around the rising stroke. Full extension at either end.
  return smooth(.245,.498,Math.abs(q-5*Math.round(q/5)))
}

export function pigeonStroke(out,stroke,depart=0,arrive=0) {
  const t=stroke/TAU,u=t-Math.floor(t)
  for(let i=0;i<8;i++){
    let v=readTrack(level,u,i,true)
    if(i<6) {
      if(depart>0)v+=depart*(readTrack(launch,u,i,true)-v)
      if(arrive>0)v+=arrive*(readTrack(brake,u,i,true)-v)
    }
    out[i]=v*.001
  }
  return out
}

// Ascending chukar. Two sternal projections of a single XROMM trial
// (Baier et al., S3) plus the S5 mean for cross-checking the reversal.
// The distal landmark is a digit. Feather reach is rig-specific.
const chukar=[
  [363,-5,279,-1177,-637,441],[620,61,228,-1016,-686,395],
  [839,125,155,-767,-678,315],[977,182,87,-492,-607,228],
  [1014,216,40,-243,-500,152],[961,218,15,-52,-382,90],
  [846,190,4,80,-263,40],[705,139,-3,162,-138,-4],
  [555,78,-9,202,-9,-43],[396,14,-9,199,114,-72],
  [235,-54,-1,162,215,-88],[75,-120,12,105,286,-95],
  [-87,-174,28,44,328,-94],[-260,-218,42,-13,340,-86],
  [-444,-259,57,-68,322,-70],[-622,-302,72,-129,275,-46],
  [-762,-335,91,-209,204,-14],[-842,-349,114,-328,117,29],
  [-850,-343,143,-498,16,85],[-781,-316,181,-710,-94,156],
  [-635,-273,222,-931,-213,237],[-425,-217,259,-1116,-335,322],
  [-173,-148,286,-1221,-453,395],[95,-75,296,-1230,-555,439]
]
export function galliformStroke(out,stroke) {
  const t=stroke/TAU,u=t-Math.floor(t)
  for(let i=0;i<6;i++)out[i]=readTrack(chukar,u,i,true)*.001
  return out
}

// Side-view kestrel. 30 distinct video frames, eye-to-tail reference,
// projected wrist, primary tip and pitch. Depth comes from the fit.
const falcon = [
  [277,159,-18,-407,-619,267,61,17],[510,140,-58,-316,-660,249,97,23],
  [742,154,-71,-232,-647,220,123,27],[937,182,-60,-163,-592,184,136,30],
  [1055,199,-34,-111,-512,145,137,32],[1085,191,-6,-70,-424,103,127,32],
  [1037,152,15,-32,-338,61,109,32],[938,88,28,9,-256,20,86,31],
  [813,8,33,54,-180,-17,61,27],[681,-71,33,97,-114,-49,35,22],
  [544,-135,32,126,-63,-72,10,14],[400,-168,32,132,-27,-86,-14,4],
  [249,-161,34,107,-6,-89,-37,-7],[96,-108,39,52,9,-81,-61,-19],
  [-51,-12,50,-29,22,-62,-84,-30],[-188,117,70,-131,36,-33,-105,-39],
  [-313,261,99,-246,51,5,-122,-44],[-419,395,134,-364,57,51,-133,-45],
  [-485,490,166,-468,39,100,-133,-42],[-485,522,185,-542,-19,149,-123,-34],
  [-409,488,180,-580,-120,194,-100,-24],[-278,407,149,-582,-254,231,-67,-13],
  [-117,307,99,-550,-398,259,-26,-2],[66,218,39,-489,-527,271,19,8]
]

// Heron shoulder and wrist angles, plus buzzard projected span deficit.
// Each column is phase-aligned independently of playback frequency.
const broad = [
  [382,-652,313],[474,-569,310],[559,-355,286],[636,-119,236],
  [686,80,147],[643,133,85],[483,167,51],[228,169,24],
  [17,-16,7],[-155,-206,7],[-271,-275,20],[-378,-280,64],
  [-444,-281,148],[-383,-314,227],[-172,-425,259],[167,-594,282]
]

// Six overhead cycles determine span and fore-aft sweep. A parrotlet
// side view constrains elevation through the fast recovery, where a flat
// projection alone has two possible solutions. Transfer by wing shape.
const compact = [
  [533,837,281,-1108,-726,403],[904,588,86,-913,-919,333],
  [1117,322,-20,-661,-915,236],[1144,108,-49,-410,-772,138],
  [999,-22,-36,-196,-579,56],[722,-72,-4,-46,-403,-1],
  [403,-41,10,42,-224,-45],[89,22,19,55,-68,-71],
  [-174,100,30,0,56,-77],[-348,191,50,-107,139,-65],
  [-424,309,89,-253,174,-35],[-436,458,151,-445,157,23],
  [-402,615,232,-678,77,111],[-311,767,323,-921,-60,221],
  [-134,898,404,-1109,-235,328],[156,940,408,-1178,-460,398]
]
// Matched wrist centres and primaries, including the opposite wing
// where visible. The clips supply phase. Cadence comes from measured
// flight, since playback speed in the two recordings is uncertain.
const mallard=[
  [47,-152,114,-362,-79,169],[303,-204,95,-299,-107,156],
  [524,-232,76,-224,-110,135],[699,-225,60,-144,-83,110],
  [805,-184,47,-74,-31,83],[810,-126,38,-28,31,58],
  [745,-70,30,3,94,37],[640,-28,24,26,152,17],
  [522,0,18,50,207,-1],[388,19,15,68,255,-16],
  [241,32,14,79,297,-27],[86,45,16,82,330,-33],
  [-77,45,21,82,346,-35],[-259,35,27,74,345,-33],
  [-474,20,33,49,331,-24],[-667,7,40,19,310,-10],
  [-815,0,50,-16,285,7],[-904,-2,60,-60,255,28],
  [-870,-14,71,-95,212,48],[-774,-42,83,-136,155,70],
  [-686,-83,94,-207,90,99],[-559,-116,105,-282,29,128],
  [-391,-130,115,-344,-18,152],[-192,-125,122,-379,-48,168]
]
const swan=[
  [132,63,194,-845,127,212],[268,-34,166,-743,64,198],
  [392,-133,131,-596,17,171],[523,-205,98,-434,-6,136],
  [642,-245,73,-281,-1,99],[693,-274,54,-168,20,67],
  [678,-274,40,-98,69,41],[610,-248,32,-64,142,20],
  [528,-217,25,-47,227,3],[426,-178,22,-46,316,-10],
  [350,-124,22,-34,397,-23],[264,-64,22,-29,465,-31],
  [169,-21,26,-35,514,-33],[79,11,35,-41,541,-31],
  [-9,51,48,-57,561,-24],[-104,86,63,-87,563,-12],
  [-170,124,83,-130,556,4],[-223,161,106,-199,536,25],
  [-235,192,133,-298,503,53],[-237,212,160,-438,457,90],
  [-205,218,187,-588,400,128],[-169,229,210,-738,347,166],
  [-103,216,219,-838,283,194],[4,168,217,-877,213,210]
]
// Gull, 20 alternate frames, including both wrists and both tips.
// A tern keeps the folded-hand timing but has a smaller, faster wing.
const gull = [
  [275,53,-86,-420,-63,134],[399,42,-82,-346,-8,137],
  [492,38,-70,-254,66,127],[543,42,-49,-167,141,107],
  [538,28,-22,-96,188,79],[469,17,6,-41,216,45],
  [380,43,32,15,243,5],[257,83,56,62,254,-35],
  [119,110,75,104,236,-72],[-10,86,89,143,180,-104],
  [-132,82,91,155,140,-127],[-275,124,82,109,134,-134],
  [-378,111,69,32,133,-127],[-445,63,54,-73,127,-106],
  [-473,42,35,-192,119,-74],[-446,34,11,-301,89,-34],
  [-335,72,-19,-377,44,7],[-188,71,-51,-426,-20,47],
  [-29,84,-73,-453,-65,85],[127,79,-83,-456,-80,116]
]

// Barn owl. Five consecutive beats, square-pixel correction and a moving
// camera. Retain the lag through the hand when transferring to larger owls.
const owlWing = [
  [-84,133,-75,-595,160,122],[327,53,-78,-401,117,119],
  [471,-1,-64,-255,103,105],[592,-4,-36,-107,119,75],
  [586,-7,0,-11,140,37],[496,-15,36,40,160,-6],
  [349,-13,67,50,182,-47],[203,3,88,35,207,-83],
  [83,61,96,-1,242,-107],[-72,122,88,-89,269,-113],
  [-253,174,70,-225,284,-99],[-390,214,42,-371,288,-70],
  [-522,201,8,-530,268,-26],[-533,234,-16,-635,262,21],
  [-462,274,-32,-684,255,65],[-355,220,-57,-692,213,102]
]

// House martin. Height from the 8 m/s tunnel trace, including the pause
// near mid-return. The next two fits target their own span ratios and duty.
const martin = [
  [423,-200,-175,-248,-930,239],[523,-172,-165,-191,-813,221],
  [616,-136,-150,-122,-661,194],[688,-93,-132,-35,-492,155],
  [713,-52,-108,64,-329,109],[667,-19,-75,166,-194,60],
  [533,-7,-27,250,-110,18],[367,-6,16,322,-60,-22],
  [159,-16,55,360,-44,-50],[-86,-30,91,349,-50,-63],
  [-337,-37,117,285,-57,-61],[-568,-20,129,169,-47,-43],
  [-709,-3,118,38,-39,-21],[-748,-1,92,-89,-56,5],
  [-719,-15,63,-207,-105,43],[-652,-43,39,-314,-190,95],
  [-534,-88,13,-388,-320,144],[-417,-130,1,-436,-463,194],
  [-297,-168,-11,-457,-612,236],[-169,-202,-35,-450,-759,263],
  [-45,-225,-62,-425,-882,278],[80,-234,-100,-389,-969,279],
  [205,-231,-146,-345,-1012,265],[318,-220,-170,-299,-999,253]
]

// Common swift, 8.4 m/s. Relatively open on the recovery.
const swift = [
  [-54,-265,-98,-580,-409,276],[225,-262,-122,-506,-426,265],
  [466,-238,-130,-400,-404,239],[636,-207,-120,-279,-359,201],
  [725,-176,-95,-154,-303,153],[738,-148,-60,-30,-249,100],
  [687,-119,-23,85,-199,47],[581,-88,15,182,-153,5],
  [444,-66,48,264,-122,-25],[283,-63,77,328,-115,-45],
  [98,-81,105,371,-132,-59],[-109,-112,130,387,-167,-65],
  [-329,-140,151,372,-200,-66],[-534,-132,155,326,-195,-63],
  [-705,-101,141,255,-162,-58],[-836,-77,118,169,-132,-49],
  [-929,-73,90,69,-121,-34],[-988,-89,63,-47,-130,-9],
  [-1016,-119,40,-178,-153,32],[-999,-146,20,-311,-180,85],
  [-917,-164,2,-429,-206,142],[-777,-184,-17,-524,-245,196],
  [-580,-211,-40,-587,-298,239],[-333,-242,-67,-607,-359,267]
]

// Barn swallow, 8 m/s. Fit both wrist and tip excursions.
const swallow = [
  [37,-390,-40,-556,-900,308],[342,-350,-150,-474,-934,260],
  [603,-239,-223,-358,-843,202],[770,-133,-232,-236,-686,154],
  [834,-62,-189,-120,-512,115],[815,-20,-123,-14,-350,77],
  [743,3,-57,83,-217,37],[639,12,-2,168,-125,3],
  [518,7,40,242,-74,-25],[381,-11,72,299,-60,-45],
  [225,-42,99,337,-78,-59],[50,-78,121,350,-113,-67],
  [-138,-106,138,336,-145,-69],[-321,-99,143,293,-141,-65],
  [-479,-65,133,227,-107,-59],[-602,-30,115,149,-71,-50],
  [-684,-7,92,61,-51,-37],[-730,-3,70,-37,-58,-14],
  [-747,-18,55,-146,-98,24],[-739,-51,52,-265,-174,80],
  [-701,-101,62,-383,-283,151],[-618,-165,80,-487,-420,224],
  [-472,-246,85,-559,-582,285],[-250,-332,49,-584,-754,317]
]

const shortWings=new Set(['round','finch','wren','nuthatch','thrush','lark',
  'wagtail','starling','woodpecker','magpie','jay','crow','cuckoo','kingfisher'])

// A reusable local joint target per bird. The two sides share one sample.
export function flightGuide(profile) {
  const values=new Float64Array(8)
  const pigeon=profile==='pigeon'||profile==='dove'
  const falconLike=profile==='falcon'||profile==='hawk'
  const heron=profile==='heron'||profile==='stork'||profile==='crane'
  const soaring=profile==='soar'||profile==='kite'
  const broadScale=profile==='heron'?1:.858
  const short=shortWings.has(profile)
  const measured=profile==='martin'?martin:profile==='swallow'?swallow:
    profile==='swift'?swift:profile==='gull'||profile==='tern'?gull:profile==='owl'?owlWing:null
  const water=profile==='swan'||profile==='goose'?swan:
    ['duck','rail','cormorant','grebe'].includes(profile)?mallard:null
  const wetReach=profile==='cormorant'?.837:profile==='rail'?.882:1
  const reach=profile==='crow'||profile==='magpie'||profile==='jay'?.748:
    profile==='thrush'||profile==='woodpecker'||profile==='cuckoo'?.864:1
  const rows=measured||water||(short?compact:null)
  const size=.001*(water?wetReach:short?reach:1)
  return function sample(stroke) {
    const t=stroke/TAU,u=t-Math.floor(t)
    if(pigeon)return pigeonStroke(values,stroke)
    if(falconLike){
      for(let i=0;i<8;i++)values[i]=readTrack(falcon,u,i,true)*.001
      return values
    }
    if(rows){
      for(let i=0;i<6;i++)values[i]=readTrack(rows,u,i,true)*size
      return values
    }
    const lift=Math.cos(stroke),rise=Math.max(0,lift)
    if(heron) {
      values[0]=readTrack(broad,u,0,true)*.001*broadScale
      values[1]=.055*Math.sin(stroke)-.068*rise
      values[2]=-.071*lift
      values[3]=readTrack(broad,u,1,true)*.001*broadScale
      values[4]=-.146*rise
      values[5]=.165*rise
    } else if(soaring) {
      // The footage gives foreshortening, not the bank angle of the
      // camera. Divide the fold between elbow sweep and wrist flexion.
      const close=readTrack(broad,u,2,true)*.001
      values[0]=.155+.628*Math.sin(stroke)+.479*close
      values[1]=-.034-.81*close
      values[2]=-.095*lift
      values[3]=.146*Math.sin(stroke-.81)-1.04*close
      values[4]=-1.59*close
      values[5]=.179*rise
    }else return null
    return values
  }
}
