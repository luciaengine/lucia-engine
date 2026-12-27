// Finite-volume shallow water on a 6.25 cm grid. The state stores surface
// elevation, two components of velocity, and the advected foam fraction.
@group(0) @binding(0) var bed:texture_2d<f32>;
@group(0) @binding(1) var old:texture_2d<f32>;
@group(0) @binding(2) var next:texture_storage_2d<rgba32float,write>;
@group(0) @binding(3) var surface:texture_storage_2d<rgba16float,write>;
struct Discharge{
    offset:u32,
    count:u32,
    states:array<vec4f,256>,
}
struct FlowMemory{
    ticks:array<array<u32,112>,2>,
    spill:array<Discharge,32>,
}
@group(0) @binding(4) var<storage,read_write> memory:FlowMemory;
const gravity=9.81;
const dt=1./240.;
const dx=1./16.;
const secondReach=208;

struct State{
    bottom:f32,
    level:f32,
    velocity:vec2f,
    air:f32,
}
fn fetch(i:vec2i)->State{
    let b=textureLoad(bed,i,0).x;
    let q=textureLoad(old,i,0);
    return State(b,max(b,q.x),q.yz,q.w);
}
fn conserved(p:State,h:f32)->vec4f{
    return h*vec4f(1.,p.velocity,p.air);
}
fn flux(q:vec4f,n:vec2f,u:f32)->vec4f{
    return q*u+vec4f(0.,0.5*gravity*q.x*q.x*n,0.);
}
// Reconstruct equal water levels at each step in the bed. The pressure
// correction cancels gravity exactly for a stationary level pool.
fn face(left:State,right:State,n:vec2f)->vec4f{
    let sill=max(left.bottom,right.bottom);
    let a=max(0.,left.level-sill);
    let b=max(0.,right.level-sill);
    let u=dot(left.velocity,n);
    let v=dot(right.velocity,n);
    let speed=max(abs(u)+sqrt(gravity*a),abs(v)+sqrt(gravity*b));
    let l=conserved(left,a);
    let r=conserved(right,b);
    let pressure=vec4f(0.,0.5*gravity*a*a*n,0.);
    return 0.5*(flux(l,n,u)+flux(r,n,v)-speed*(r-l))-pressure;
}

fn supply(i:vec2i,terrain:vec2f)->vec4f{
    if(i.y>=secondReach){
        let level=terrain.y-0.058;
        let speed=0.79+0.93*(1.-smoothstep(0.,47.,f32(i.y-secondReach)));
        let h=smoothstep(0.018,0.17,level-terrain.x);
        return vec4f(max(terrain.x,level),0.,-speed*h,0.28*h);
    }
    let inlet=smoothstep(169.,206.,f32(i.y));
    let level=terrain.y+0.013*inlet;
    let h=level-terrain.x;
    let span=smoothstep(0.,0.24,h);
    let speed=0.12+0.963*smoothstep(25.,57.,f32(i.y));
    return vec4f(max(terrain.x,level),0.,-speed*span,0.);
}
@compute @workgroup_size(8,8)
fn initial(@builtin(global_invocation_id) id:vec3u){
    let i=vec2i(id.xy);
    textureStore(next,i,supply(i,textureLoad(bed,i,0).xy));
}
@compute @workgroup_size(8,8)
fn advance(@builtin(global_invocation_id) id:vec3u){
    let i=vec2i(id.xy);
    let extent=vec2i(textureDimensions(old));
    let terrain=textureLoad(bed,i,0).xy;
    // Pressure variations at the two inlets. At the submerged mouth
    // speed and level rise together. Cross-flow switches sides as the
    // faster eddies arrive. Each boundary cell owns its simulation clock.
    if(i.y==secondReach-2 || i.y==extent.y-2){
        let reach=select(0u,1u,i.y>=secondReach);
        let tick=memory.ticks[reach][i.x]+1u;
        memory.ticks[reach][i.x]=tick;
        let t=f32(tick)*dt;
        let x=f32(i.x)*dx;
        let pulse=sin(1.09*t+1.317)+0.66*sin(2.42*t+0.73*x)+0.43*sin(5.71*t-1.42*x);
        let eddy=sin(3.41*t+4.23*x+0.49*pulse)+0.54*sin(12.81*t-8.94*x);
        let inlet=supply(i,terrain);
        let wet=smoothstep(0.012,0.12,inlet.x-terrain.x);
        let pressure=wet*(0.012*pulse+0.006*eddy);
        textureStore(next,i,vec4f(inlet.x+pressure,0.128*wet*eddy,
            inlet.z*(1.+3.81*pressure),inlet.w*(1.+0.26*eddy)));
        return;
    }
    // One writer per column on each 240 Hz step. Save the two rows
    // bracketing the sill at the same interpolation as the free surface.
    if(i.y==210 && i.x>=38 && i.x<70){
        let k=u32(i.x)-38u;
        let slot=memory.spill[k].offset;
        let flow=mix(wetState(i),wetState(i+vec2i(0,1)),0.172);
        memory.spill[k].states[slot]=flow;
        memory.spill[k].count=min(memory.spill[k].count+1u,256u);
        memory.spill[k].offset=(slot+1u)&255u;
    }
    if(i.x==0 || i.x==extent.x-1 || i.y<2 || i.y>=extent.y-2 || (i.y>=secondReach-2 && i.y<secondReach+2)){
        textureStore(next,i,supply(i,terrain));return;
    }
    let p=fetch(i);
    let ex=vec2i(1,0);
    let e=fetch(i+ex);
    let w=fetch(i-ex);
    let n=fetch(i+ex.yx);
    let s=fetch(i-ex.yx);
    let dxNet=face(p,e,vec2f(1.,0.))+face(p,w,vec2f(-1.,0.));
    let dzNet=face(p,n,vec2f(0.,1.))+face(p,s,vec2f(0.,-1.));
    let q=conserved(p,p.level-p.bottom)-(dt/dx)*(dxNet+dzNet);
    let h=max(0.,q.x);
    var vel=q.yz/max(0.012,h);
    let speed=length(vel);
    let drag=1.+dt*(0.14+0.021*speed/pow(max(0.051,h),1.333));
    vel*=smoothstep(0.003,0.025,h)/max(drag,speed/4.08);
    let compress=clamp((w.velocity.x-e.velocity.x+s.velocity.y-n.velocity.y)/(2.*dx),0.,18.);
    let froude=speed*inverseSqrt(gravity*max(0.025,h));
    let churn=smoothstep(0.72,1.76,froude);
    let entrain=churn*(compress+1.7)+0.87*max(0.,compress-2.7);
    let foam=clamp(q.w/max(h,0.005),0.,1.);
    // Longer-lived bubbles accumulate downstream of the final drop.
    let escape=mix(0.294,0.802,smoothstep(62.,92.,f32(i.y)));
    let air=clamp((foam+dt*entrain)/(1.+dt*(entrain+escape)),0.,1.);
    textureStore(next,i,vec4f(p.bottom+h,vel,air));
}
// Dry cells contain the elevation of the boulder, not the stream.
// Extrapolate the last wet height under the rock for linear filtering.
fn wetState(i:vec2i)->vec4f{
    let limits=vec2i(textureDimensions(old))-1;
    let terrain=textureLoad(bed,i,0).xy;
    var accum=vec4f(0.);
    var norm=0.;
    for (var y=-1;y<=1;y++){
        for(var x=-1;x<=1;x++){
            let j=clamp(i+vec2i(x,y),vec2i(0),limits);
            if((j.y>=secondReach)!=(i.y>=secondReach)){continue;}
            let s=textureLoad(old,j,0);
            let depth=s.x-textureLoad(bed,j,0).x;
            let weight=smoothstep(0.008,0.038,depth)*select(1.,9.,x==0 && y==0);
            accum+=weight*s;
            norm+=weight;
        }
    }
    let ambient=vec4f(terrain.y-0.18,0.,0.,0.);
    return mix(ambient,accum/max(0.01,norm),smoothstep(0.,2.8,norm));
}
// Estimate the horizon from the surface, and carry the water level up
// the adjacent dry cells. The latter is the height of the wetting front
// on an inclined stone. Using the cell's own bed height here would leave
// a bright, dry rim precisely where the current meets the boulder.
fn shoreState(i:vec2i,level:f32)->vec4f{
    let bounds=vec2i(i32(textureDimensions(old).x)-1,secondReach-1);
    let bottom=textureLoad(bed,i,0).x;
    var waters=vec2f(0.);
    var shadow=0.;
    var contact=0.;
    // At each azimuth integrate cosine-weighted irradiance blocked
    // between the horizontal and the highest intervening point.
    for (var k=0;k<8;k++){
        let a=f32(k)*0.7853981634;
        let offset=vec2f(cos(a),sin(a));
        var tilt=0.;
        for(var j=0;j<4;j++){
            let radius=f32(1+j*(j+1));
            let dir=vec2i(round(radius*offset));
            let q=clamp(i+dir,vec2i(0),bounds);
            let s=fetch(q);
            let rise=max(0.,s.bottom-level-0.017);
            let reach=length(vec2f(dir))*dx;
            let tangent=rise/reach;
            let occult=tangent*tangent/(1.+tangent*tangent);
            tilt=max(tilt,occult/(1.+0.83*reach));
            if(j==0){contact+=occult;}
            let moving=smoothstep(0.005,0.048,s.level-s.bottom);
            let weight=moving/(radius*radius);
            waters+=weight*vec2f(s.level,1.);
        }
        shadow+=tilt;
    }
    let front=mix(level,waters.x/max(0.002,waters.y),smoothstep(0.009,0.177,waters.y));
    let wet=smoothstep(-0.027,0.044,level-bottom);
    return vec4f(mix(front,level,wet),bottom,shadow*0.125,contact*0.125);
}
@compute @workgroup_size(8,8)
fn pack(@builtin(global_invocation_id) id:vec3u){
    let i=vec2i(id.xy);
    let water=wetState(i);
    textureStore(surface,i,water);
    if(i.y<secondReach){
        textureStore(surface,i+vec2i(256,272),shoreState(i,water.x));
    }
    // Use spare columns of the filtered texture. Reverse time places
    // consecutive ages in adjacent texels even when the ring wraps.
    if(i.x>=38 && i.x<70 && i.y<256){
        let k=id.x-38u;
        let ago=min(id.y+1u,memory.spill[k].count);
        let slot=(memory.spill[k].offset+256u-ago)&255u;
        let flow=memory.spill[k].states[slot];
        textureStore(surface,i+vec2i(112,0),flow);
        // A second strip records the flux at the gauge, *before* filtering
        // across the lip. Interpolating height across a partly dry ledge
        // before multiplying by velocity would invent water on the rock.
        let bottom=mix(textureLoad(bed,vec2i(i.x,210),0).x,
                       textureLoad(bed,vec2i(i.x,211),0).x,0.172);
        let depth=max(flow.x-bottom,0.);
        let q=depth*max(0.,-flow.z);
        textureStore(surface,i+vec2i(154,0),vec4f(q,depth,q*flow.y,-q*flow.z));
    }
}
