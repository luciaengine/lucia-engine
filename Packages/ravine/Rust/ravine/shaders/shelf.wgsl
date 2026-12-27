// The last step in the rapids launches waves in two frequency bands.
// Each pair of components in the texture holds the surface heights
// or their vertical velocities, staggered by half a time step.
struct ShelfCell {
    east:vec2f, north:vec2f,
    restoring:vec2f, drag:vec2f,
    source:vec4f,
}
@group(0) @binding(0) var<storage,read> bed:array<ShelfCell>;
@group(0) @binding(1) var old:texture_2d<f32>;
@group(0) @binding(2) var fresh:texture_storage_2d<rgba16float,write>;

fn surface(i:vec2i)->vec2f{
    return textureLoad(old,i,0).xy;
}
@compute @workgroup_size(8,8)
fn propagate(@builtin(global_invocation_id) id:vec3u){
    let i=vec2i(id.xy);
    let stride=textureDimensions(old).x;
    let j=id.x+stride*id.y;
    let cell=bed[j];
    let dt=1./60.;
    // An exact integer clock fits in the dry corner. The same number
    // of substeps gives the same history at any render cadence.
    if(j==0u){
        let now=surface(i);
        let step=now.x+1.;
        let epoch=now.y+select(0.,1.,step==60.);
        textureStore(fresh,i,vec4f(step%60.,epoch%256.,0.,0.));
        return;
    }
    if(cell.drag.x==0.){
        textureStore(fresh,i,vec4f(0.));
        return;
    }
    let q=textureLoad(old,i,0);
    let dx=vec2i(1,0);
    // Opposite faces share the same flux including at abrupt changes
    // of depth. No flux crosses the boundary of a solid cell.
    let lap=(surface(i+dx)-q.xy)*cell.east+(surface(i-dx)-q.xy)*bed[j-1u].east
           +(surface(i+dx.yx)-q.xy)*cell.north+(surface(i-dx.yx)-q.xy)*bed[j-stride].north;
    var acceleration=lap-cell.restoring*q.xy;
    if(max(cell.source.x,cell.source.y)>1.e-6){
        let time=surface(vec2i(0));
        let phase=(time.y+time.x*dt)*(6.28318530718/256.);
        let delay=cell.source.zw;
        let carrier=sin(phase*vec2f(479.,648.)+delay);
        let leading=sin(phase*vec2f(514.,697.)+2.7*delay.yx+1.978);
        let trailing=sin(phase*vec2f(445.,612.)-2.946*delay+1.69);
        acceleration+=cell.source.xy*(0.714*carrier+0.29*leading+0.368*trailing);
    }
    let velocity=cell.drag*(q.zw+dt*acceleration);
    textureStore(fresh,i,vec4f(q.xy+dt*velocity,velocity));
}
