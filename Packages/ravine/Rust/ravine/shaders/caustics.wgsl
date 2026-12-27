// A bundle of sunlight is refracted through the same waves as the camera.
// Share four extra samples around each tile so both derivatives of the
// outgoing ray can be taken without a discontinuity at the edge.
@group(1) @binding(12) var focusMap:texture_storage_2d<rgba16float,write>;
@group(1) @binding(13) var<storage,read_write> photonEnergy:array<atomic<u32>>;

// Launch four rays per cell, each with a footprint in the horizontal
// plane. A tilted surface intercepts a different area of the solar beam.
// Accumulate energy, not magnification. After a fold all of the paths
// through that fold can contribute to one point on a leaf or cliff.
const quanta=1024.;
@compute @workgroup_size(8,8)
fn deposit(@builtin(global_invocation_id) id:vec3u){
    let node=(vec2f(id.xy)+0.5)*0.5;
    let rate=beamRate(id.z!=0u);
    let st=(beamCorner(rate)+node)/rate;
    let spacing=0.5/rate;
    let sx=vec2f(spacing,0.);
    let sy=vec2f(0.,spacing);
    let gradient=vec2f(swellHeight(st-sx)-swellHeight(st+sx),
                       swellHeight(st-sy)-swellHeight(st+sy))*(0.5/spacing);
    let rings=ringWaves(st);
    let small=capillaries(st,vec2f(0.),spacing,0.,0.);
    let slope=gradient+rings.xy+small.xy;
    let n=vec3f(slope.x,1.,slope.y);
    let flux=clamp(dot(g.light.xyz,n)/g.light.y,0.,2.);
    let light=refract(-g.light.xyz,normalize(n),0.75019);
    let drift=light.xz/max(-light.y,0.25);
    let cellStart=floor(node);
    let origin=fract(node)-0.5+drift*rate*(swellHeight(st)+rings.z+small.z);
    let step=(drift-beamDrift())*(rate*beamDepth);
    let total=round(quanta*flux);
    for(var i=0u;i<16u;i++){
        let to=origin+step*f32(i+1u);
        let pixel=cellStart+floor(to);
        if(any(pixel<vec2f(0.)) || any(pixel>=vec2f(f32(beamWidth-1u)))){continue;}
        let cell=vec2u(pixel);
        let pt=cell.x+beamWidth*(cell.y+beamWidth*(i+16u*id.z));
        let frac=fract(to);
        // Split each integer packet exactly, including its rounding
        // remainder. No energy is lost when a ray crosses a cell edge.
        let down=round(total*frac.y);
        let up=total-down;
        let left=round(up*(1.-frac.x));
        let bottom=round(down*(1.-frac.x));
        atomicAdd(&photonEnergy[pt],u32(left));
        atomicAdd(&photonEnergy[pt+1u],u32(up-left));
        atomicAdd(&photonEnergy[pt+beamWidth],u32(bottom));
        atomicAdd(&photonEnergy[pt+beamWidth+1u],u32(down-bottom));
    }
}
fn crossing(i:u32)->vec4f{
    const stride=beamWidth*beamWidth;
    return vec4f(f32(atomicLoad(&photonEnergy[i])),
                 f32(atomicLoad(&photonEnergy[i+stride])),
                 f32(atomicLoad(&photonEnergy[i+stride*2u])),
                 f32(atomicLoad(&photonEnergy[i+stride*3u])));
}
fn exposeLayer(id:vec2u){
    let q=id-vec2u(256u,0u);
    let tileIndex=q/beamWidth;
    let texel=clamp(q%beamWidth,vec2u(1u),vec2u(beamWidth-2u));
    let layer=4u*(tileIndex.x+2u*tileIndex.y);
    let i=texel.x+beamWidth*(texel.y+layer*beamWidth);
    // The solar disc and unresolved ripples broaden the footprint
    // with depth. Filter moments in each plane before interpolating.
    let depth=beamDepth*(vec4f(1.,2.,3.,4.)+f32(layer%16u));
    let amount=min(vec4f(0.319),0.089+select(0.023,0.0084,layer>=16u)*depth*depth);
    let central=1.-2.*amount;
    let middle=crossing(i);
    let sides=crossing(i-1u)+crossing(i+1u)+crossing(i-beamWidth)+crossing(i+beamWidth);
    let corners=crossing(i-1u-beamWidth)+crossing(i+1u-beamWidth)
               +crossing(i-1u+beamWidth)+crossing(i+1u+beamWidth);
    let energy=(middle*central+sides*amount)*central+corners*amount*amount;
    textureStore(focusMap,vec2i(id),energy/(quanta*4.));
}
var<workgroup> pool:array<f32,240>;
fn refractedSlope(i:u32,spacing:f32)->vec2f{
    let dx=pool[i-1u]-pool[i+1u];
    let dz=pool[i-20u]-pool[i+20u];
    let n=normalize(vec3f(dx,2.*spacing,dz));
    let rho=refract(-g.light.xyz,n,0.75019);
    return rho.xz/max(-rho.y,0.25);
}
@compute @workgroup_size(16,8)
fn focus(@builtin(local_invocation_index) lane:u32,
         @builtin(workgroup_id) tileId:vec3u,
         @builtin(global_invocation_id) id:vec3u){
    if(tileId.x>=16u){
        exposeLayer(id.xy);
        return;
    }
    if(tileId.y>=176u){return;}
    let fine=tileId.y>=144u;
    let rate=select(32.,64.,fine);
    let spacing=1./rate;
    let offset=select(vec2f(-4.,-25.),focusCenter()-vec2f(2.,20.),fine);
    let start=vec2f(tileId.xy*vec2u(16,8))-1.5;
    for(var k=lane;k<240u;k+=128u){
        let coord=start+vec2f(vec2u(k%20u,k/20u));
        pool[k]=surfaceHeight(offset+coord*spacing);
    }
    workgroupBarrier();
    let center=42u+lane%16u+20u*(lane/16u);
    let u=(refractedSlope(center+1u,spacing)-refractedSlope(center-1u,spacing))*(0.5*rate);
    let v=(refractedSlope(center+20u,spacing)-refractedSlope(center-20u,spacing))*(0.5*rate);
    // det(I + hJ) = 1 + h tr(J) + h^2 det(J). A point on a vertical
    // wall can therefore evaluate the flux at its own exact depth.
    let j=vec2f(u.x+v.y,u.x*v.y-u.y*v.x);
    textureStore(focusMap,vec2i(id.xy),vec4f(refractedSlope(center,spacing),j));
}
