// A sample of carbonate rock. Cutting a surface through a solid volume
// exposes the interior of each grain, including along sharp fractures.
@group(0) @binding(0) var sampleBlock:texture_storage_3d<rgba8unorm,write>;
@group(0) @binding(1) var finer:texture_3d<f32>;

fn scramble(x:vec3u)->vec3u{
    var u=x*vec3u(859602791u,1597334677u,3812015801u);
    u=(u^(u.zxy>>vec3u(12)))+u.yzx;
    u=(u^(u>>vec3u(16)))*vec3u(0x7feb352du);
    u=(u^(u.yzx>>vec3u(15)))*vec3u(0x846ca68bu);
    return u^(u>>vec3u(16));
}
fn random(p:vec3i,n:i32)->vec3f{
    return vec3f(scramble(vec3u((p+n*8)%n)))*(1./4294967296.);
}
fn grain(p:vec3f,n:i32)->vec3f{
    let st=p*f32(n);
    let cell=vec3i(floor(st));
    let u=fract(st);
    let t=u*u*(3.-2.*u);
    let x=vec3i(1,0,0);
    let y=x.zxy;
    let z=x.yzx;
    let a=mix(random(cell,n),random(cell+x,n),t.x);
    let b=mix(random(cell+y,n),random(cell+x+y,n),t.x);
    let c=mix(random(cell+z,n),random(cell+x+z,n),t.x);
    let d=mix(random(cell+y+z,n),random(cell+1,n),t.x);
    return mix(mix(a,b,t.y),mix(c,d,t.y),t.z);
}

fn crystal(p:vec3f,n:i32)->vec4f{
    let s=p*f32(n);
    let center=vec3i(floor(s));
    let f=fract(s);
    var first=3.;
    var second=3.;
    var index=center;
    for(var k=-1;k<=1;k++){
        for(var j=-1;j<=1;j++){
            for(var i=-1;i<=1;i++){
                let c=vec3i(i,j,k);
                let seed=random(center+c,n);
                let v=f-vec3f(c)-(0.135+seed*0.73);
                let d=dot(v,v);
                if(d<first){
                    second=first;
                    first=d;
                    index=center+c;
                }else{second=min(second,d);}
            }
        }
    }
    let seam=sqrt(second)-sqrt(first);
    return vec4f(sqrt(first),seam,random(index+7,n).xy);
}

@compute @workgroup_size(4,4,4)
fn minerals(@builtin(global_invocation_id) id:vec3u){
    let p=(vec3f(id)+0.5)/vec3f(textureDimensions(sampleBlock));
    let base=grain(p,4);
    let fine=grain(p+0.572,21);
    let sand=grain(p,69);
    let salt=vec3f(scramble(id))*(1./4294967296.);
    let u=p+0.054*base+0.012*fine+0.0038*sand;
    let vein=crystal(u,9);
    let shard=crystal(u+0.006*fine.zyx,31);
    let fault=1.-smoothstep(0.001,0.062,vein.g);
    let cement=1.-smoothstep(0.032,0.279,shard.g);
    let weather=0.56*base.y+0.29*fine.y+0.15*sand.y;
    let dissolution=smoothstep(0.348,0.62,weather);
    let split=fault*smoothstep(0.142,0.79,vein.w);
    let filling=split*smoothstep(0.438,0.611,base.z);
    let joint=split-filling;
    let pore=(1.-smoothstep(0.14,0.493,shard.x))*smoothstep(0.68,0.931,shard.w)*dissolution;
    let quartz=smoothstep(0.671,0.923,shard.z)*(1.-cement);
    let inclusion=0.56*quartz+0.59*filling;
    let fabric=0.272*base.x+0.203*vein.z+0.146*fine.x
        +0.194*shard.z+0.113*sand.z+0.072*salt.x;
    let recess=0.35*joint+0.12*cement*dissolution+0.54*pore;
    let height=fabric-recess+0.159*inclusion;
    let cavity=1.-0.79*pore-0.64*joint-0.39*cement*dissolution;
    let albedo=0.374*shard.z+0.219*vein.z+0.165*base.x+0.161*fine.z+0.081*salt.y;
    textureStore(sampleBlock,vec3i(id),vec4f(height,cavity,albedo,inclusion));
}

@compute @workgroup_size(4,4,4)
fn reduce(@builtin(global_invocation_id) id:vec3u){
    if(any(id>=textureDimensions(sampleBlock))){return;}
    let p=vec3i(id*2);
    let x=vec3i(1,0,0);
    let y=x.zxy;
    let z=x.yzx;
    let v=textureLoad(finer,p,0)+textureLoad(finer,p+x,0)+textureLoad(finer,p+y,0)
        +textureLoad(finer,p+x+y,0)+textureLoad(finer,p+z,0)+textureLoad(finer,p+x+z,0)
        +textureLoad(finer,p+y+z,0)+textureLoad(finer,p+1,0);
    textureStore(sampleBlock,vec3i(id),v*0.125);
}
