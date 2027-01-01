// Impostor card vertex modifier: places the corners of eight horizontal strips on the plane
// that faces the instance's viewer, centred on the impostor sphere and as wide as it.
// Object space; the adapter applies the instance transform.
//
// ModifyInstance writes custom0 for Surfaces/impostor.glsl: xy the octahedral code of the
// direction from the sphere center toward the viewer in the object's frame, zw the cosine and
// sine of the object's yaw. The viewer comes from the pass's rebased view-projection: the eye of
// a perspective pass, and the direction toward the light of an orthographic (cascade) pass, so a
// cascade draws the card that the light sees.
//
// The card moves with the view, never with the animation clock:
// @deformationClock none
// Every strip corner lies inside the mesh's impostorBounds sphere (zero culling expansion):
// @deformationEnvelope 0
//
// @property vec4 impostorBounds "Impostor Bounds" default=0,0,0,1 group=Impostor

#include "Includes/impostor_card_vertex.glsl"
