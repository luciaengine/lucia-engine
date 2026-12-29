// Heavy transverse-sequence gallop of an adult bison.
//
// Measured, by hand, on two consecutive strides (36 frames) of a filmed
// American bison in side view: touchdown and release of all four hooves,
// stride period, travel per stride, the height of the withers, the croup
// and the horn base, and the pitch of the head. The scale comes from the
// proportions of the trunk, so lengths and speed carry about 10 %.
//
// Estimated, because hair and mass hide them: pelvic tilt, flexion of the
// back, the glide of the shoulder blades, roll, and the joint angles in
// swing. Those follow the timing of the measured contacts. The two sides
// of the body were assigned near and far, not verified from the front.
// See docs/MOTION.md for the source.
//
// Swing rows, evenly spaced from release to the next print, thousandths:
// travel between prints, clearance in wither heights, foot pitch and the
// angle of the cannon measured upwards from the fetlock (milliradians).
const trailFore=[
  [0,0,-870,418],[22,14,-969,495],[58,32,-1201,518],[110,59,-1472,569],
  [176,92,-1685,677],[254,128,-1750,810],[336,157,-1750,918],
  [419,169,-1750,925],[504,168,-1750,750],[588,157,-1650,345],
  [670,140,-1392,-68],[748,117,-1042,-361],[820,90,-663,-479],
  [883,61,-317,-441],[936,34,5,-357],[975,12,67,-296],[1000,0,0,-251]
]
const leadFore=[
  [0,0,-870,319],[22,28,-969,414],[58,63,-1201,469],[109,107,-1472,559],
  [175,152,-1685,699],[253,189,-1750,876],[336,204,-1750,1047],
  [419,199,-1750,1133],[504,186,-1750,947],[588,167,-1650,532],
  [671,143,-1392,62],[749,116,-1042,-285],[821,87,-663,-477],
  [884,59,-317,-528],[936,32,5,-477],[976,11,67,-468],[1000,0,0,-450]
]
const firstHind=[
  [0,0,-870,613],[22,12,-913,636],[59,27,-1013,575],[112,47,-1130,455],
  [178,72,-1222,303],[253,102,-1250,139],[335,125,-1250,-34],
  [418,133,-1246,-221],[504,131,-1167,-398],[589,123,-1012,-546],
  [673,108,-806,-650],[752,90,-579,-708],[824,69,-357,-727],
  [887,47,-165,-720],[939,26,43,-684],[977,9,67,-657],[1000,0,0,-629]
]
const secondHind=[
  [0,0,-870,265],[23,12,-913,318],[62,27,-1013,307],[115,47,-1130,247],
  [180,72,-1222,153],[256,102,-1250,45],[336,125,-1250,-79],
  [419,133,-1246,-225],[504,131,-1167,-372],[588,123,-1012,-502],
  [671,108,-806,-610],[749,90,-579,-688],[821,69,-357,-736],
  [884,47,-165,-757],[936,26,43,-742],[976,9,67,-727],[1000,0,0,-697]
]

export const bisonGallop={
  // Left fore, right fore (leading), left hind, right hind.
  timing:[.33,.557,0,.263],duty:[.34,.362,.44,.355],
  advance:[-.067,-.041,-.103,-.036],
  limbs:[trailFore,leadFore,firstHind,secondHind],
  // Trunk pitch, rise, neck angle about its mean, head pitch, then the
  // pelvis and the chest relative to the trunk and their fore-aft travel.
  body:[
    [-9,-6,177,129,216,-85,42,-35],[24,-8,178,147,189,-74,43,-21],
    [54,-14,150,115,130,-51,36,-4],[80,-18,102,41,60,-24,27,14],
    [100,-20,42,-45,-4,2,17,29],[107,-22,-25,-112,-55,22,8,38],
    [91,-28,-90,-155,-96,38,-2,41],[51,-34,-143,-186,-131,52,-15,36],
    [-3,-37,-175,-213,-161,63,-30,26],[-53,-36,-179,-228,-178,70,-43,14],
    [-83,-32,-154,-215,-170,67,-48,3],[-91,-30,-106,-171,-128,51,-44,-8],
    [-87,-30,-43,-110,-51,20,-29,-20],[-77,-27,26,-47,45,-18,-8,-31],
    [-63,-19,93,15,137,-54,15,-40],[-40,-10,147,77,199,-78,33,-42]
  ]
}
