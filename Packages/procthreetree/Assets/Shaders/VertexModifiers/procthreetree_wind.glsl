// Vertex modifier: ProcThreeTree (TreeGen Studio) wind sway & leaf flutter.
// Derived from SamG-Coder/ProcThreeTree src/wind.js (MIT License).
// Copyright (c) 2026 SamG-Coder and contributors.
//
// @deformationEnvelope 0.36 scaledBy=windStrength
// @property vec4 windStrength default=0,0,0,0
// @property vec4 windParams default=1,1,10,0
// @property float useSceneWindVolumes default=1.0
// @property float allowRootPin default=0.0
// @property float plantMotion default=0.0

#include "Includes/plant_motion.glsl"

vec3 ModifyVertex(vec3 position, InstanceData inst)
{
    return GE_ApplyPlantMotion(position, inst);
}
