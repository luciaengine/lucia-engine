// A narrow petiole, a stiffer midrib and two lobes with independent
// edges. Offsets are measured as fractions of the length of the lamina.
struct Lamina {
    root:vec2f,
    axis:vec2f,
    span:f32,
    width:f32,
    curl:f32,
    seed:f32,
}
fn leafSide(leaf:Lamina)->vec2f{return vec2f(-leaf.axis.y,leaf.axis.x);}
fn leafFrame(center:vec2f,dir:vec2f,len:f32,shape:vec2f,seed:f32)->Lamina{
    return Lamina(center,normalize(dir),len,0.106+0.192*shape.x,shape.y,seed);
}
fn rachis(leaf:Lamina,t:f32)->f32{
    return (leaf.curl-0.47)*0.209*t*(1.-t)*(1.47-1.08*t)
           +0.012*sin(t*5.61+leaf.seed*14.77)*sin(t*pi);
}
fn leafMargin(leaf:Lamina,t:f32,side:f32)->f32{
    let age=fract(leaf.seed*9.137+0.606);
    let taper=pow(max(0.,sin(pi*t)),0.58+0.16*leaf.curl)*(1.24-0.49*t);
    let tip=1.-ramp(0.761,1.,t)*(0.341+0.374*age);
    let phase=leaf.seed*27.8+side*(4.31+2.7*leaf.curl);
    let bite=ramp(0.078+0.102*age,0.,abs(t-0.166-0.566*fract(0.841*phase)));
    let tear=0.367*ramp(0.409,0.728,fract(0.718*phase))*sq(bite);
    let edge=1.+0.083*sin(t*8.46+phase)+0.029*sin(t*28.+phase*0.68)
        +0.019*sin(t*66.1+phase)-tear;
    return leaf.width*(taper*tip*edge+0.006);
}
fn layLeaf(leaf:Lamina,t:f32,u:f32)->vec3f{
    let side=leafSide(leaf);
    let w=leafMargin(leaf,t,sign(u));
    let offset=rachis(leaf,t)+w*u;
    let st=leaf.root+leaf.span*(leaf.axis*(t-0.5)+side*offset);
    let phase=leaf.seed*18.57;
    // The edges dry and roll inwards unevenly. Capillary adhesion
    // keeps at least one margin in contact even on a curling leaf.
    let curl=0.058+0.264*leaf.curl;
    let bank=sin(t*5.89+phase)*0.242;
    let ridges=sin((t-0.157*abs(u))*48.5+phase+u*1.1);
    let cupping=u*(bank+u*(curl+0.043*ridges+0.079*sin(13.71*t+phase)));
    let stem=0.021+0.041*leaf.curl;
    let tip=0.012+0.057*fract(phase+0.3);
    let ribs=0.0071*(1.-t)*exp(-9.45*abs(u));
    let rise=stem*pow(1.-t,5.) + tip*pow(t,6.)+w*cupping+ribs;
    let lift=0.00045+leaf.span*max(0.,rise-0.006);
    return vec3f(st.x,lift,st.y);
}

// The first records are also drawn directly as Vertex instances.
// Each occupied 12.5 cm cell links to all leaves touching its water.
struct Flotsam {
    x:f32, span:f32, z:f32, direction:u32, tint:u32, shape:u32,
}
struct DriftMap {
    leaves:array<Flotsam,192>,
    heads:array<u32,16384>,
    links:array<vec2u>,
}
@group(1)@binding(16) var<storage> afloat:DriftMap;
fn leafBin(st:vec2f)->u32{
    let cell=vec2i(floor((st+vec2f(4.,24.))*8.));
    if(any(cell<vec2i(0))||any(cell>=vec2i(64,256))){return 0u;}
    return afloat.heads[cell.x+cell.y*64];
}
fn readLeaf(v:Flotsam)->Lamina{
    return leafFrame(vec2f(v.x,v.z),unpack4x8snorm(v.direction).xz,v.span,
                     unpack2x16unorm(v.shape),f32(v.tint>>27u)/31.);
}
fn leafCoord(leaf:Lamina,d:vec2f)->vec2f{
    return vec2f(dot(d,leaf.axis),dot(d,leafSide(leaf)))/leaf.span;
}
fn edgePoint(leaf:Lamina,t:f32,s:f32)->vec2f{
    return vec2f(t,rachis(leaf,t)+s*leafMargin(leaf,t,s));
}
// Fit the closest point on the edge, including the fast taper near the
// tip. The capillary rise decays away from the contact line as for the
// linearized Young-Laplace equation. Raised sections lose the meniscus.
fn leafContact(st:vec2f,range:f32)->vec3f{
    var link=leafBin(st);
    var result=vec3f(0.);
    let footprint=range*1.155/g.res.y;
    let width=capillaryLength+footprint*0.41;
    let scale=capillaryLength/width;
    while(link!=0u){
        let item=afloat.links[link-1u];
        link=item.y;
        let leaf=readLeaf(afloat.leaves[item.x]);
        let q=leafCoord(leaf,st-leaf.root)+vec2f(0.5,0.);
        let extra=0.018/leaf.span;
        if(abs(q.x-0.5)>0.5+extra || abs(q.y)>0.457+extra){continue;}
        var t=sat(q.x);
        let s=select(-1.,1.,q.y>rachis(leaf,t));
        let base=edgePoint(leaf,t,s);
        let slope=edgePoint(leaf,min(1.,t+0.026),s)-edgePoint(leaf,max(0.,t-0.026),s);
        let dx=dot(q-base,slope)*slope.x/dot(slope,slope);
        t=sat(q.x+clamp(dx,-0.091,0.091));
        let edge=layLeaf(leaf,t,s);
        let delta=st-edge.xz;
        let d=length(delta);
        let wet=ramp(0.0037,0.00052,edge.y);
        let area=ramp(0.002,0.028,leaf.span);
        let contact=wet*scale*exp(-d/width)*area;
        let shadow=exp(-d/(0.0058+0.411*edge.y))*area*ramp(0.021,0.,edge.y);
        let rising=delta*inverseSqrt(dot(delta,delta)+sq(0.00032));
        result+=vec3f(rising*contact*(0.296+0.223*leaf.curl),shadow);
    }
    return result;
}
