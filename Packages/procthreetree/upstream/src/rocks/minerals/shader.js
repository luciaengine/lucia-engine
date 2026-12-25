import { mineralLooks } from './catalog.js'

// Metals and gems need something to reflect. The Studio has no environment
// map, so derive a soft studio surround from the scene's own hemisphere light.
// A scene with an environment map keeps its true reflections.
const surround = /* glsl */ `
uniform float mineralClarity;
uniform float mineralPages;
uniform float mineralFacets;
vec3 mineralSky(vec3 r, float blur) {
  #if NUM_HEMI_LIGHTS > 0
    vec3 sky = hemisphereLights[0].skyColor, ground = hemisphereLights[0].groundColor;
  #else
    vec3 sky = ambientLightColor + .4, ground = sky * .5;
  #endif
  float turn = atan(r.z, r.x);
  float soft = .06 + .5 * blur;
  vec3 c = mix(ground * .3, sky * .46, smoothstep(-.35 - soft, .45 + soft, r.y));
  c *= 1. - .62 * (1. - blur) * (1. - smoothstep(0., .1 + soft, abs(r.y - .04)));
  float window = smoothstep(.1 - soft, .1 + soft, sin(turn * 3. + .7)) * smoothstep(.12 - soft, .2 + soft, r.y) * smoothstep(.98, .72, r.y);
  float top = smoothstep(.8 - soft, .9 + soft, r.y);
  return c + sky * (.95 * window + .8 * top) * mix(1., .5, blur);
}`
const light = /* glsl */ `
{
  // Keep the sun's highlight on a flat face below a pure white sheet.
  float mPeak = max(reflectedLight.directSpecular.r, max(reflectedLight.directSpecular.g, reflectedLight.directSpecular.b));
  reflectedLight.directSpecular *= .55 / (.55 + mPeak);
  vec3 mView = normalize(vViewPosition);
  vec3 mNormal = inverseTransformDirection(normal, viewMatrix);
  vec3 mLook = inverseTransformDirection(mView, viewMatrix);
  float mFacing = clamp(dot(normal, mView), 0., 1.);
  float mGem = mineralClarity * mix(1., step(vMapUv.y, .5), mineralPages) * (1. - metalnessFactor);
  #ifdef USE_AOMAP
    float mShade = mix(.35, 1., ambientOcclusion);
  #else
    float mShade = 1.;
  #endif
  #ifndef USE_ENVMAP
    vec3 mF0 = mix(vec3(.045), diffuseColor.rgb, metalnessFactor);
    vec3 mF = mF0 + (1. - mF0) * pow(1. - mFacing, 5.) * (1. - roughnessFactor);
    reflectedLight.indirectSpecular += mineralSky(reflect(-mLook, mNormal), roughnessFactor) * mF * mShade * RECIPROCAL_PI * mix(2.1, 3.1, metalnessFactor);
  #endif
  // Light that enters a clear crystal bounces off its far faces. Each facet
  // looks into a different part of the surround, as in a real specimen.
  // Use the true face, not its fine relief, or the far side would flicker.
  vec3 mFlat = inverseTransformDirection(nonPerturbedNormal, viewMatrix);
  vec3 mIn = refract(-mLook, mFlat, .65);
  vec3 mCell = mIn * 2.6 + mFlat * 1.7 + vMapUv.xyx * vec3(9., 7., 5.);
  vec3 mBack = mineralFacets > .5 ? normalize(floor(mCell) + .5) : normalize(mIn + .4 * mFlat);
  vec3 mOut = reflect(mIn, mBack);
  vec3 mBody = diffuseColor.rgb * (.75 + .25 * diffuseColor.rgb);
  float mThin = pow(1. - mFacing, 2.);
  reflectedLight.directDiffuse *= 1. - .6 * mGem;
  reflectedLight.indirectDiffuse *= 1. - .5 * mGem;
  reflectedLight.indirectDiffuse += mGem * mShade * RECIPROCAL_PI * (mBody * mineralSky(mOut, mix(.7, .12, mineralFacets)) * 2.4 + diffuseColor.rgb * mineralSky(-mLook, .8) * mThin * .9);
}`
// The Studio keeps one material while the recipe changes, even to another
// mineral, so read the settings live. Rocks get the same uniforms unused.
export function mineralUniforms(shader, p) {
  const live = (read) => ({
    get value() {
      const look = mineralLooks[p.species]
      return look ? read(look) : 0
    },
  })
  const whole = (look) => look.layout === 'solid' || look.layout === 'botryoid'
  const rounded = (look) => look.layout === 'balls' || look.layout === 'nodule' || look.form === 'puff'
  shader.uniforms.mineralClarity = live(() => p.clarity)
  shader.uniforms.mineralPages = live((look) => (whole(look) ? 0 : 1))
  // Rounded and sawn stones glow evenly. Only true crystals show inner facets.
  shader.uniforms.mineralFacets = live((look) => (whole(look) || rounded(look) ? 0 : 1))
}
export function mineralShader(shader) {
  shader.fragmentShader = shader.fragmentShader
    .replace('#include <lights_pars_begin>', '#include <lights_pars_begin>\n' + surround)
    .replace('#include <aomap_fragment>', '#include <aomap_fragment>\n' + light)
}
