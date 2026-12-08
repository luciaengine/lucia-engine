// @category Input/Environment
// @version 1

// @sgnode ObjectWeathering
// @display "Object Weathering"
// @param instance "Instance Data" default=sIn.custom0
// @out wetness "Object Wetness"
// @out rust "Rust"
// @stage fragment
void SG_ObjectWeathering(vec4 instance, out float wetness, out float rust)
{
    wetness = instance.w == -2.0 ? instance.x : 0.0;
    rust = instance.w == -2.0 ? instance.y : 0.0;
}
