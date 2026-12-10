// @category Input/Environment
// @version 1

// @sgnode ObjectWeathering
// @display "Object Weathering"
// @param instance "Instance Weathering" default=sIn.objectWeathering
// @out wetness "Object Wetness"
// @out rust "Rust"
// @stage fragment
void SG_ObjectWeathering(vec3 instance, out float wetness, out float rust)
{
    wetness = instance.z > 0.5 ? instance.x : 0.0;
    rust = instance.z > 0.5 ? instance.y : 0.0;
}
