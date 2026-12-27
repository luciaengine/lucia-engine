// Startup diffuse transport in 20 cm cells. Store opacity-premultiplied
// radiance so a cone can blend between levels without bleeding light
// through the interior of a cliff.
@group(0) @binding(0) var cells:texture_3d<f32>;
@group(0) @binding(1) var result:texture_storage_3d<rgba16float,write>;
@group(0) @binding(2) var linear:sampler;
@group(0) @binding(3) var sun:texture_depth_2d;
@group(0) @binding(4) var sky:texture_depth_2d;
@group(0) @binding(5) var<uniform> g:Globals;
@group(0) @binding(6) var reflectance:texture_3d<f32>;

// Time-averaged scattering into the ravine from the aerated jet.
// Estimate coverage in cell units along the ballistic centreline.
// Very near the brink the curtain lies almost horizontally, so the
// projection of a cell onto z is wider there.
fn whitewater(p:vec3f)->vec4f{
    if(p.z>g.impact.y+2.7 || p.z<g.brink.y-0.8 || p.y>g.lipHeight+0.29 || p.y< -1.72){
        return vec4f(0.);
    }
    let drop=max(0.,g.lipHeight-p.y);
    let downward=sqrt(0.0441+19.62*drop);
    let age=(downward-0.21)/9.81;
    let u=clamp(age/g.flightTime,0.,1.);
    let axis=mix(g.brink,g.impact,u);
    let crossStream=p.xz-axis;
    let width=(0.422-0.127*u+0.063*u*u)*g.lipWidth;
    let slope=(g.impact.y-g.brink.y)/g.flightTime;
    let thickness=0.135+0.067*u+0.092*slope/max(0.49,downward);
    let f=crossStream/vec2f(width,thickness);
    let weight=smoothstep(-0.253,0.,p.y)*(1.-smoothstep(g.lipHeight,g.lipHeight+0.177,p.y));
    let jet=exp(-0.861*dot(f,f))*weight*0.424;
    // The rebound collar spreads out further on the downstream side.
    // Inside the pool the colour shifts towards that of the bubbles.
    let apron=p-vec3f(g.impact.x,-0.064,g.impact.y+0.124);
    let q=apron/vec3f(0.74,select(0.635,0.205,apron.y>=0.),0.83);
    let foam=exp(-dot(q,q))*0.497;
    let light=vec3f(0.165,0.225,0.314)*jet*(0.78+0.41*(1.-u))
        +vec3f(0.297,0.454,0.571)*foam*exp(min(0.,p.y)*vec3f(2.84,1.35,1.68));
    return vec4f(light,jet+foam*(1.-jet));
}

fn normal(t:texture_3d<f32>,i:vec3i)->vec3f{
    let dx=vec3i(1,0,0);
    let dy=vec3i(0,1,0);
    let dz=vec3i(0,0,1);
    let a=vec3f(textureLoad(t,i-dx,0).w,textureLoad(t,i-dy,0).w,textureLoad(t,i-dz,0).w);
    let b=vec3f(textureLoad(t,i+dx,0).w,textureLoad(t,i+dy,0).w,textureLoad(t,i+dz,0).w);
    return a-b;
}
fn shadow(t:texture_depth_2d,clip:vec4f)->f32{
    let st=clip.xy*vec2f(0.5,-0.5)+0.5;
    let size=vec2f(textureDimensions(t));
    var sum=0.;
    let spacing=vec2f(0.102/32.,0.102/56.);
    for(var k=0;k<12;k++){
        let angle=f32(k)*2.39996323;
        let offset=spacing*sqrt((f32(k)+0.5)/12.)*vec2f(cos(angle),sin(angle));
        let px=vec2i(clamp(st+offset,vec2f(0.),vec2f(0.999))*size);
        let distance=textureLoad(t,px,0)-clip.z;
        sum+=smoothstep(-0.0025,-0.00024,distance);
    }
    return sum/12.;
}
@compute @workgroup_size(4,4,4)
fn inject(@builtin(global_invocation_id) id:vec3u){
    let st=vec3i(id);
    let sample=textureLoad(cells,st,0);
    let p=(vec3f(id)+0.5)*0.2-vec3f(8.,4.,30.);
    var light=vec3f(0.);
    if(sample.a>0.){
        let gradient=normal(cells,st);
        let n=gradient/max(0.001,length(gradient));
        let wall=smoothstep(0.39,0.93,length(gradient))*smoothstep(0.34,0.89,sample.a);
        let surface=p+0.094*n*wall;
        let s=shadow(sun,g.sun*vec4f(surface,1.));
        let y=shadow(sky,g.sky*vec4f(surface,1.));
        let l=vec3f(g.sun[0].z,g.sun[1].z,g.sun[2].z)*(-63.);
        let incidence=mix(0.44,0.093+0.88*max(0.,dot(l,n)),wall);
        let depth=exp(min(0.,p.y)*vec3f(0.71,0.28,0.4));
        let outgoing=vec3f(4.14,3.74,2.79)*s*incidence+vec3f(0.107,0.135,0.16)*y;
        // At the water's edge the bright, sun-facing grains cover
        // part of a cell. Resolve their sky exposure at sand height.
        let margin=smoothstep(-0.2,0.1,p.y)*(1.-smoothstep(0.13,0.61,p.y));
        let exposed=smoothstep(0.3,0.81,n.y)*smoothstep(0.03,0.09,sample.r-sample.b);
        let coast=margin*exposed;
        let section=shadow(sun,g.sun*vec4f(p+0.189*n,1.));
        let beach=vec3f(1.14,0.939,0.657)*section*coast;
        light=(sample.rgb*outgoing+beach)*depth;
    }
    let reflected=whitewater(p);
    textureStore(result,st,vec4f(light*sample.a,sample.a)+reflected*(1.-sample.a));
}

// A pair of adjacent cells transmits (1-a)*(1-b). Average both
// directions and the three possible traversal axes in each 2x2x2 block.
fn traverse(a:vec4f,b:vec4f)->vec4f{
    return a*(1.-0.5*b.a)+b*(1.-0.5*a.a);
}
@compute @workgroup_size(4,4,4)
fn mergeCells(@builtin(global_invocation_id) id:vec3u){
    if(any(id>=textureDimensions(result))){return;}
    let p=vec3i(id)*2;
    let a=textureLoad(cells,p,0);
    let b=textureLoad(cells,p+vec3i(1,0,0),0);
    let c=textureLoad(cells,p+vec3i(0,1,0),0);
    let d=textureLoad(cells,p+vec3i(1,1,0),0);
    let e=textureLoad(cells,p+vec3i(0,0,1),0);
    let f=textureLoad(cells,p+vec3i(1,0,1),0);
    let h=textureLoad(cells,p+vec3i(0,1,1),0);
    let k=textureLoad(cells,p+vec3i(1,1,1),0);
    let x=traverse(a,b)+traverse(c,d)+traverse(e,f)+traverse(h,k);
    let y=traverse(a,c)+traverse(b,d)+traverse(e,h)+traverse(f,k);
    let z=traverse(a,e)+traverse(b,f)+traverse(c,h)+traverse(d,k);
    textureStore(result,vec3i(id),(x+y+z)/12.);
}

struct Sample{
    light:vec3f,
    open:f32,
    near:f32,
}
fn follow(origin:vec3f,ray:vec3f,spread:f32)->Sample{
    let inv=1./vec3f(textureDimensions(cells));
    var trans=1.;
    var near=0.;
    var color=vec3f(0.);
    var start=0.46;
    for(var i=0;i<24;i++){
        let step=clamp(spread*(start+0.5),1.,8.);
        let at=(origin+ray*(start+0.5*step))*inv;
        if(at.y>=1.){
            if(i<=4){near=trans;}
            break;
        }
        let medium=textureSampleLevel(cells,linear,at,log2(step));
        color+=medium.rgb*trans;
        trans*=1.-medium.w;
        if(i==4){near=trans;}
        if(trans<0.008){trans=0.;break;}
        start+=step;
    }
    return Sample(color,trans,near);
}
// Rotate the equal-area spiral in each voxel. The jitter prevents
// neighbouring leaves from falling between the same pair of samples.
fn rotation(id:vec3u)->vec2f{
    var word=id.x*7289u+id.y*17491u+id.z*39103u;
    word=(word^(word>>13u))*1755917u;
    word=word^(word>>16u);
    return vec2f(f32(word&65535u),f32(word>>16u))/65536.;
}
fn spiral(i:i32,n:i32,key:vec2f)->vec3f{
    let y=1.-2.*(f32(i)+0.203+0.594*key.y)/f32(n);
    let angle=2.39996323*f32(i)+key.x*6.28318531;
    let s=sqrt(max(0.,1.-y*y));
    return vec3f(s*cos(angle),y,s*sin(angle));
}

// Irradiate the reflecting boundaries with the first diffuse bounce.
// A cliff has a one-sided cosine response. Unresolved leaves intercept
// light from both sides, including transmission through the blade.
@compute @workgroup_size(4,4,4)
fn returnLight(@builtin(global_invocation_id) id:vec3u){
    let st=vec3i(id);
    let coat=textureLoad(reflectance,st,0);
    let direct=textureLoad(cells,st,0);
    let gradient=normal(reflectance,st);
    let amt=length(gradient);
    if(coat.a<0.002 || (coat.a>0.996 && amt<0.026)){
        textureStore(result,st,direct);
        return;
    }
    let normal=gradient/max(0.001,amt);
    let wall=smoothstep(0.39,0.93,amt)*smoothstep(0.34,0.89,coat.a);
    let origin=vec3f(id)+0.5+0.624*normal*wall;
    let key=rotation(id);
    let count=32;
    var bounce=vec3f(0.);
    var skylight=0.;
    for(var i=0;i<count;i++){
        let ray=spiral(i,count,key);
        let turn=mix(0.926,4.*max(0.,dot(ray,normal)),wall);
        if(turn<0.002){continue;}
        let hit=follow(origin,ray,0.312);
        bounce+=turn*hit.light;
        skylight+=turn*hit.open*max(0.,ray.y*0.68+0.32);
    }
    let h=min(0.,(origin.y-20.)*0.2);
    let light=bounce+vec3f(0.54,0.63,0.711)*skylight*exp(vec3f(0.91,0.39,0.51)*h);
    let secondary=coat.rgb*light*(coat.a/f32(count));
    textureStore(result,st,vec4f(direct.rgb+secondary,direct.a));
}

// The first four coefficients of RGB diffuse radiance and the first
// nine of sky visibility. Keep the two distributions separate so a
// green return from below cannot tilt the bright opening overhead.
@compute @workgroup_size(4,4,4)
fn gather(@builtin(global_invocation_id) id:vec3u){
    let st=vec3i(id);
    let dx=vec3i(i32(textureDimensions(cells).x),0,0);
    let origin=vec3f(id)+0.5;
    let here=textureLoad(cells,st,0);
    if(here.a>0.996){
        textureStore(result,st,vec4f(here.rgb*0.19,0.));
        textureStore(result,st+dx,vec4f(0.5,0.5,0.5,0.));
        for(var i=2;i<6;i++){textureStore(result,st+dx*i,vec4f(0.));}
        return;
    }
    let key=rotation(id);
    var diffuse=vec3f(0.);
    var bx=vec3f(0.);
    var by=vec3f(0.);
    var bz=vec3f(0.);
    var mass=0.;
    var axes=vec3f(0.);
    var diagonal=vec3f(0.);
    var crossTerms=vec3f(0.);
    var near=0.;
    let count=72;
    let norm=1./f32(count);
    for(var i=0;i<count;i++){
        let d=spiral(i,count,key);
        let hit=follow(origin,d,0.201);
        let T=select(0.,hit.open,d.y>0.);
        mass+=T;
        axes+=d*T;
        diagonal+=d*d*T;
        crossTerms+=d.xxy*d.yzz*T;
        near+=max(0.,d.y)*hit.near;
        diffuse+=hit.light;
        bx+=d.x*hit.light;
        by+=d.y*hit.light;
        bz+=d.z*hit.light;
    }
    let open=4.*norm*axes.y;
    let vis=mix(open,4.*norm*near,0.4);
    let flux=norm*5.91;
    textureStore(result,st,vec4f(flux*diffuse,vis));
    textureStore(result,st+dx,vec4f(0.5+0.5*axes/max(0.0001,mass),open));
    textureStore(result,st+2*dx,vec4f(flux*bx,2.*norm*crossTerms.x));
    textureStore(result,st+3*dx,vec4f(flux*by,2.*norm*crossTerms.y));
    textureStore(result,st+4*dx,vec4f(flux*bz,2.*norm*crossTerms.z));
    textureStore(result,st+5*dx,vec4f(diagonal,mass)*norm);
}
