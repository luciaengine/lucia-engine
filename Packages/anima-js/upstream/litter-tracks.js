import { readTrack } from './stride-tracks.js'
import { mod } from './frame.js'

// Head travel is visibly intermittent, including a pause as the tail
// catches up. Displacements from uniform progression at seven material
// stations in thousandths of body length, tail first. See docs/MOTION.md.
const travel=[
  [ -8, -8,-21,-22,-14,  9,  7],[-19,-19,-30,-23, -7, 11, -2],
  [-30,-29,-33,-17,  4, 11, -8],[-40,-37,-25, -2, 18, 11, -8],
  [-43,-38,-12, 17, 28, 10, -2],[-30,-30,  3, 31, 30,  8,  3],
  [-12,-16, 16, 34, 23, -1, -3],[  4, -1, 25, 27, 12,-13,-13],
  [ 22, 14, 25, 17,  0,-22,-19],[ 36, 27, 22,  7,-10,-25,-15],
  [ 41, 36, 19, -2,-17,-19, -7],[ 35, 34, 13, -8,-18,-10,  3],
  [ 25, 28,  8,-11,-15,  0, 12],[ 15, 23,  3,-12,-11,  8, 18],
  [  7, 13, -4,-16,-11, 12, 20],[  0,  3,-12,-20,-14, 11, 15]
]
// Centreline relief relative to the line of travel. Evaluate at the
// moving station's position on the trail so the held rings stay put.
const trail=[[11],[8],[24],[30],[25],[11],[-5],[-12],[-28],[-30],[-28],[-20],[-11],[-5],[1],[8]]
export const crawlPeriod=162*1.001/30,advance=.185
export function litterPath(x){
  return .001*readTrack(trail,mod(x/1.12,1),0,true)
}
export function peristalsis(clock,keys,stations){
  const u=mod(clock,1)
  for(let i=0;i<7;i++)keys[i]=.001*readTrack(travel,u,i,true)
  const n=stations.length-1
  for(let i=0;i<=n;i++){
    const p=6*i/n,j=Math.min(5,Math.floor(p)),f=p-j
    const a=keys[j?j-1:0],b=keys[j],c=keys[j+1],d=keys[Math.min(6,j+2)]
    stations[i]=.923*(i/n-.5)+b+.5*f*(c-a+f*(2*a-5*b+4*c-d+f*(3*(b-c)+d-a)))
  }
}

// Overhead view of Lampyris noctiluca moving across bark. Forward and
// lateral position relative to the first thorax mark (body lengths),
// heading, neck, then three abdominal directions (radians), and
// projected shortening. All columns in thousandths. Larval proxy.
const traverse=[
  [  0,  0,   0,121,-114,-321,-139,  0],[ 53, 21, -28,112, -87,-277, -98,-12],
  [ 90, 31,-161,169,-142,-419,-217,-36],[172, 23,-323,209,-161,-490,-331, -5],
  [256, 38,-295,161, -99,-380,-249, 29],[313, 74, -61, 52,  31,-101,  51, 64],
  [384, 88,-106, 94, -18,-136,  42, 77],[415, 82,-211,127, -64,-221, -39, -1],
  [470, 95,-214,119, -58,-242, -32,-48],[552, 94,-346,177,-105,-327,-141, -8],
  [549,113,-216,114, -32,-189, -11, -7],[537,151, 140, 10, 117, 129, 360,  0],
  [513,186, 449,-22, 198, 383, 683, -8],[519,251, 666,-18, 230, 533, 852, 14],
  [533,302, 543, 83,  83, 323, 675,  3],[571,326, 327,138, -30,  42, 391,-84],
  [607,333, 165,164, -91,-166, 152,-87]
]
// Rear pitch relative to the middle plates in the oblique view.
const arch=[[111],[180],[217],[316],[397],[462],[502],[527],[506],
  [452],[462],[434],[357],[295],[336],[435],[490]]
export function glowTrace(u,lane){
  return .001*(lane===8?readTrack(arch,u,0):readTrack(traverse,u,lane))
}
// The right front tarsus comes forward at f90, 132, 174.
// The middle leg follows 14–16 frames later. The occluded
// side is synthesized, half a cycle out of phase. Angles within
// a step are authored to avoid intersections under the plates.
const legArc=[[93],[77],[52],[25],[0],[-13],[-32],[-54],[-76],[-89],[-54],[46]]
export function glowStep(u){
  return .01*readTrack(legArc,u,0,true)
}
