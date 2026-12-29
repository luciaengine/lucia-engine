// Landmark-derived posture cues for the companion rigs.
// Samples are normalized against body length and fitted with smooth
// interpolation; they change the head / trunk target, while the existing
// stance solver still owns paw contacts and segment lengths.
const catApproach=[
  [0,.215],[.14,.36],[.36,.55],[.62,.72],[.92,.78],[1.3,.76]
]
const collieCreep=[
  [0,.78],[.45,.80],[1.05,.84],[1.7,.86],[2.5,.83],[3.3,.81]
]
// Head-to-neck image-space offset (in body lengths) traced from the
// side-view fox approach; positive means the muzzle sits below the neck.
const foxNoseDrop=[
  [0,.261],[.5,.249],[1,.186],[1.5,.115],[2,.046],[2.5,-.012],[3,-.042],[3.5,-.025]
]
// Rig-space gaze correction fitted against the source offsets above and the
// neutral fox head pose. The source coordinates are camera-down positive;
// these values are the correction passed into the existing head joint.
const foxHeadTilt=[
  [0,1.245],[.5,1.211],[1,.710],[1.5,.157],[2,-.211],[2.5,-.441],[3,-.613],[3.5,-.633]
]
// Side view, 25 fps. Relative gape and the pitch of the eye-to-nose
// line in milliradians. The second call closes while the head is still up.
export const barkCycle=[
  [  0,  0], [ 12,-83], [ 28,-55], [ 56,-14],
  [ 52,-45], [ 48, 32], [ 68,301], [100,567],
  [ 47,298], [  0,146], [  0, 68], [  7, 14],
  [  8,  0], [ 11, 39], [ 27, 29], [ 13,-79],
  [ 33,-92], [ 30,-134], [ 33,-124], [ 32,-87],
  [ 34,-12], [ 80,331], [ 81,540], [ 61,521],
  [  0,216], [  4,161], [  0, 75], [  0,  0],
  [  0,  0],
]

// Pitch of the trunk (mrad) and projected nose clearance / hip height
// (per mille) while quartering a scent across leaf litter.
export const puppySniff=[
  [207,339], [152,382], [207,324], [233,235],
  [257,267], [281,255], [351,238], [293,228],
  [298,260], [214,246],
]

// Shepherd turning over a scent. Ground-relative trunk pitch, projected
// nose clearance and shortening of the nose-to-withers projection. The
// last lane controls the sweep. It cannot determine metric depth.
export const groundScent=[
  [339, 39,417], [322, 16,423], [313, 10,442], [292, 19,408],
  [321, 11,311], [384,-16,277], [423,-31,283], [447,-46,278],
  [464,-46,245], [466,-29,195], [480,  6,150], [494, 30,113],
  [499, 55, 87], [502, 23, 66], [463, -2, 52], [391,114, 57],
  [352,113, 88], [410, 87,143], [477, 86,209], [437,132,257],
  [370,140,273], [384, 75,264], [379,115,259], [348, 60,270],
  [332,  9,313],
]

// Median projected tip angle relative to the back during three tail
// reversals in an alert dachshund. Local tangents delay along the chain.
export const tailWag=[
  [-414], [-407], [-293], [-163], [-94], [ 63], [291], [418],
  [606], [579], [357], [-115], [-141], [-166], [-224], [-298],
]

// Local lawn approach. Torso pitch and withers-to-muzzle slope in
// thousandths. Grass concealed the paws, so those remain contact-solved.
export const catStalk=[
  [  4,232], [ 21,368], [ 40,463], [ 41,516],
  [ 29,596], [ 23,658], [ 65,585], [125,405],
  [122,335], [ 92,388], [ 80,427], [ 79,419],
  [ 83,388], [ 98,345], [111,256], [ 99,181],
  [ 98,183], [133,231], [141,291], [107,327],
  [ 76,326], [ 57,297], [ 54,223], [ 79,115],
  [109, 53],
]

// Lateral leap. Back pitch, forepaw reach, descent and near/far
// separation, head pitch, projected back length and tail direction.
// Angles in mrad, lengths in thousandths of maximum withers–rump span.
export const pounceTrack=[
  [  72, 175, 345, 153,-111, 621, -22], [  79, 175, 350, 158,-130, 644,  22],
  [  71, 169, 350, 186, -96, 678, 111], [  71, 164, 350, 198,-115, 712, 185],
  [  73, 158, 362, 203,-161, 734, 219], [  68, 175, 373, 198,-197, 763, 240],
  [  50, 299, 384, 158,-115, 825, 241], [  39, 362, 407, 136,-101, 864, 195],
  [  31, 362, 435, 136,-171, 870, 161], [  57, 407, 446, 124,-207, 910, 320],
  [ 105, 486, 446, 107,-231,1000, 559], [  94, 480, 475,  96,-268,1000, 556],
  [  10, 441, 480,  68,-212, 927, 391], [ -51, 407, 508,  56,-209, 881, 227],
  [ -97, 367, 554,  62,-260, 825, 115], [-148, 333, 576,  79,-293, 791, -14],
  [-220, 305, 588, 192,-299, 780,-195], [-282, 277, 582, 266,-294, 763,-326],
  [-330, 226, 571, 322,-251, 706,-354], [-375, 153, 548, 407,-176, 599,-341],
  [-406,  85, 537, 418,-156, 571,-344],
]

function fitted(samples,seconds) {
  if(seconds<=samples[0][0])return samples[0][1]
  const last=samples.length-1
  if(seconds>=samples[last][0])return samples[last][1]
  let i=0
  while(i<last-1&&seconds>samples[i+1][0])i++
  const [a,x]=samples[i],[b,y]=samples[i+1]
  const u=(seconds-a)/(b-a),s=u*u*(3-2*u)
  return x+(y-x)*s
}

// `seconds` is the action clock supplied by wildlife-motion. Cat stalking
// folds from a walk into a long low approach; a working collie holds a lower,
// nearly level line while making a small head-height correction.
export function companionLookDown(key,gait,seconds) {
  const t=Number.isFinite(seconds)?Math.max(0,seconds):0
  if(gait==='stalk'&&(key==='lynx'||key==='wildcat'||key.endsWith('-cat')||key.endsWith('kitten')))
    return fitted(catApproach,t)
  if(gait==='herd'&&key==='border-collie')return fitted(collieCreep,t)
  return 0
}

export function foxHeadDip(key,gait,seconds) {
  if(key!=='red-fox'||gait!=='stalk')return 0
  const t=Number.isFinite(seconds)?Math.max(0,seconds):0
  return fitted(foxHeadTilt,t)
}

// The seated cat's near paw, muzzle and ear base. 50 paired samples over
// 100 source frames. Projected paw reach, lift, nose height, cheek overlap,
// lick and head turn are compact signed percentages. The paw/cheek overlap
// is a guide to lateral contact, not a reconstruction of hidden depth.
export const groomCycle=[
  [ 77, 13, 16,  0,  4, 25], [ 73, 13, 59,  0, 23, 30], [ 39, 26, 84,  3, 67, 38],
  [-12, 60, 76, 17, 76, 58], [-41, 86, 22, 49, 45, 77], [-35, 80,-22, 59, 13, 71],
  [ -1, 46,-36, 36,  2, 31], [ 48, 20,-16, 11,  0,-15], [ 71,  9,  3,  2,  6,-36],
  [ 72, 18, 39,  0, 28,-23], [ 46, 31, 81,  0, 69,-12], [  5, 52,107,  2, 79, -2],
  [-21, 78, 93, 12, 52, 15], [-25, 85, 35, 32, 20, 28], [ -9, 65, -6, 31,  5, 24],
  [ 19, 31,-16, 15,  0, -1], [ 44,  3, -5,  4,  0,-29], [ 52,-15,  5,  0,  4,-39],
  [ 41,-25, 20,  0, 18,-33], [ 13,-16, 32,  2, 46,-14], [-26, 19, 29, 15, 72,  9],
  [-63, 62,-10, 50, 57, 39], [-85, 87,-64, 83, 19, 50], [-80, 86,-87, 83,  3, 22],
  [-38, 45,-58, 51,  0,-28], [  7,  7,-25, 16,  1,-58], [ 12,-19,-11,  3,  9,-52],
  [ -9,-23,  9,  1, 35,-41], [-40,  1, 22,  4, 68,-37], [-70, 28, 21, 16, 69,-22],
  [-80, 38, -8, 34, 28,  6], [-70, 33,-45, 48,  6, 24], [-42, 14,-67, 42,  0, 14],
  [-12, -5,-59, 23,  0,-22], [ 14,-13,-48, 10,  0,-40], [ 31,-21,-49,  4,  0,-43],
  [ 35,-36,-62,  2,  0,-42], [ 28,-66,-72,  1,  0,-37], [ 20,-96,-76,  0,  1,-17],
  [  7,-101,-75,  0,  8,  2], [ -7,-81,-66,  0, 31, 17], [-21,-54,-42,  2, 68, 33],
  [-39,-26,-28,  7, 85, 48], [-58, -3,-21, 16, 70, 58], [-64, 15,-43, 36, 24, 73],
  [-51, 15,-78, 50,  5, 82], [-26, 11,-89, 45,  0, 80], [  6, -2,-75, 23,  0, 64],
  [ 34, -9,-49,  7,  0, 39], [ 56, -3,-27,  1,  0, 30],
]

// Penning walk at the edge of a flock. Back angle, slope from the withers
// to the nose and visible eye-to-nose angle, in thousandths. Both paws and
// the far shoulder can disappear behind the body. Keep contacts in the rig.
export const colliePressure=[
  [-30,117,563], [-72, 96,576], [-75,181,681],
  [-38,200,692], [-10,280,680], [ 54,250,681],
  [ 72,146,587], [137,155,563], [138,158,574],
  [167,424,698], [377,422,680], [420,314,631],
  [276,262,666], [194,195,689], [216,182,579],
  [237, 99,526],
]

// Median lower lip, head tilt and delayed tongue-tip descent after
// subtracting the slow turn. Thousandths of a radian or muzzle length.
export const pantBreath=[
  [ -2, -1, 8], [ -8, -1, 4], [-12,  0, 2],
  [-13,  2, 0], [-10,  2,-1], [ -6,  2,-2],
  [  1,  1,-2], [  7,  1,-4], [ 13,  0,-4],
  [ 14, -1,-4], [ 10, -1, 1], [  4, -2, 4]
]
