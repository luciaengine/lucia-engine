import { clamp, smooth } from './frame.js'
import { readTrack } from './stride-tracks.js'

// Yellowstone side view, one knot per picture from 789 to 816.
// Trunk pitch, neck inclination, head pitch and two brush tangents in
// milliradians. Fore and hind ankle offsets from the girdles (forward,
// down, thousandths of standing height) and distal tilt follow. The
// shoulder starts up while the eyes are still locked on the target.
// Compress the final inversion for a solid landing. Contact hides the
// wrists in snow and breaks the silhouette of the raised hindquarters.
const dive=[
  [115,11,-944,-762,-318, -167,705,-421, 317,613,-1020],
  [137,20,-941,-702,-311, -179,667,-381, 310,564,-1074],
  [142,64,-907,-615,-314, -111,598,-316, 285,536,-1091],
  [191,172,-861,-496,-351, -121,619,-273, 190,499,-1100],
  [315,421,-828,-323,-408, -156,688,-189, 121,500,-1058],
  [465,586,-818,35,-449, -135,929,-127, 17,505,-921],
  [616,533,-863,174,-333, -7,871,-118, -50,597,-506],
  [704,263,-969,254,-149, 98,738,81, -98,774,-279],
  [699,-18,-1076,226,-131, 146,609,297, -51,917,-176],
  [624,-215,-1126,-77,-311, 139,551,412, -27,928,-253],
  [512,-397,-1181,-438,-561, 129,537,436, 86,892,-438],
  [369,-530,-1227,-512,-657, 91,547,371, 204,823,-623],
  [218,-656,-1274,-564,-652, 60,555,395, 262,785,-731],
  [57,-804,-1333,-562,-511, 44,557,449, 276,759,-747],
  [-84,-904,-1392,-524,-396, 32,546,491, 231,762,-706],
  [-237,-993,-1408,-449,-305, 24,532,534, 169,779,-662],
  [-383,-1085,-1391,-408,-247, 43,527,572, 117,793,-546],
  [-516,-1155,-1340,-338,-196, 88,514,602, 79,821,-481],
  [-631,-1127,-1284,-229,-136, 121,511,601, 44,849,-449],
  [-736,-943,-1193,-91,-67, 151,518,497, -14,842,-444],
  [-709,-738,-1089,93,-131, 136,509,347, -88,724,-464],
  [-622,-594,-1001,248,-152, 108,491,245, -203,601,-498],
  [-557,-555,-968,483,-54, 117,498,97, -326,519,-543],
  [-492,-616,-948,738,423, 105,514,-56, -353,527,-599],
  [-416,-764,-917,837,802, 92,525,-201, -281,599,-639],
  [-339,-866,-887,657,1051, 84,552,-246, -139,734,-668],
  [-297,-898,-859,331,753, 75,559,-275, -23,841,-625],
  [-291,-903,-842,-21,279, 65,561,-276, 24,857,-548]
]

// Match the end velocities of a free parabola with grounded compression.
// The measured last hind push is picture 797, first snow contact 808.7.
const land=[
  [853],[831],[804],[786],[813],[882],[972],[1092],[1284],
  [1500],[1671],[1797],[1879],[1915],[1906],[1853],[1754],[1611],
  [1422],[1189],[948],[844],[831],[832],[846],[858],[864],[871]
]
export function mouseDive(f,out){
  const pic=11.7*f
  const at=clamp((pic+8)/27)
  out.mix=smooth(-11,-6.76,pic)*(1-smooth(18.9,25,pic))
  out.pitch=.001*readTrack(dive,at,0)
  out.neck=.001*readTrack(dive,at,1)
  out.gaze=.001*readTrack(dive,at,2)
  out.brush=.001*readTrack(dive,at,3)
  out.tip=.001*readTrack(dive,at,4)
  out.height=.001*readTrack(land,at,0)
  out.frontX=.001*readTrack(dive,at,5)
  out.frontDown=.001*readTrack(dive,at,6)
  out.frontTilt=.001*readTrack(dive,at,7)
  out.backX=.001*readTrack(dive,at,8)
  out.backDown=.001*readTrack(dive,at,9)
  out.backTilt=.001*readTrack(dive,at,10)
  return out
}
