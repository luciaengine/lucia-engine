// The cliff tree uses the triangles of the displaced surface, including
// overhangs. Each box can skip the entire subtree behind it, without a
// per-thread stack. Triangle records use a corner and two edges.
struct FaceNode{
    a:vec3f, after:u32,
    b:vec3f, count:u32,
    c:vec3f, padding:u32,
}

// Exact segment-triangle intersection within the swept box. Find the
// closest hit even when more than one fold crosses this short segment.
fn sweepSheet(a:vec3f,b:vec3f)->vec4f{
    let delta=b-a;
    // Clip the segment against each candidate box as the closest
    // intersection moves in. This also handles long reflected rays.
    let inv=1./select(delta,vec3f(1e-10),abs(delta)<vec3f(1e-10));
    var best=1.00001;
    var normal=vec3f(0.);
    var i=0u;
    while(i<arrayLength(&cliff)){
        let box=cliff[i];
        let lower=(box.a-a-0.000002)*inv;
        let upper=(box.b-a+0.000002)*inv;
        let lo=min(lower,upper);
        let hi=max(lower,upper);
        if(max(0.,max(lo.x,max(lo.y,lo.z)))>min(best,min(hi.x,min(hi.y,hi.z)))){
            i=box.after;
            continue;
        }
        i++;
        for(var j=0u;j<box.count;j++){
            let f=cliff[i];
            i++;
            let h=cross(delta,f.c);
            let det=dot(f.b,h);
            if(abs(det)<1e-12){continue;}
            let s=a-f.a;
            let u=dot(s,h)/det;
            if(u<0. || u>1.){continue;}
            let r=cross(s,f.b);
            let v=dot(delta,r)/det;
            let t=dot(f.c,r)/det;
            if(v>=0. && u+v<=1. && t>=0. && t<best){
                best=t;
                normal=normalize(cross(f.b,f.c))*sign(det);
            }
        }
    }
    return vec4f(normal,best);
}
