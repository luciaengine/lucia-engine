// In-scattered sunlight. Integrate the length of lit air between the eye and
// the nearest visible surface, using the forest's own shadow map.
export const shafts = `
varying vec2 vUv;
uniform sampler2D depthMap;
uniform highp sampler2DShadow sunDepth;
uniform mat4 worldFromClip, sunMatrix;
uniform vec3 eye;
vec3 airLight(vec2 uv){
 vec4 endPoint=worldFromClip*vec4(uv*2.-1.,texture2D(depthMap,uv).r*2.-1.,1.);
 vec3 ray=endPoint.xyz/endPoint.w-eye;
 float path=length(ray);
 if(path<2.2)return vec3(0.);
 ray/=path;
 float reach=min(path,12.)-1.5;
 vec3 nearPoint=(sunMatrix*vec4(eye+ray*1.5,1.)).xyz;
 vec3 stride=(sunMatrix*vec4(ray*reach/42.,0.)).xyz;
 float jitter=fract(52.982*fract(dot(gl_FragCoord.xy,vec2(.06711,.00583))));
 float sum=0.;
 for(int j=0;j<42;j++){
    float k=float(j)+jitter;
    vec3 l=nearPoint+stride*k;
    float envelope=1.-smoothstep(.384,.5,max(abs(l.x-.5),abs(l.y-.5)));
    float shaft=texture(sunDepth,l)*envelope*mix(.16,1.,smoothstep(.05,.82,eye.y+ray.y*(1.5+k*reach/42.)));
    sum+=shaft*smoothstep(.0,2.2,k*reach/42.);
 }
 float toward=dot(ray,normalize(vec3(-4.,7.,-5.)));
 float luminous=(.007+.026*pow(max(.0,toward),2.))*reach/42.;
 return sum*luminous*vec3(1.,.881,.619)*smoothstep(2.2,3.8,path);
}
void main(){
 float depth=texture2D(depthMap,vUv).r;
 gl_FragColor=vec4(airLight(vUv),max(0.,1.-depth)*100.);
}
`;
