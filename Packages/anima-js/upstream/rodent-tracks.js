import {readTrack} from './stride-tracks.js'

// Bonnan et al., S1. Circular regression of 1,378 XROMM samples.
// Average trials for each animal before combining the three rats.
// In milliradians, shoulder roll and abduction relative to the cycle
// mean, shoulder retraction, elbow opening and loss of pronation.
const overground=[
  [   16,   21,-1325, 1577,    6], [   43,   27,-1184, 1529,    0],
  [   62,   24,-1015, 1465,    0], [   79,    0, -823, 1404,   -1],
  [   80,    2, -638, 1363,   -1], [   62,   34, -495, 1364,    0],
  [   64,   43, -373, 1378,    0], [   54,   31, -267, 1409,    0],
  [   26,   31, -175, 1467,    0], [  -37,   12,  -96, 1538,   23],
  [   -4,   24,  -69, 1675,   -1], [   -9,   15,  -32, 1778,   -4],
  [  -15,   15,   25, 1866,   -3], [  -11,  -11,  116, 1787,   40],
  [  -13,  -61,  175, 1370,  159], [  -37,  -64,    0, 1005,  214],
  [ -117,  -55, -390,  892,  220], [ -106,  -68, -761, 1006,  161],
  [  -76,  -25,-1108, 1216,   85], [  -59,    9,-1302, 1440,   28]
]
export function ratArm(part,lane){
  return .001*readTrack(overground,part,lane,true)
}

// Mendes et al. Video S6. Five overground strides aligned to LF.
// Snout displacement in body lengths and yaw at the head, rump and tail.
// The rump yaw uses the two caudal marks in the body-locked view.
const walk=[
  [    0,   -1,    4,  -33,   48], [    3,   -3,   -2,  -49,    3],
  [   11,   -6,  -15,  -46,  -45], [   12,   -5,  -28,  -27,  -72],
  [   16,    0,  -32,  -10,  -79], [   13,    3,  -28,    7, -112],
  [    8,    2,  -20,   25,  -99], [    3,    1,   -9,   44,  -86],
  [   -1,   -2,    0,   50,  -70], [   -5,   -4,    7,   19,  -12],
  [   -8,   -2,   14,  -17,   15], [  -10,    2,   19,   15,   72],
  [  -11,    4,   23,   42,  101], [   -9,    5,   21,   43,  117],
  [   -9,    4,   22,   28,  111], [   -4,    1,   14,   -3,   84]
]
export function mouseTread(q,lane){
  return .001*readTrack(walk,q,lane,true)
}

// Lemieux et al. Video 4. Eight bounds from the treadmill side view.
// Relative length, pitch, centre rise, dorsal arch and nose height.
// Distances use projected body length, angles are in milliradians.
const bound=[
  [   11,  -51,    5,   -4,    8], [   -7,  -85,   -1,   -2,   12],
  [  -42,  -77,   -3,    4,   20], [  -52,  -61,   -5,    8,   20],
  [  -54,  -41,   -6,   11,   14], [  -48,  -22,   -8,   10,    8],
  [  -41,   -6,   -7,    9,    6], [  -33,   10,   -7,    4,    0],
  [  -23,   29,   -7,    5,   -3], [  -19,   52,   -4,    4,   -6],
  [   -7,   69,   -3,    4,  -10], [    9,   72,   -3,    0,  -10],
  [   20,   68,    0,    0,  -10], [   32,   59,    1,   -1,  -11],
  [   42,   44,    4,   -3,  -12], [   44,   23,    4,   -7,  -13],
  [   58,    6,    8,   -9,  -11], [   64,   -9,    9,  -10,   -6],
  [   70,  -22,    8,  -10,    1], [   45,  -37,    5,   -6,    5]
]
export function mouseBound(q,lane){
  return .001*readTrack(bound,q,lane,true)
}
