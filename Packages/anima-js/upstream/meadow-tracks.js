import {readTrack} from './stride-tracks.js'

// Rabbit eye height and retraction, ear angle and shoulder height at
// 80 ms intervals. Subtract the rump landmark before normalizing the
// three displacements by the observed eye lift. The two pauses survive
// retiming to the kit's shorter body and the giant breed's longer one.
const listen=[
  [    0,   96,    0,    0], [    6,   98,   -3,    0],
  [   66,  104,    2,   10], [  208,  149,   27,   37],
  [  347,  161,   73,   76], [  409,  113,  100,   91],
  [  410,  108,  103,   93], [  421,  118,  109,   99],
  [  493,  116,  139,  131], [  611,  100,  195,  184],
  [  715,   60,  254,  211], [  754,   52,  283,  212],
  [  746,   49,  283,  206], [  743,   42,  283,  207],
  [  749,   36,  289,  218], [  771,   11,  306,  235],
  [  850,  -25,  347,  249], [  943,  -70,  397,  255],
  [ 1001, -101,  427,  250], [ 1013, -105,  435,  242],
  [  983,  -98,  428,  238], [  968,  -99,  423,  236],
  [  964, -101,  422,  236]
]
// Thirteen short grazing bouts aligned to a downward displacement
// of the eye. Use cheek separation as a jaw proxy under the grass.
const nibble=[
  [394,0],[261,235],[127,387],[28,578],[-150,1000],
  [-169,996],[-246,996],[-20,832],[123,809],[272,482]
]
export function rabbitLift(t,lane){
  return .001*readTrack(listen,Math.min(1,Math.max(0,t/1.76)),lane)
}
export function rabbitBite(phase,lane){
  return .001*readTrack(nibble,phase,lane,true)
}

// A cautious step in the litter. Shoulder-to-rump pitch and span,
// centre height and lead, then nose elevation relative to the shoulders.
// 17 intervals at 29.97 Hz, detrended before closing the cycle.
const trail=[
  [125,-124,-61,63,54],[136,-107,-52,38,78],[127,-85,-30,9,95],
  [117,-56,-4,-16,94],[113,-17,3,-37,99],[112,28,-5,-48,123],
  [101,62,-9,-53,132],[72,87,-3,-54,93],[40,95,10,-50,-16],
  [0,94,17,-37,-120],[-72,81,18,-18,-154],[-171,65,25,5,-136],
  [-240,53,37,20,-116],[-244,36,44,29,-105],[-184,-11,37,38,-85],
  [-76,-79,6,49,-43],[43,-123,-34,61,7]
]
export function rabbitStep(q,lane){
  return .001*readTrack(trail,q,lane,true)
}
// Touchdown and release (in the following cycle where necessary).
// One paw reaches again just as the long hind feet come through.
export const trailContact=[[.224,.786],[.549,1.235],[.963,1.617],[.998,1.699]]

// European brown hare crossing ploughed soil. Ten strides aligned to
// hind contact. The last three lanes are the projected near/far forepaw
// and rear-pair reach, in thousandths of the filmed shoulder-rump span.
const lope=[
  [  -17, -114,  -22,  -10,   30, -299, -384,  446], [   20,  -96,  -25,   -9,   63, -252, -333,  430],
  [   62,  -63,  -18,   -8,   79, -179, -240,  327], [  100,  -25,  -10,   -1,   75,  -72, -148,  226],
  [  120,   13,   -6,    9,   67,   52,  -34,  183], [  119,   46,   -5,   13,   45,  120,   68,  138],
  [  103,   70,   -4,   15,   11,   78,  121,   85], [   74,   86,    1,   17,  -22,    4,  126,   31],
  [   40,   93,    8,   14,  -52,  -66,   96,  -11], [   -5,   88,   14,    3,  -66, -132,   50,  -41],
  [  -62,   77,   15,   -9,  -66, -198,  -11,  -61], [ -102,   57,   16,  -14,  -52, -270,  -79,  -47],
  [ -124,   26,   16,  -17,  -30, -339, -160,   29], [ -125,  -19,   11,  -18,  -18, -381, -247,  151],
  [  -96,  -69,    1,  -14,  -18, -374, -328,  280], [  -52, -107,  -10,  -10,   -8, -333, -384,  379]
]
export function hareLope(q,lane){
  return .001*readTrack(lope,q,lane,true)
}
export const lopeContact=[[.332,.794],[.433,.908],[0,.461],[.013,.475]]

// Subset visible throughout the rabbit push, alongside the body.
// Projected spine angle (mrad), back span and hind reach (pixels).
// The far foot is hidden for part of its swing, so only the contact
// portion drives the action. The laboratory ankle fit remains separate.
const spring=[
  [  631,  263,  181], [  586,  268,  179],
  [  523,  281,  175], [  454,  295,  173],
  [  377,  313,  156], [  315,  332,  150],
  [  266,  349,  126], [  237,  368,  112],
  [  198,  373,   89], [  114,  400,   53],
  [   14,  415,   40], [  -75,  440,   22],
  [ -129,  441,   -6], [ -286,  419,  -51],
  [ -385,  378,  -99]
]
export function rabbitPush(t,lane){
  return readTrack(spring,t,lane)
}


// The camera follows the brown rat through the pebbles. Remove the
// background motion and linear trend before mapping the remaining
// pitch, centre height, eye travel and back span onto the smaller rigs.
// Angles in mrad, distances relative to visible back length, x 1000.
const ratWalk=[
  [   -5,  -10,    2,  -35], [    4,  -15,  -19,   37],
  [    1,   -6,   12,   62], [    7,    4,   37,   33],
  [    6,    6,  -14,   28], [   -6,    6,  -45,  -14],
  [   -3,   15,   -1,  -63], [  -11,    9,    2,   -3],
  [   12,    1,   24,   -5]
]
export function ratStep(phase,lane){
  return readTrack(ratWalk,phase,lane,true)*.001
}

// Guinea pig. Median of seven cycles, chin relative to the nostril,
// followed by the corresponding horizontal excursion in pixels x 100.
const cavy=[
  [1000,-438],[981,-320],[788,-90],[519,141],[450,341],[45,625],
  [0,634],[232,240],[490,-129],[671,-163],[807,-285],[834,-390]
]
export function cavyChew(phase,lane){
  return readTrack(cavy,phase,lane,true)*.001
}

// A mouse reaches up against a corn cob. Eye travel relative to one
// kernel, in the 2x working image. Use only the change in posture.
const corn=[
  [    0,    0], [  -27,  -18],
  [  -29,  -22], [  -44,  -24],
  [  -33,  -31], [  -35,  -16],
  [  -29,  -29], [  -30,  -27],
  [  -32,  -28], [  -44,  -17],
  [  -44,  -23], [  -44,  -25],
  [  -43,  -17], [  -44,  -26],
  [  -37,  -30], [  -29,  -34],
  [  -44,  -26]
]
export function mouseReach(t,lane){
  const u=Math.min(1,Math.max(0,t/7.68))
  return -.001*readTrack(corn,u,lane)*(1-u**6)
}

// Side projection of two bounds in snow, with repeated playback
// frames removed. Align by toe-off, full reach and forepaw impact.
// Shoulder pitch (mrad), front and rear reach and height. Foreshortened
// legs use the existing sagittal pole and individual segment lengths.
const flight=[
  [  300,  -38, -478, -352, -263], [  137,  108, -447, -594, -421],
  [    2,  279, -433, -785, -524], [  -64,  469, -417, -720, -405],
  [ -159,  566, -365, -590, -334], [ -255,  585, -358, -493, -366],
  [ -316,  573, -353, -521, -394], [ -346,  481, -367, -359, -473],
  [ -382,  398, -412, -119, -568]
]
export function rabbitAir(t,lane){
  return .001*readTrack(flight,t,lane)
}

// The guinea pig runs across the enclosure in eight 25 Hz frames.
// Detrend the two dorsal edges against the sloping path before using
// their pitch, mean height and silhouette width as a compression cue.
const cavyRun=[
  [-6,9,81],[-3,9,8],[0,0,-41],[31,-12,-4],[20,-12,-56],[-27,-9,-74],[-28,1,-53],[2,15,32]
]
export function cavyStep(phase,lane){
  return .001*readTrack(cavyRun,phase,lane,true)
}

// A mouse leaving food. Vertical positions of the neck and eyes,
// measured relative to the tail base as the first dash begins.
const dart=[
  [2,44],[-19,23],[-13,27],[-36,6],[-35,-11],[3,33],[39,78],[47,86],[46,94]
]
export function mouseStart(t,lane){
  const u=Math.min(1,Math.max(0,t/.32))
  // Fade back into the steady gait. Do not replay the departure on
  // every footfall.
  return (dart[0][lane]-readTrack(dart,u,lane))*(1-u**4)/290
}

// Nose-to-eye and nose-to-ear excursions in a hedgehog searching
// the litter. A projected turn, not an estimate of absolute yaw.
const snout=[
  [   98,   76,  173], [  101,   82,  184],
  [  105,   87,  196], [  112,   94,  211],
  [  117,  100,  222], [  120,   99,  227],
  [  121,   98,  229], [  121,   99,  229],
  [  123,   97,  229], [  119,   98,  225],
  [  115,  102,  221], [  114,  103,  221],
  [  102,  119,  208], [   94,  129,  199],
  [   90,  134,  193], [   75,  142,  172],
  [   71,  146,  167], [   70,  145,  165],
  [   69,  146,  163], [   71,  150,  165]
]
export function hedgehogSearch(t,lane){
  // Recover during a pause, then look back across the same arc.
  const u=Math.min(1,t/6.84)
  const v=t<6.84?u:Math.max(0,(8-t)/1.16)
  return readTrack(snout,t<6.84?v:v*v*(3-2*v),lane)
}

// Beaver. Crest pitch, exposed profile depth and nose height above
// the lower silhouette, relative to visible head length. Remove the
// pan and the gradual change in perspective. Feet were under water.
const crest=[
  [    0,   -1,    4], [    3,  -21,    0],
  [   33,    8,   22], [   -3,  -19,   -2],
  [   18,    6,   24], [  -24,   -6,   -7],
  [  -23,  -24,  -15], [   11,   -7,    3],
  [  -17,  -25,  -21], [  -16,  -30,  -21],
  [  -10,   -8,   -2], [    2,    4,   11],
  [  -12,  -14,  -11], [   -9,   -4,  -15],
  [   -4,  -10,  -12], [   24,   -3,   -7],
  [   17,   23,    7], [   11,    8,    5],
  [   34,    5,   -2], [  -21,   30,    3],
  [  -18,   14,   -3], [   21,   33,   23],
  [   -3,   35,   16], [  -13,    6,   -1]
]
export function swimmingCrest(u,lane){
  return .001*readTrack(crest,u,lane,true)
}

// Red squirrel bounding through snow. Shoulder-to-hip pitch, projected
// separation (pixels), then three successive tangents along the brush.
// Snow hides the feet, so the support solver owns the contacts.
const snow=[
  [   87,   46,  418,   83, -765], [  189,   48,  160,  130, -638],
  [  153,   53, -160, -107, -437], [  -19,   53, -464, -185, -588],
  [ -239,   42, -502, -294, -530], [ -396,   47, -409, -588, -484],
  [ -399,   41, -381, -381, -625], [ -432,   29,  397, -188, -838],
  [ -311,   29,  607, -158, -866], [  -53,   19,  627, -108, -804]
]
export function squirrelBound(u,lane){
  return readTrack(snow,u,lane,true)
}

// A head check between two digs. Eye height above snow and projected
// reach from the shoulder. The paws remain hidden by the edge of the snow.
const uncover=[
  [    0,    0], [    0,    0],
  [    0,    0], [    0,    0],
  [   14,   69], [  403,  222],
  [  542,  292], [  569,  278],
  [  528,  292], [  528,  306],
  [  542,  306], [  431,  264],
  [  125,  139], [   42,   69],
  [   28,  111], [   83,  167],
  [  236,  222], [  278,  236],
  [  278,  264], [  292,  236],
  [  292,  250], [  333,  222],
  [   97,   69], [    0,    0]
]
export function squirrelLook(t,lane){
  return .001*readTrack(uncover,t,lane)
}
