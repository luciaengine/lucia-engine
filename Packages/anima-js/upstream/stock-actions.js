// Compact motion measurements. Times are seconds or normalized phase.
// Values are dimensionless, not metric depth. See docs/MOTION.md for
// footage, landmark choices and the limits of each transfer.
import {readTrack} from './stride-tracks.js'

// Aperture relative to the upper muzzle: cattle, sheep, goat. The last
// two channels measure transverse travel (frontal goat) and retraction
// (profile ewe). Align each cycle at maximum opening before pooling.
const jaw=[
  [ 1000, 1000, 1000, -376, -969], [  886,  955,  914,  316,-1000],
  [  303,  734,  698,  893, -680], [   42,  474,  493, 1000, -173],
  [    0,  306,  361,  839,  229], [   15,  243,  232,  582,  343],
  [   48,  191,  117,  208,  432], [   76,  113,   26, -121,  486],
  [   84,   38,    0, -434,  498], [   80,    0,    4, -767,  405],
  [   45,   17,   36, -980,  453], [   27,   67,  110,-1000,  524],
  [   65,  125,  236, -748,  429], [  218,  323,  440, -597,   85],
  [  519,  558,  676, -454, -377], [  839,  803,  927, -295, -686]
]

export function jawMotion(phase,lane){
  return .001*readTrack(jaw,phase,lane,true)
}

// One pass, sampled relative to the dam rather than the camera. Each
// pair holds vertical / horizontal displacement in thousandths of the
// young animal's visible height. Lamb Y is shoulder relative to hip.
// Ears and skin can move substantially farther than a joint centre.
const latch=[
  [    0,    0,    0,    0,    0,    0,    0,    0], [  -43,  -13,   -8,   73,   16,    7,    3,   14],
  [  -41,   -9,    7,   36,  -57,  -69,    6,   -8], [  -32,  -21,   10,  -71,  -38,  -75,    4,  -18],
  [  -27,  -21,    4, -101,  -12,  -38,    8,  -10], [  -24,  -21,    2,  -41,   31, -110,   15,  -19],
  [  -32,  -17,   74,   55,   88, -204,   13,  -31], [  -14,    2,   43,    0,  103, -243,   14,  -23],
  [    8,   10,   27,  -63,    4, -305,   16,  -38], [   13,   18,   34,  -22,   77, -285,   16,  -47],
  [   -5,   20,  -42,   49,   95, -230,   16,  -55], [  -12,   27,    7,  128,   55, -287,   19,  -44],
  [  -21,   28,   -1,   86,   75, -258,   31,  -51], [  -31,   25,   16,   -4,  118, -214,   36,  -57],
  [  -38,   22,   10,  -31,   92, -335,   34,  -50], [  -42,   19,   18,   43,   97, -331,   39,  -39],
  [  -45,   14,    1,  127,   57, -355,   35,  -46]
]
// Calf cheek relative to the contact point. Peak separation is ~25
// frames at 50 Hz. This is a pressure cue, not visible tongue motion.
const pull=[[979],[950],[865],[726],[558],[390],[191],[43],[0],[75],[232],[440],[685],[857],[943],[1000]]
// Tail-tip elevation from the lamb profile at 5-frame intervals.
// Occasional foreshortening is resolved by yaw in the rig.
const wag=[[74],[82],[29],[69],[58],[87],[70],[63],[91],[11],[19],[89],[70],[71],[-24],[1],
  [34],[50],[79],[23],[81],[107],[99],[87],[29],[-14],[56],[77],[101],[73],[82],[59]]

export function milkMotion(out,family,age,amount){
  const lane=family==='equine'?2:family==='sheep'?4:family==='goat'?6:0
  const seconds=lane===2?4.8:lane===4?5.4:lane===6?4.08:5.52
  const t=Math.max(0,age),u=Math.min(1,t/seconds)
  const x=readTrack(latch,u,lane+1),y=readTrack(latch,u,lane)
  out.push=amount*x*(lane===2?.00024:lane===4?-.000105:-.00056)
  out.dip=amount*y*(lane===2?.00027:lane===4?.00026:.00052)
  out.pull=.001*readTrack(pull,(2*t)%1,0,true)
  out.tail=lane===4?.0174533*readTrack(wag,Math.min(1,t/6.2),0):0
  return out
}

// Rooting. Eye relative to a clod (px), angle of the ear bases (mrad)
// and tip deflection relative to each base (px). The hidden snout stays
// on a ground constraint. Fade to neutral in the gap between bouts.
const scoop=[
  [    0,   -7, -128,  -19,    2], [    0,   -5,  -64,  -20,   -6],
  [   10,    3, -123,    0,   12], [    3,    1,  -15,  -19,    0],
  [    6,    3,  -62,   -8,    0], [    2,    2,  -23,  -16,    7],
  [    3,    2,    2,  -15,   -3], [    5,    0, -111,  -11,    1],
  [    7,    3, -107,  -13,    2], [    9,    3,  -68,  -11,   -3],
  [   10,    3, -148,   -6,   -1], [   10,    7,  -74,    0,    6],
  [    9,    4,   33,   10,   -3], [   -4,  -25,  -28,   32,    6],
  [   -4,  -22,    4,   20,    4], [    0,  -20,    0,   10,    0],
  [    4,  -16,   21,    9,   -8], [   -9,  -10,  115,   17,   -2],
  [  -23,   -4,  204,    8,   -2], [  -23,    0,  151,    4,    2],
  [  -17,   -2,  112,    0,   -8], [  -21,   -2,   26,    0,   -4],
  [  -24,    0,  328,   11,    3], [  -18,    3,  144,   23,    3],
  [  -15,    4,  228,   20,   -2]
]
// Wild boar. Orbital and cheek translation in the stabilised crop,
// cheek angle and ear tilt in milliradians. The snout passes behind
// debris, so its vertical limit comes from the actual ground.
const forestRoot=[
  [7,12,0,75],[4,8,2,49],[0,4,-9,10],[-3,3,-41,-27],
  [-6,4,-67,-50],[-6,5,-68,-49],[-6,6,-57,-38],[-6,7,-43,-30],
  [-5,7,-25,-34],[-5,7,-15,-45],[-3,9,18,-23],[0,11,50,4],
  [-3,16,26,-11],[-8,24,-9,-42],[-14,36,-34,-71],[-18,45,-47,-86],
  [-19,48,-54,-97],[-20,48,-60,-107],[-20,47,-64,-112],[-19,47,-67,-115],
  [-18,46,-65,-108],[-11,40,-66,-75],[-3,23,-94,-35],[2,7,-128,-10],
  [3,1,-127,-6],[4,-3,-128,-6],[4,-4,-117,-6],[2,-4,-99,-4],
  [0,-3,-90,-8],[-1,-1,-87,-9],[-2,0,-86,-10],[-3,-1,-67,-10],
  [-4,-2,-33,-4],[-8,-4,-20,-21],[-8,-3,-2,-12],[-6,-1,14,11],
  [-3,1,34,4],[1,3,65,6],[5,1,66,6],[8,-1,60,14],
  [9,-2,52,23]
]
export function boarMotion(out,phase){
  const u=Math.min(1,phase*1.001)
  const k=Math.min(1,12*u,12*(1-u)),a=k*k*(3-2*k)
  const x=readTrack(forestRoot,u,0)
  const lean=readTrack(forestRoot,u,2)
  const ear=readTrack(forestRoot,u,3)
  out.lift=a*.000863*readTrack(forestRoot,u,1)
  out.pitch=-.000721*a*lean
  out.reach=-.00115*a*x
  out.near=.001*a*ear
  // Only the near ear is visible. Mirror it at lower amplitude and
  // keep inferred lateral movement small on this side-on view.
  out.far=.572*out.near
  out.yaw=.00239*a*x
  out.bank=-.00027*a*lean
  return out
}

export function rootMotion(out,phase){
  const u=Math.min(1,phase*1.0656)
  const k=Math.min(1,16*u,16*(1-u)),a=k*k*(3-2*k)
  out.pitch=out.reach=0
  out.yaw=.0058*a*readTrack(scoop,u,0)
  out.lift=-.00138*a*readTrack(scoop,u,1)
  out.bank=.00058*a*readTrack(scoop,u,2)
  out.near=.0108*a*readTrack(scoop,u,3)
  out.far=.0118*a*readTrack(scoop,u,4)
  return out
}

// Rear 3/4 view. Pelvis-to-belly direction, then the two hoof
// distances from the rump. The turn and the failed push both run at
// one sample per three source frames. Reverse the side, not time.
const crossing=[
  [    0,  330,  490], [   68,  444,  420],
  [  123,  216,  321], [  226,  196,  201],
  [  333,  384,  271], [  360,  631,  462],
  [  346,  853,  862], [  304,  820,  884],
  [  243,  511,  581], [  280,  374,  367],
  [  442,  261,  303], [  556,  245,  242],
  [  643,  262,  218], [  715,  266,  318],
  [  796,  372,  435], [  884,  462,  559],
  [  945,  402,  636], [  978,  378,  599],
  [  992,  334,  577], [ 1000,  330,  490]
]
const rocking=[
  [    0,  330,  490], [   11,  259,  406],
  [   72,  254,  222], [  227,  194,   40],
  [  392,   76,   20], [  450,  142,   20],
  [  400,  375,  180], [  324,  790,  459],
  [  275,  744,  270], [  261,  371,   86],
  [  310,  289,   20], [  370,  175,   91],
  [  420,  238,  244], [  460,  228,  255],
  [  463,  284,  344], [  397,  331,  395],
  [  288,  502,  396], [  186,  669,  261],
  [  101,  769,  407], [    0,  330,  490]
]

// The near shoe reaches out first. The shoulder comes up before the
// croup. These 4-frame stations are fitted in a separate side view.
// Poll slope and muzzle counter-rotation are in milliradians.
// Last two lanes describe progress out of the fore and hind fold.
const rising=[
  [282, 89,0,0],[201, 60,0,0],[ 81, -7,0,0],[  6,-42,0,0],
  [-71,-71,0,0],[-132,-23,0,0],[-207,105,0,0],[-239,136,0,0],
  [-94,141,0,0],[379,170,0,0],[617,302,0,0],[696,382,0,0],
  [762,414,0,0],[808,264,29,0],[763, 95,274,26],[648, 63,657,137],
  [539, 19,942,362],[594, 50,989,728],[655, 32,1000,962],[660,0,1000,1000]
]

export function horseRoll(out,t,end,release){
  const first=t<5.43,back=t>=7.72
  const curve=first||back?crossing:rocking
  const start=first?3.12:back?7.72:5.43
  const phase=Math.min(1,Math.max(0,(t-start)/(first?2.068:back?2.015:1.961)))
  const turn=readTrack(curve,phase,0)*.001
  out.turn=release*(first?turn:1-turn)
  const left=readTrack(curve,phase,1)*.001,right=readTrack(curve,phase,2)*.001
  const swap=Math.min(1,Math.max(0,(t-5.22)/.205))
  out.a=left+(right-left)*swap
  out.b=right+(left-right)*swap
  // Local time of the rise, from breast down to the first free step.
  const u=Math.min(1,Math.max(0,(end-10.423)/3.231))
  out.poll=.001*readTrack(rising,u,0)
  out.nose=.001*readTrack(rising,u,1)
  out.fore=.001*readTrack(rising,u,2)
  out.hind=.001*readTrack(rising,u,3)
  return out
}

// The shoulder drops onto the wet bank before the extended forefoot
// sweeps across. First lane: roll about the trunk (fitted mrad). The
// others are near/far foreleg reach, nose dip and head turn. The view
// crops the snout during the drop. Keep it low until visible again.
const wallow=[
  [0,0,0,0,0],[114,126,0,171,-46],[203,338,0,332,-97],[315,594,8,517,-127],
  [478,821,77,675,-139],[842,918,185,781,-101],[1438,967,546,859,19],
  [1671,875,792,941,119],[1460,668,517,996,192],[992,419,155,1000,241],
  [665,186,95,947,347],[497,71,22,978,321],[367,25,0,991,256],
  [288,4,0,921,201],[165,0,0,713,186],[119,0,0,441,203],
  [85,0,0,126,63],[0,0,0,0,0]
]
// A second, frontal recording isolates the return swing of the muzzle.
const nuzzle=[
  [0,0],[-68,-176],[-125,-194],[-84,-183],[91,-123],[182,58],[127,42],[19,37],
  [-85,57],[-125,88],[-142,93],[-167,90],[-172,71],[-162,52],[-131,20],[0,0]
]
export function pigRoll(out,t,release){
  const u=Math.min(1,Math.max(0,t<4.88?(t-1.42)/3.191:(t-4.88)/2.839))
  const s=Math.min(1,Math.max(0,(t-7.559)/3.741))
  const weight=.001*release
  out.turn=weight*readTrack(wallow,u,0)
  out.a=weight*readTrack(wallow,u,1)
  out.b=weight*readTrack(wallow,u,2)
  out.dip=weight*readTrack(wallow,u,3)
  out.yaw=weight*(readTrack(wallow,u,4)+readTrack(nuzzle,s,0))
  out.nose=weight*readTrack(nuzzle,s,1)
  return out
}

// Red stag. Nose elevation, side excursion and visible jaw gap from
// alternate frames of a call. Fade the final sideways glance to neutral.
// The gape leads the lift and the neck turns as the head comes down.
const bellow=[
  [    0,    0,    0], [   19,   49,   74],
  [   41,   86,  257], [  103,  136,  566],
  [  174,  148,  765], [  264,  185,  926],
  [  461,  235,  978], [  670,  284,  897],
  [  848,  370,  897], [  979,  481,  971],
  [ 1009,  543,  897], [  998,  605,  890],
  [  954,  716,  941], [  885,  815,  993],
  [  674,  901,  941], [  292,  770,  551],
  [  100,  593,  257], [   19,  405,  125],
  [    0,  200,   59], [    0,    0,    0]
]
export function stagCall(phase,lane){
  return .001*readTrack(bellow,phase,lane)
}

// Three pulls at a grass stem, relative to the upper lip. First
// angular opening, then separation, then the return along the muzzle.
// Use phase only. The close recording has no reliable scale or rate.
const incisors=[
  [    0,    0,  458], [   50,  104,  347],
  [  176,  240,  203], [  352,  338,   25],
  [  556,  461, -193], [  768,  481, -381],
  [ 1000,  460, -542], [  950,  625, -409],
  [  721,  608, -197], [  883,  817, -148],
  [  816,  980, -167], [  751,  935, -122],
  [  588, 1000, -105], [  314,  733,    9],
  [   87,  197,  305], [   16,   23,  458]
]
// Detrended eye travel relative to a planted forefoot. The Breton's
// headcollar gives the face angle. The cow turns towards the lens, so
// keep the ear axis but leave the hidden side of the muzzle to the IK.
// Columns: equine x/y/face/ear, bovine x/y/ear. Values x 1000.
const pasture=[
  [    0,    0,    0,    0,    0,    0,    0],
  [    9,    6,   95,   95,   21,  -23,  141],
  [  -26,   -6,  140,  118,  -21,  -19,   62],
  [  -69,   21,   66,   54,  -83,  -17,  -18],
  [ -119,   12,   80,   86,  -62,  -30,  -19],
  [  -86,   20,  138,   25,   27,  -31,  172],
  [  -35,   22,   26, -112,   34,  -44,  187],
  [  -36,   12,    5, -104,  111,   18,   17],
  [  -22,   21,  -71, -126,  110,   -3,   62],
  [  -39,   24,  -40, -123,   95,  -24,  126],
  [   21,   23,  -57,  -49,   99,   23, -151],
  [    8,    6,  -31, -105,  138,   25, -232],
  [   60,   17, -180, -174,  132,   13, -160],
  [   70,    9, -273, -172,  121,    4, -121],
  [   24,   -2,  -80, -230,  115,   15, -247],
  [   72,    6, -147, -106,   97,   -6, -183],
  [   68,    8, -247, -152,  108,   11,   -5],
  [   39,    1, -230, -165,   76,   47,    5],
  [   38,   27, -215, -185,   36,   70,  174],
  [   11,   11, -123, -141,   -1,   54,   89]
]
// Near-side ewe, alpaca and turning goat. The first two tracks are
// detrended and periodic. The goat moves on to another patch, so taper
// that one reach before the next bite instead of joining opposite poses.
const ewe=[
  [  -13,   -8,   -3,   28], [   -7,    5,   28,   20],
  [   -6,   17,   12,  -49], [    1,   17,   97,  -50],
  [    3,   14,   40,    6], [   -4,    7,   76,  -24],
  [  -10,    1,   54,  -12], [  -16,   -8,   74,    5],
  [  -21,  -12,   53,   18], [  -13,   -1, -103,   48],
  [   -7,    8, -157,   34], [   12,    6,  -51,   10],
  [   24,   -7,    5,  -12], [   31,  -15,  -17,  -52],
  [   29,  -16,  -35,  -37], [   11,   -2,  -71,   38]
]
const alpaca=[
  [   32,    5,   91,  -91], [   26,   -4,  156, -154],
  [   23,  -17,  198, -135], [   23,  -25,  197,  -57],
  [   -3,  -47, -169,  198], [   -6,  -30, -136,   80],
  [  -24,  -18,   21,   36], [  -19,   16,  106,   -2],
  [   -8,   20,  -10,   35], [    5,   19,  -86,    4],
  [   -3,    3,  -76,  -30], [  -44,   -3, -341,  187],
  [  -22,   25, -141,   75], [  -17,   19,  -80,   63],
  [   -8,   15,   50,  -34], [   14,   16,  128,  -84]
]
const browseTurn=[
  [    1,  -44,  328,   59], [    3,  -48,  308,   41],
  [   16,  -43,  245,   16], [   25,  -30,  167,    0],
  [   32,  -35,  107,  -27], [   37,  -43,   47,  -27],
  [   44,  -39,   -1,   25], [   51,  -30,  -18,   26],
  [   55,  -15,   -9,  -18], [   64,    9,  -19,  -28],
  [   70,   46,   14, -132], [   55,   71,   50, -171],
  [   20,   93,  -67, -188], [  -49,   79, -147,  -32],
  [ -115,   39, -277,  106], [ -149,   10, -346,  154],
  [ -162,  -21, -379,  197]
]
// The moose's face axis was re-marked as stems passed in front of
// the nostril. On the ibex use horn pitch as the visible head guide.
const cervidBrowse=[
  [   -8,   19,   81,   70], [   13,   -2,  -65, -108],
  [   36,   -1, -211,  -61], [   42,    1, -105,   82],
  [   40,   -2,  -78,   69], [    2,   -7,  -27, -137],
  [    8,  -19, -106, -137], [    7,  -30,  -85,  -83],
  [   28,  -16,   -4,  159], [   -2,   -4,  165,  159],
  [  -42,   20,  156,  100], [  -40,   -7,   -3, -104],
  [  -28,    1,   59, -107], [  -17,    8,   61,   12],
  [  -20,    8,  101,    1], [  -10,   13,   60,   16]
]
const slopeBrowse=[
  [   27,   13,  -48], [   26,    6,   -7],
  [   17,   11,  -29], [   -2,   34,   69],
  [    7,   20,  157], [    0,   11,  182],
  [    1,   -1,   79], [  -33,   14,  -68],
  [  -56,    4,  -91], [  -43,  -10,  -99],
  [  -26,  -21,  -44], [   -7,  -34,  -38],
  [   15,  -30,   18], [    1,  -25,  -26],
  [   19,   -2,   -6], [   27,   -4,    0]
]
const byFamily={equine:pasture,cattle:pasture,sheep:ewe,goat:browseTurn,camelid:alpaca,
  cervid:cervidBrowse,climber:slopeBrowse}
export function grazingMotion(out,u,family){
  const curve=byFamily[family],lane=family==='cattle'?4:0
  const loop=curve!==browseTurn
  const taper=loop?1:Math.min(1,9*u,5*(1-u))
  const scale=.001*taper*taper*(3-2*taper)
  out.reach=scale*readTrack(curve,u,lane,loop)
  out.lift=scale*readTrack(curve,u,lane+1,loop)
  out.face=lane?0:scale*readTrack(curve,u,2,loop)
  out.ear=curve===slopeBrowse?0:scale*readTrack(curve,u,lane?6:3,loop)
}

export function horseBite(phase,lane){
  return .001*readTrack(incisors,phase,lane,true)
}
