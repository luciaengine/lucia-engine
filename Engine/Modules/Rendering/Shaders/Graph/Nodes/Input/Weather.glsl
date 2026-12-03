// @category Input/Environment
// @version 1

// @sgnode SceneWeather
// @display "Scene Weather"
// @out rain "Rain"
// @out wetness "Surface Wetness"
// @out snow "Snow"
// @stage any
void SG_SceneWeather(out float rain, out float wetness, out float snow)
{
#ifdef GE_SCENE_WEATHER
    rain = Light.uClimate.x;
    wetness = Light.uClimate.y;
    snow = Light.uClimate.z;
#else
    rain = 0.0;
    wetness = 0.0;
    snow = 0.0;
#endif
}
