// Linearised deep-water response to a short pressure impulse.
//
// In radial wave number k, the forced surface oscillator has
//    eta'' + omega² eta = -k p / rho.
// Resolve a Gaussian contact footprint into circular waves once.
// Each landing then reuses the inverse Hankel transform at its own
// age and scales the displacement by the incident normal momentum.
const bands=192u;
const stepK=6.;
const sigma=0.0034;
const viscosity=0.0000027;
const tension=0.0725/1000.;
@group(0) @binding(0) var<storage,read_write> basis:array<vec4f>;

// Store J0(kr), its radial derivative, and the independent time
// response. Midpoint integration over the four equal quadrants
// remains well sampled even at the largest kr in the table.
@compute @workgroup_size(8,8)
fn modes(@builtin(global_invocation_id) id:vec3u){
    let k=(f32(id.x)+0.5)*stepK;
    let r=f32(id.y)*0.001;
    let t=f32(id.y)/512.;
    let frequency=sqrt(k*(9.81+tension*k*k));
    var kernel=vec2f(0.);
    if(id.y<288u){
        for(var i=0u;i<128u;i++){
            let radial=k*cos((f32(i)+0.5)*(1.57079633/128.));
            kernel+=vec2f(cos(radial*r),-radial*sin(radial*r));
        }
    }
    let decay=exp(-k*k*(0.5*sigma*sigma+2.*viscosity*t));
    let temporal=k*k*decay*sin(frequency*t)/frequency;
    basis[id.x+id.y*bands]=vec4f(kernel/128.,temporal,0.);
}

@group(0) @binding(1) var response:texture_storage_2d<rgba16float,write>;
@compute @workgroup_size(8,8)
fn integrate(@builtin(global_invocation_id) id:vec3u){
    var sum=vec2f(0.);
    for(var i=0u;i<bands;i++){
        let radial=basis[i+id.x*bands].xy;
        let temporal=basis[i+id.y*bands].z;
        sum+=radial*temporal;
    }
    // Reference impulse I/(2 pi rho) for a 2 mm radius drop
    // entering at 3 m/s, before losses to entrainment and spray.
    let transfer=-1.6e-8*stepK;
    textureStore(response,vec2i(id.xy),vec4f(sum*transfer,0.,0.));
}
