import { readTrack } from './stride-tracks.js'
import { clamp, mod, smooth } from './frame.js'

// Six tangent angles relative to the swimming axis, divided by the peak
// tail deflection, in thousandths. Both fins and trunk ride the same wave.
// A carp is the cyprinid proxy for the roach. See docs/MOTION.md.
const stroke=[
  [   26,   -8,    3,  129,  512, 1000], [   56,  -15,  -26,   50,  323,  926],
  [   83,  -16,  -74,  -28,  114,  664], [   93,   -5, -107, -129,  -79,  307],
  [   89,   11, -115, -224, -272,  -53], [   57,   28,  -99, -312, -464, -376],
  [   18,   43,  -63, -363, -640, -646], [  -26,   49,  -11, -339, -730, -848],
  [  -73,   31,   72, -220, -661, -910], [  -61,   -6,   87,  -25, -399, -784],
  [  -35,  -12,   58,  125,  -61, -483], [  -40,   -1,   48,  202,  195, -162],
  [  -67,   -7,   66,  258,  352,    9], [  -74,  -28,   79,  315,  506,  135],
  [  -44,  -36,   59,  320,  649,  425], [   -2,  -25,   25,  240,  655,  795]
]
export function swimBend(u,link){
  return .001*readTrack(stroke,u,link,true)
}

// Stickleback. Relative fore/aft position of the visible pectoral fan,
// pooled across two beats. Its outward roll is a rig constraint.
const fan=[[82],[81],[83],[93],[100],[105],[111],[112]]
export function scull(u){
  return clamp((readTrack(fan,u,0,true)-81)/31)
}

// Eye-to-peduncle direction in milliradians. Remove the resting bias
// in the camera view. The dive ends behind a shell, so ease back to
// the beginning of the hover for the next pass.
const hover=[[-158],[-188],[-174],[-162],[-147],[-125],[-118],[-122],[-124],[-104],[-86],[-91],[-79]]
const dip=[[-79],[-142],[-226],[-333],[-433],[-467],[-499],[-517],[-531],[-552],[-560],[-558],[-563]]
export function sticklePitch(t,stationary){
  // The hover occupies 66 frames, the dip another 42 at 25 fps.
  const at=mod(t+2.06,5.9)
  const angle=at<2.64?readTrack(hover,at/2.64,0):stationary?
    -79-79*smooth(2.64,5.9,at):at<4.32?
    readTrack(dip,(at-2.64)/1.68,0):-563+405*smooth(4.32,5.9,at)
  const pitch=(angle+126)*.001
  return pitch-.23*Math.min(0,pitch+.062)
}
