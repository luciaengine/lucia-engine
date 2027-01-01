// The strip mesh follows crown gusts at its row boundaries.
// @deformationEnvelope 0.36 scaledBy=windStrength
// @property vec4 impostorBounds "Impostor Bounds" default=0,0,0,1 group=Impostor
// @property vec4 windStrength default=0,0,0,0
// @property vec4 windParams default=1,0,10,0
// @property float useSceneWindVolumes default=1.0

#define GE_PLANT_CARD
#include "Includes/plant_sway.glsl"
#include "Includes/impostor_card_vertex.glsl"
