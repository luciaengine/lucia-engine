// Linear radiance, metres, RGB coefficients in inverse metres. The clear
// water preset loses red first. Suspended material affects both light legs.
export const columnGLSL = /* glsl */`
const vec3 lakeAbsorption = vec3(.32,.064,.035);
const vec3 lakeExtinction = lakeAbsorption + vec3(.16,.18,.21);

// Two path lengths share the same exit. Diffuse skylight is approximated
// by vertical travel instead of following the oblique sun.
vec3 lakeOpticalDepth(float path,float incoming,float drop){
  float down = mix(max(incoming,0.),max(drop,0.),.24);
  return lakeExtinction * max(path,0.) + lakeAbsorption * down;
}

// Unpolarised dielectric interface, air to fresh water. Resolve the two
// polarizations separately to preserve the shoulder at grazing incidence.
float waterFresnel(float incident){
  float mu = clamp(incident,0.,1.);
  float eta = 1.333;
  float projected = sqrt(eta*eta - 1. + mu*mu);
  vec2 incidentPair = vec2(mu,mu*eta*eta);
  vec2 reflectance = (incidentPair - projected) / (incidentPair + projected);
  return .5 * dot(reflectance,reflectance);
}

vec3 waterColumnLight(vec3 bed,vec3 body,vec3 particles,float path,float incoming,float drop){
  vec3 silt = max(vec3(0.),particles);
  vec3 transmission = exp(-(lakeExtinction + silt) * max(path,0.));
  vec3 sunlight = exp(-lakeOpticalDepth(0.,incoming,drop) - silt * max(incoming,0.));
  return mix(body,bed * sunlight,transmission);
}
`;
