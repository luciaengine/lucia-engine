@group(2) @binding(8) var<uniform> exposureMeter:vec4f;
@group(2) @binding(9) var covHistory:texture_2d<f32>;
// The temporal pass binds the jet moments to the slot formerly used
// for the atmosphere. This also supplies velocities beyond the core.
fn filamentAt(uv:vec2f)->vec4f{
    return read(rays,uv);
}
fn fallVelocity(p:vec3f)->vec3f{
    let descent=sqrt(0.0441+19.62*max(0.,4.706-p.y));
    let age=(descent-0.21)*0.10194;
    let source=launch(clamp((p.x-jetAxis(age).x)/(g.lipWidth-0.372*age),-0.5,0.5),g.eye.w-age).water;
    if(p.z< -25.21){
        let current=feederState(p.xz);
        return vec3f(current.y,-0.18,current.z);
    }
    return vec3f(source.y,-descent,source.z);
}
fn shutter(p:vec3f,velocity:vec3f)->vec2f{
    let exposure=mix(0.00176,0.00094,ramp(2.61,0.21,distance(g.eye.xyz,p)));
    let end=p+exposure*(velocity-g.motion.xyz);
    let offset=uvOf(g.vp*vec4f(end,1.))-uvOf(g.vp*vec4f(p,1.));
    let width=length(offset*g.res.xy);
    return offset*min(1.,37./max(0.01,width));
}
// A short physical shutter softens fast-moving filaments along their
// projected trajectories. Off-axis parts of the jet have different speeds.
fn jetBlur(uv:vec2f,p:vec3f,c:vec3f,velocity:vec3f)->vec3f{
    let span=shutter(p,velocity);
    let width=length(span*g.res.xy);
    let shift=fract(hash(uv*g.res.xy)+0.618*g.res.z);
    var sum=c;
    var weight=1.;
    for(var i=0;i<12;i++){
        let f=(f32(i)+shift)/12.-0.5;
        let w=1.-2.4*f*f;
        sum+=read(image,uv+span*f).rgb*w;
        weight+=w;
    }
    return mix(c,sum/weight,ramp(0.58,2.4,width)*0.89);
}
// Expose the pixels next to the silhouette as a droplet streak sweeps
// over them. Do not spread spray onto a nearer solid or over the pool.
fn crossing(uv:vec2f,c:vec3f,far:f32)->vec3f{
    let d=ray(uv);
    let o=g.eye.xyz;
    let a=(vec3f(-2.51,0.07,-25.34)-o)/d;
    let b=(vec3f(-0.49,4.86,-22.77)-o)/d;
    let lo=min(a,b);
    let hi=max(a,b);
    let t0=max(max(lo.x,lo.y),max(lo.z,0.087));
    let t1=min(min(hi.x,hi.y),min(hi.z,far));
    if(t0>t1){return c;}
    let point=o+d*mix(t0,t1,0.38);
    let span=shutter(point,fallVelocity(point));
    var accum=c;
    let jitter=fract(hash(uv*g.res.xy)+0.618*g.res.z);
    for(var i=0;i<8;i++){
        let u=(f32(i)+jitter)/8.-0.5;
        let q=uv+u*span;
        let layer=filamentAt(q);
        if(layer.x>0.023 && layer.z<far*layer.a){
            accum+=(read(image,q).rgb-c)*(1.-2.4*u*u)/8.;
        }
    }
    return accum;
}

// Reconstruct high frequencies between old pixel centres. Merge the
// central taps of a cubic Hermite kernel using bilinear filtering. The
// corners carry at most 3.1 percent and are omitted before normalization.
fn reproject(q:vec2f)->vec4f{
    let size=vec2f(textureDimensions(history));
    let px=q*size-0.5;
    let f=fract(px);
    let origin=floor(px)+0.5;
    let t=0.704*f*(1.-f);
    let left=-t*(1.-f);
    let right=-t*f;
    let inner=1.+t;
    let mid=f*(0.704+f*(1.592-1.296*f));
    let center=(origin+mid/inner)/size;
    let a=(origin-1.)/size;
    let b=(origin+2.)/size;
    let sample=read(history,center);
    let x=left.x*read(history,vec2f(a.x,center.y)).rgb+right.x*read(history,vec2f(b.x,center.y)).rgb;
    let y=left.y*read(history,vec2f(center.x,a.y)).rgb+right.y*read(history,vec2f(center.x,b.y)).rgb;
    let c=(sample.rgb*inner.x*inner.y+x*inner.y+y*inner.x)/(1.-t.x*t.y);
    // Negative lobes are useful on texture but a sky highlight
    // should not turn its shaded neighbour into a black outline.
    return vec4f(max(c,0.302*sample.rgb),sample.a);
}
struct TemporalOut{
    @location(0) color: vec4f,
    @location(1) cov: f32,
}
// Sample foreground-only color and depth from a 2x2 bilinear neighborhood of history.
fn sampleFgHistory(q:vec2f,histSize:vec2i,histMax:vec2i)->vec4f{
    let coord=q*vec2f(histSize)-0.5;
    let base=vec2i(floor(coord));
    let frac=clamp(coord-vec2f(base),vec2f(0.),vec2f(1.));
    let bw=array<f32,4>(
        (1.-frac.x)*(1.-frac.y),
        frac.x*(1.-frac.y),
        (1.-frac.x)*frac.y,
        frac.x*frac.y);
    let offs=array<vec2i,4>(vec2i(0,0),vec2i(1,0),vec2i(0,1),vec2i(1,1));
    var sum=vec4f(0.);
    var wSum=0.;
    for(var i=0;i<4;i++){
        let px=clamp(base+offs[i],vec2i(0),histMax);
        let h=textureLoad(history,px,0);
        let cv=textureLoad(covHistory,px,0).r;
        let keep=select(0.,1.,cv>0.004 && abs(h.a)<100.);
        let w=bw[i]*keep;
        if(w>0.){
            sum+=vec4f(h.rgb,abs(h.a))*w;
            wSum+=w;
        }
    }
    if(wSum>1.e-4){
        let avg=sum/wSum;
        return vec4f(avg.rgb,avg.a);
    }
    return vec4f(0.,0.,0.,105.);
}
// Sample foreground-only signed-depth color from history for transparent-sky mode.
fn sampleFgHistorySigned(q:vec2f,histSize:vec2i,histMax:vec2i)->vec4f{
    let coord=q*vec2f(histSize)-0.5;
    let base=vec2i(floor(coord));
    let frac=clamp(coord-vec2f(base),vec2f(0.),vec2f(1.));
    let bw=array<f32,4>(
        (1.-frac.x)*(1.-frac.y),
        frac.x*(1.-frac.y),
        (1.-frac.x)*frac.y,
        frac.x*frac.y);
    let offs=array<vec2i,4>(vec2i(0,0),vec2i(1,0),vec2i(0,1),vec2i(1,1));
    var sumRgb=vec3f(0.);
    var sumD=0.;
    var wSum=0.;
    var negW=0.;
    for(var i=0;i<4;i++){
        let px=clamp(base+offs[i],vec2i(0),histMax);
        let h=textureLoad(history,px,0);
        let cv=textureLoad(covHistory,px,0).r;
        let keep=select(0.,1.,cv>0.004 && abs(h.a)<100.);
        let w=bw[i]*keep;
        if(w>0.){
            sumRgb+=h.rgb*w;
            sumD+=abs(h.a)*w;
            if(h.a<0.){negW+=w;}
            wSum+=w;
        }
    }
    if(wSum>1.e-4){
        let d=sumD/wSum;
        return vec4f(sumRgb/wSum,select(d,-d,negW>0.5*wSum));
    }
    return vec4f(0.,0.,0.,105.);
}
fn isSolidFg4x4(q:vec2f,histSize:vec2i,histMax:vec2i)->bool{
    let origin=vec2i(floor(q*vec2f(histSize)-0.5));
    for(var dy=-1;dy<=2;dy++){
        for(var dx=-1;dx<=2;dx++){
            let px=clamp(origin+vec2i(dx,dy),vec2i(0),histMax);
            let h=textureLoad(history,px,0);
            let cv=textureLoad(covHistory,px,0).r;
            if(cv<0.99 || abs(h.a)>=100.){return false;}
        }
    }
    return true;
}
fn sampleFgImage(uv:vec2f,imageSize:vec2i,imageMax:vec2i,fallback:vec3f)->vec3f{
    let coord=uv*vec2f(imageSize)-0.5;
    let base=vec2i(floor(coord));
    let frac=clamp(coord-vec2f(base),vec2f(0.),vec2f(1.));
    let bw=array<f32,4>(
        (1.-frac.x)*(1.-frac.y),
        frac.x*(1.-frac.y),
        (1.-frac.x)*frac.y,
        frac.x*frac.y);
    let offs=array<vec2i,4>(vec2i(0,0),vec2i(1,0),vec2i(0,1),vec2i(1,1));
    var sum=vec3f(0.);
    var wSum=0.;
    for(var i=0;i<4;i++){
        let px=clamp(base+offs[i],vec2i(0),imageMax);
        let tap=textureLoad(image,px,0);
        if(tap.a<100.){
            sum+=tap.rgb*bw[i];
            wSum+=bw[i];
        }
    }
    return select(fallback,sum/wSum,wSum>1.e-4);
}
// Reproject the last frame in world space. Disocclusions have no history.
@fragment fn temporal(a:Quad)->TemporalOut{
    // The accumulation buffer stays at display resolution. Undo projection
    // jitter so the same output pixel samples a different subpixel each frame.
    let uv=a.uv+g.sampleOffset.xy;
    let sampleUV=(floor(uv*g.res.xy)+0.5)/g.res.xy;
    let delta=(uv-sampleUV)*g.res.xy;
    let c=read(image,sampleUV);
    let direction=ray(uv);
    let p=g.eye.xyz+c.a*direction;
    let pixel=vec2i(clamp(sampleUV*g.res.xy,vec2f(0.),g.res.xy-1.));
    let surface=interfaceAt(pixel);
    let water=surface.w>0.065 && surface.w<c.a+0.19;
    let cloud=filamentAt(sampleUV);
    let film=cloud.x>0.026 && cloud.a>0.000001;
    let jet=(surface.z>1. && surface.w<c.a+0.56) || film;
    let dt=max(0.,g.res.w);
    var before=p;
    var flowPos=p;
    var velocity=vec3f(0.);
    var carry=select(min(0.964,0.865+0.214*dot(delta,delta)),0.51,water);
    if(jet){
        // Backtrace the parcel, including its acceleration over the
        // previous exposure. A fixed world point leaves a second image
        // behind the jet, particularly where whitewater crosses dark stone.
        let t=select(surface.w,cloud.z/cloud.a,film);
        flowPos=g.eye.xyz+t*ray(uv);
        // A fan rising toward the camera can be in front of a
        // descending jet. Use its weighted world velocity and depth
        // for both motion blur and reprojection into the last frame.
        var rebound=0.;
        var last=flowPos;
        if(film){
            let flow=read(reflection,sampleUV)/cloud.a;
            velocity=flow.xyz;
            rebound=sat(flow.w);
            last=flowPos-dt*(velocity+vec3f(0.,4.905*dt,0.));
        }else{
            let inlet=inletAt(pixel);
            let age=inlet.y;
            if(age>0.){
                // Follow this fold through its full ballistic arc. The
                // parcel keeps the momentum and eddy phase that it had
                // at release even as the nozzle feeds the next wave.
                let born=g.eye.w-age;
                let spill=launch(inlet.x,born);
                let now=attached(inlet.x,born,age,0.,spill).p;
                let earlier=attached(inlet.x,born,max(0.,age-dt),0.,spill).p;
                let future=attached(inlet.x,born,age+0.001,0.,spill).p;
                velocity=(future-now)*1000.;
                last=flowPos+(earlier-now);
                if(dt>age){
                    last-=vec3f(spill.water.y,-0.21,spill.water.z)*(dt-age);
                }
            }else{
                let current=feederState(flowPos.xz);
                velocity=vec3f(current.y,-0.18,current.z);
                last=flowPos-dt*velocity;
            }
        }
        let down=max(rebound,ramp(0.13,0.48,flowPos.y));
        before=mix(p,last,down);
        carry=mix(mix(0.24,0.612,down),0.452,rebound);
    }
    if(!jet && !water && dt>0.){
        // The upward pool view is no longer needed. Its binding now
        // carries the actual world-space displacement of the surface.
        before+=textureLoad(canopy,pixel,0).xyz;
    }
    let previous=g.history*vec4f(before,1.);
    let fixedUV=uvOf(vec4f(previous.xyz,max(0.001,previous.w)));
    // Resolved droplets have their own parallax in front of rock
    // and water. Select the dominant layer, limiting reuse near a
    // translucent edge where neither depth describes the whole pixel.
    let moments=read(scene,sampleUV);
    let alpha=sat(moments.a);
    let particle=moments.xyz/max(0.001,alpha);
    let movingUV=a.uv+particle.xy;
    let follow=alpha>0.51 && particle.z>0.038;
    let q=select(fixedUV,movingUV,follow);
    let distanceNow=select(c.a,particle.z,follow);
    let separation=length((fixedUV-movingUV)*g.res.xy);
    let crossingMotion=ramp(0.271,1.48,separation)*ramp(0.029,0.409,alpha);
    let mixed=1.-ramp(0.49,0.931,alpha);
    let rate=ramp(0.004,0.044,dt);
    carry=mix(carry,0.548-0.296*rate-0.19*mixed,crossingMotion);
    let curSky=distanceNow>=100.;
    let histSize=vec2i(textureDimensions(history));
    let histMax=histSize-vec2i(1);
    let imageSize=vec2i(textureDimensions(image));
    let imageMax=imageSize-vec2i(1);
    let below=mediumBoundary(ray(sampleUV))<0.;
    if(g.skyMode.x<0.5){
        if(curSky){
            let skyPrev=g.history*vec4f(direction,0.);
            let skyUV=uvOf(vec4f(skyPrev.xyz,max(0.001,skyPrev.w)));
            if(g.res.w>=0. && all(skyUV>vec2f(0.)) && all(skyUV<vec2f(1.)) && skyPrev.w>0.){
                let peekCov=textureSampleLevel(covHistory,linearClamp,skyUV,0.).r;
                let peekH=sampleFgHistorySigned(skyUV,histSize,histMax);
                if(peekCov>0.004 && abs(peekH.a)<100.){
                    let pFg=g.eye.xyz+abs(peekH.a)*direction;
                    let prevFg=g.history*vec4f(pFg,1.);
                    let fgUV=uvOf(vec4f(prevFg.xyz,max(0.001,prevFg.w)));
                    if(all(fgUV>vec2f(0.)) && all(fgUV<vec2f(1.)) && prevFg.w>0.){
                        let covFg=textureSampleLevel(covHistory,linearClamp,fgUV,0.).r;
                        let hFg=sampleFgHistorySigned(fgUV,histSize,histMax);
                        if(covFg>0.004 && abs(hFg.a)<100. && below==(hFg.a<0.)){
                            let fgMotion=distance(fgUV,a.uv)*g.res.y;
                            let decay=0.875*(1.-ramp(0.25,2.0,fgMotion));
                            let nextCov=covFg*decay;
                            if(nextCov>=0.008){
                                return TemporalOut(vec4f(hFg.rgb,hFg.a),clamp(nextCov,0.,1.));
                            }
                        }
                    }
                }
            }
            return TemporalOut(vec4f(0.,0.,0.,select(105.,-105.,below)),0.);
        }
        var lo=c.rgb;
        var hi=c.rgb;
        var hasSkyNeighbor=false;
        for(var oy=-1;oy<=1;oy++){
            for(var ox=-1;ox<=1;ox++){
                if(ox==0 && oy==0){continue;}
                let tap=textureLoad(image,clamp(pixel+vec2i(ox,oy),vec2i(0),imageMax),0);
                if(tap.a>=100.){
                    hasSkyNeighbor=true;
                }else{
                    lo=min(lo,tap.rgb);
                    hi=max(hi,tap.rgb);
                }
            }
        }
        let inBounds=all(q>vec2f(0.)) && all(q<vec2f(1.)) && previous.w>0. && g.res.w>=0.;
        var h=vec4f(0.,0.,0.,105.);
        var oldCov=0.;
        var oldFgValid=false;
        if(inBounds){
            oldCov=textureSampleLevel(covHistory,linearClamp,q,0.).r;
            if(!jet && !water && distance(q,a.uv)*g.res.y>0.047 && isSolidFg4x4(q,histSize,histMax)){
                h=reproject(q);
                oldFgValid=true;
            }else{
                h=sampleFgHistorySigned(q,histSize,histMax);
                oldFgValid=oldCov>0.004 && abs(h.a)<100.;
            }
        }
        let band=(hi-lo)*select(0.34,0.26,water || jet)+0.0014;
        let old=clamp(h.rgb,lo-band,hi+band);
        let same=oldFgValid && (below==(h.a<0.));
        let range=abs(h.a);
        let infinity=g.history*vec4f(direction,0.);
        let shift=distance(q,uvOf(vec4f(infinity.xyz,max(0.001,infinity.w))))*g.res.y;
        let parallax=shift*abs(1.-distanceNow/max(range,0.038));
        let still=select(ramp(1.09,0.051,parallax),ramp(0.002,0.00005,distance(q,a.uv)),water || jet);
        let hd=abs(range-distanceNow)/(0.1+distanceNow);
        let motion=distance(q,a.uv)*g.res.y;
        let agree=max(still*0.98,ramp(0.17,0.011,hd));
        let phase=fract((q-a.uv)*vec2f(textureDimensions(history)));
        let blur=dot(phase,1.-phase);
        let loss=sat(3.21*blur)*ramp(0.03,0.31,motion);
        let useful=0.682+0.693*dot(delta,delta)+0.089*ramp(0.027,0.224,hd);
        let fixedLimit=mix(0.968,0.879,ramp(0.91,7.6,motion));
        let limit=mix(mix(0.921,0.781,ramp(0.73,5.1,motion)),max(useful,0.801),loss);
        let coverage=select(0.,ramp(1.34,0.15,parallax),!jet && !water);
        let stable=mix(limit,fixedLimit,coverage*0.49);
        let weight=select(0.,min(stable,carry+0.067*coverage)*agree,inBounds && same);
        let fresh=select(read(image,uv).rgb,sampleFgImage(uv,imageSize,imageMax,c.rgb),hasSkyNeighbor);
        var current=mix(c.rgb,fresh,0.125+0.69*ramp(0.59,0.,weight));
        if(jet){
            current=jetBlur(sampleUV,flowPos,current,velocity);
        }else if(g.eye.z< -15. && g.eye.y>0. && !water){
            current=crossing(sampleUV,current,c.a);
        }
        let outRgb=select(current,mix(current,old,weight),oldFgValid && inBounds && same);
        var covWeight=0.;
        if(inBounds && g.res.w>=0.){
            if(oldCov<=0.004){
                let skyShift=distance(q,a.uv)*g.res.y;
                if(skyShift<0.5 && parallax<0.25){
                    covWeight=0.875;
                }
            }else if(same){
                covWeight=min(0.875,weight);
            }
        }
        let outCov=clamp(mix(1.,oldCov,covWeight),0.,1.);
        return TemporalOut(vec4f(outRgb,select(distanceNow,-distanceNow,below)),outCov);
    }
    let histCoord=q*vec2f(histSize)-0.5;
    let histBase=vec2i(floor(histCoord));
    let h00=textureLoad(history,clamp(histBase,vec2i(0),histMax),0);
    let h10=textureLoad(history,clamp(histBase+vec2i(1,0),vec2i(0),histMax),0);
    let h01=textureLoad(history,clamp(histBase+vec2i(0,1),vec2i(0),histMax),0);
    let h11=textureLoad(history,clamp(histBase+vec2i(1,1),vec2i(0),histMax),0);
    let nearestHistPx=clamp(vec2i(floor(q*vec2f(histSize))),vec2i(0),histMax);
    let nearestH=textureLoad(history,nearestHistPx,0);
    let nearestSky=abs(nearestH.a)>=100.;
    let histHasSky=(abs(h00.a)>=100.)||(abs(h10.a)>=100.)||(abs(h01.a)>=100.)||(abs(h11.a)>=100.);
    var h:vec4f;
    if(!jet && !water && distance(q,a.uv)*g.res.y>0.047 && previous.w>0.01){
        h=reproject(q);
    }else{
        h=read(history,q);
    }
    if(!curSky && histHasSky){
        h=nearestH;
    }
    let wTap=textureLoad(image,clamp(pixel-vec2i(1,0),vec2i(0),imageMax),0);
    let eTap=textureLoad(image,clamp(pixel+vec2i(1,0),vec2i(0),imageMax),0);
    let nTap=textureLoad(image,clamp(pixel-vec2i(0,1),vec2i(0),imageMax),0);
    let sTap=textureLoad(image,clamp(pixel+vec2i(0,1),vec2i(0),imageMax),0);
    let hasSkyNeighbor=!curSky && ((wTap.a>=100.)||(eTap.a>=100.)||(nTap.a>=100.)||(sTap.a>=100.));
    let w=select(wTap.rgb,c.rgb,!curSky && wTap.a>=100.);
    let e=select(eTap.rgb,c.rgb,!curSky && eTap.a>=100.);
    let n=select(nTap.rgb,c.rgb,!curSky && nTap.a>=100.);
    let s=select(sTap.rgb,c.rgb,!curSky && sTap.a>=100.);
    let lo=min(c.rgb,min(min(w,e),min(n,s)));
    let hi=max(c.rgb,max(max(w,e),max(n,s)));
    let band=(hi-lo)*select(0.34,0.26,water || jet)+0.0014;
    let old=clamp(h.rgb,lo-band,hi+band);
    // Encode the medium on the camera side of the waterline in the
    // sign of the retained range. A moving crest can expose a distant
    // wall with the same depth as the previous underwater background.
    let same=below==(h.a<0.);
    let range=abs(h.a);
    let oldSky=(range>=100.) || (!curSky && histHasSky && nearestSky);
    let crossSky=curSky!=oldSky;
    let valid=same && !crossSky && all(q>vec2f(0.)) && all(q<vec2f(1.)) && previous.w>0. && g.res.w>=0.;
    // A rotation shifts the whole ray, even when its coverage alternates
    // between a fine branch and the sky. Translation separates the two
    // depths: discard history once their projected parallax is visible.
    let infinity=g.history*vec4f(direction,0.);
    let shift=distance(q,uvOf(vec4f(infinity.xyz,max(0.001,infinity.w))))*g.res.y;
    let parallax=shift*abs(1.-distanceNow/max(range,0.038));
    let still=select(ramp(1.09,0.051,parallax),ramp(0.002,0.00005,distance(q,a.uv)),water || jet);
    let hd=abs(range-distanceNow)/(0.1+distanceNow);
    let motion=distance(q,a.uv)*g.res.y;
    let agree=select(max(still*0.98,ramp(0.17,0.011,hd)),0.,crossSky);
    // In a pan, give the fresh sample more weight as it approaches
    // the centre of the output pixel. Fractional motion softens the
    // history more than a shift of an integer number of pixels.
    let phase=fract((q-a.uv)*vec2f(textureDimensions(history)));
    let blur=dot(phase,1.-phase);
    let loss=sat(3.21*blur)*ramp(0.03,0.31,motion);
    let useful=0.682+0.693*dot(delta,delta)+0.089*ramp(0.027,0.224,hd);
    let fixedLimit=mix(0.968,0.879,ramp(0.91,7.6,motion));
    let limit=mix(mix(0.921,0.781,ramp(0.73,5.1,motion)),max(useful,0.801),loss);
    let coverage=select(0.,ramp(1.34,0.15,parallax),!jet && !water);
    let stable=mix(limit,fixedLimit,coverage*0.49);
    let weight=select(0.,min(stable,carry+0.067*coverage)*agree,valid);
    var current=select(mix(c.rgb,read(image,uv).rgb,0.125+0.69*ramp(0.59,0.,weight)),c.rgb,hasSkyNeighbor);
    if(jet){
        current=jetBlur(sampleUV,flowPos,current,velocity);
    }else if(g.eye.z< -15. && g.eye.y>0. && !water){
        current=crossing(sampleUV,current,c.a);
    }
    return TemporalOut(vec4f(mix(current,old,weight),select(distanceNow,-distanceNow,below)),1.);
}
fn film(c:vec3f)->vec3f{
    let x=max(c,vec3f(0.));
    let q=(x*(2.51*x+0.03))/(x*(2.43*x+0.59)+0.14);
    return pow(clamp(q,vec3f(0.),vec3f(1.)),vec3f(0.4545));
}
struct Cap{
    @builtin(position) pos: vec4f,
    @location(0) uv: vec2f,
    @location(1) detail: vec4f,
}
@vertex fn bead(@location(0) p:vec3f,@location(1) tilt:vec4f,@location(3) st:vec2f)->Cap{
    let fall=tilt.z;
    let q=vec2f(2.42*(st.x-0.5),mix(-1.26-2.17*fall,1.28,st.y));
    let scale=vec2f(2.*g.res.y/g.res.x,-2.);
    let pos=(p.xy+q*p.z)*scale;
    return Cap(vec4f(pos,0.,1.),q,vec4f(tilt.xyz,p.z));
}
// A pinned contact line forms a spherical cap. A sliding bead leaves
// a thin wake behind it. Accumulate surface slopes on the port before
// tracing through the combined air-water-glass interface.
@fragment fn cap(a:Cap)->@location(0) vec4f{
    let tilt=a.detail.xy;
    let speed=a.detail.z;
    let q=a.uv;
    let trail=ramp(0.13,-1.37,q.y);
    let shift=q.x+0.086*q.y*tilt.x+0.048*tilt.y*sin(5.3*q.y+tilt.x);
    let shape=0.91-0.074*speed+0.093*tilt.y+0.048*sin(6.7*q.y+tilt.y)+0.102*q.y*speed;
    let r=vec2f(shift/shape,q.y/(0.98+speed*0.46+tilt.x*0.09));
    let dist=length(r);
    let width=clamp(0.00214/a.detail.w,0.12,0.46);
    let body=ramp(1.02+width,0.98-width,dist);
    let fillet=speed*exp(-12.*sq(shift))*trail*ramp(-1.17-2.16*speed,-1.03,q.y);
    let slope=r*inverseSqrt(max(0.19,1.29-dot(r,r)));
    let radial=body*slope+fillet*vec2f(3.21*shift,-0.13);
    return vec4f(radial,a.detail.w*(body+fillet),body+fillet*0.64);
}
fn port(uv:vec2f)->vec4f{
    let texel=vec2f(g.res.y/g.res.x,1.)*0.0031;
    let a=read(rays,uv)*0.28;
    let b=read(rays,uv+vec2f(texel.x,0.))+read(rays,uv-vec2f(texel.x,0.));
    let c=read(rays,uv+vec2f(0.,texel.y))+read(rays,uv-vec2f(0.,texel.y));
    let shape=a+0.18*(b+c);
    if(shape.w<0.003){return vec4f(0.);}
    let r=shape.z/max(0.07,shape.w);
    let coverage=sat(shape.w)*ramp(0.0014,0.0076,r);
    let skew=shape.xy*inverseSqrt(1.+dot(shape.xy,shape.xy));
    let offset=-skew*(0.043+2.67*r)*ramp(0.001,0.005,r);
    let toSun=(g.vp*vec4f(g.light.xyz,0.)).xy*vec2f(-g.res.x/g.res.y,1.);
    let source=normalize(vec3f(toSun+0.74*(uv-0.5),-0.78));
    let normal=normalize(vec3f(skew,-0.42));
    let sunlight=pow(sat(dot(normal,source)),41.);
    let pole=vec3f((uv.x-0.5)*0.71,0.81,-0.56);
    let glint=pow(sat(dot(normal,normalize(pole))),18.);
    let radiance=read(history,uv-skew*vec2f(0.21,0.42)).rgb;
    let halo=(0.07+min(1.34,luminance(radiance)*1.17))*glint+sunlight*0.21;
    return vec4f(offset,coverage,halo*coverage);
}

// Trace through both sides of the film on the port. The inner face
// is planar, so an undisturbed film has no net angular deviation.
fn runningWater(uv:vec2f,aspect:vec2f)->vec4f{
    let field=read(image,uv);
    if(field.x<0.003){return vec4f(0.);}
    let px=1./vec2f(textureDimensions(image));
    let h=read(image,uv+vec2f(px.x,0.)).x-read(image,uv-vec2f(px.x,0.)).x;
    let v=read(image,uv+vec2f(0.,px.y)).x-read(image,uv-vec2f(0.,px.y)).x;
    let slope=vec2f(h,v)*aspect/(139.*px);
    let d=normalize(vec3f((uv-0.5)*1.1547/aspect,1.));
    let ripple=lod(uv*vec2f(2.36,1.703)-g.eye.w*vec2f(0.017,0.613),4,1.97);
    let n=normalize(vec3f(slope+0.096*field.x*(ripple.rg-0.5),-1.));
    let wet=refract(d,vec3f(0.,0.,-1.),0.75019);
    let bent=refract(wet,n,1.333);
    let outgoing=select(reflect(wet,n),bent,bent.z>0.);
    let delta=(outgoing.xy/max(0.31,abs(outgoing.z))-d.xy/d.z)*0.866;
    let gloss=pow(sat(dot(normalize(vec3f(-0.49,-0.79,-0.5)),reflect(wet,n))),16.);
    let cover=ramp(0.018,0.164,field.x);
    let halo=gloss*0.192+field.a*(0.059+0.036*ripple.a);
    return vec4f(clamp(delta,vec2f(-0.148),vec2f(0.148))*cover,cover*(0.49+0.61*field.a),halo*cover);
}

// Radius of the defocused surface in units of image height. The
// window is 6.7 cm in front of the virtual pupil.
fn portCircle(uv:vec2f)->f32{
    let pixel=vec2i(clamp((uv+g.sampleOffset.xy)*g.res.xy,vec2f(0.),g.res.xy-1.));
    let depth=poolAt(pixel).w;
    return select(0.,sat((1./max(0.067,depth)-3.1)/11.83),depth>0.065);
}
@fragment fn lens(a:Quad)->@location(0) vec4f{
    let st=a.uv*2.-1.;
    let radius=dot(st,st);
    var uv=a.uv;
    let aspect=vec2f(g.res.y/g.res.x,1.);
    let original=uv;
    var coverage=1.;
    var liquid=vec2f(0.);
    var meniscus=0.;
    if(abs(g.eye.y)<0.31){
        // A capillary fillet curves gradually into the water and has a
        // much smaller radius on the air side. Its steepest facets pick
        // up a narrow reflection of light from the upper hemisphere.
        let d=ray(uv+g.sampleOffset.xy);
        let contact=rimHeight(d);
        let h=contact.x;
        let grad=vec2f(dpdxFine(h),dpdyFine(h));
        let axis=grad*inverseSqrt(1e-14+dot(grad,grad));
        let extent=clamp(contact.y/capillaryLength,0.,1.414);
        let width=(0.61+0.51*extent)*capillaryLength;
        let wet=exp(-sq(h/(width*select(0.794,0.439,h>0.))));
        meniscus=exp(-sq((h+0.19*width)/(width*0.28)));
        let glint=exp(-sq((h-0.283*width)/(width*0.153)));
        let bend=wet*(0.0043+0.031*clamp(-h/width,-1.,1.));
        uv-=axis*aspect*bend;
        liquid+=vec2f(0.78*wet,glint*(0.034+0.093*extent));
    }
    if(g.motion.w<0.42 && g.eye.y>0.){
        let t=g.motion.w;
        let peel=ramp(0.42,0.014,t);
        let q=uv/aspect-vec2f(0.,2.74*t);
        let sheet=lod(q*vec2f(0.69,0.24),0,1.83);
        let gradient=lod(q*vec2f(0.19,0.081)+sheet.xy*0.08,4,2.1);
        let film=peel*ramp(0.24,0.68,sheet.r);
        uv+=(gradient.xy-0.5)*film*aspect*0.097;
        liquid.x+=0.61*film;
    }
    if(g.wake.w>=2.){
        let film=runningWater(a.uv,aspect);
        uv+=film.xy*aspect;
        liquid+=film.zw;
    }
    if((u32(g.wake.w)&1u)>0u){
        let drop=port(a.uv);
        let onGlass=ramp(0.,0.061,g.motion.w);
        uv+=drop.xy*aspect*onGlass;
        liquid+=drop.zw*onGlass;
        coverage=ramp(0.,1.16,liquid.x);
    }
    let px=g.sampleOffset.zw;
    let histSize=vec2i(textureDimensions(history));
    let histMax=histSize-vec2i(1);
    let covCenter=select(1.,clamp(textureSampleLevel(covHistory,linearClamp,uv,0.).r,0.,1.),g.skyMode.x<0.5);
    let stored=select(read(history,uv),sampleFgHistory(uv,histSize,histMax),g.skyMode.x<0.5);
    let focus=vec4f(stored.rgb,abs(stored.a));
    var c=focus.rgb;
    let focusIsSky=(focus.a>=100.)||(g.skyMode.x<0.5 && covCenter<=0.004);
    let centerPx=clamp(vec2i(floor(uv*vec2f(histSize))),vec2i(0),histMax);
    let hx0=textureLoad(history,clamp(centerPx+vec2i(1,0),vec2i(0),histMax),0);
    let hx1=textureLoad(history,clamp(centerPx-vec2i(1,0),vec2i(0),histMax),0);
    let hy0=textureLoad(history,clamp(centerPx+vec2i(0,1),vec2i(0),histMax),0);
    let hy1=textureLoad(history,clamp(centerPx-vec2i(0,1),vec2i(0),histMax),0);
    let cx0=textureLoad(covHistory,clamp(centerPx+vec2i(1,0),vec2i(0),histMax),0).r;
    let cx1=textureLoad(covHistory,clamp(centerPx-vec2i(1,0),vec2i(0),histMax),0).r;
    let cy0=textureLoad(covHistory,clamp(centerPx+vec2i(0,1),vec2i(0),histMax),0).r;
    let cy1=textureLoad(covHistory,clamp(centerPx-vec2i(0,1),vec2i(0),histMax),0).r;
    let useTap=array<bool,4>(
        focusIsSky || (abs(hx0.a)<100. && (g.skyMode.x>=0.5 || cx0>=0.95)),
        focusIsSky || (abs(hx1.a)<100. && (g.skyMode.x>=0.5 || cx1>=0.95)),
        focusIsSky || (abs(hy0.a)<100. && (g.skyMode.x>=0.5 || cy0>=0.95)),
        focusIsSky || (abs(hy1.a)<100. && (g.skyMode.x>=0.5 || cy1>=0.95)));
    let halo=select(c,hx0.rgb,useTap[0])
            +select(c,hx1.rgb,useTap[1])
            +select(c,hy0.rgb,useTap[2])
            +select(c,hy1.rgb,useTap[3]);
    let day=ramp(-0.15,0.17,g.eye.y);
    // Compare stops, so a highlight near a silhouette cannot drive
    // adjacent pixels below black.
    let center=luminance(c);
    let rim=0.25*luminance(halo);
    let texture=(center-rim)/(0.008+rim+center);
    let restored=c*exp2(1.197*texture);
    c=mix(c+clamp(c-0.25*halo,-c*0.64,c*0.64)*0.29,restored,day);
    // Keep the landscape in focus. Nearby leaves and the bank can come
    // closer than the virtual lens's minimum focusing distance.
    if(focus.a<0.64){
        let blur=min(4.8,max(0.,0.326/max(0.048,focus.a)-0.914));
        var nearSum=0.25*halo;
        var nearW=1.;
        for(var i=0;i<8;i++){
            let offset=dir(gold*f32(i))*sqrt((f32(i)+0.4)/8.)*px*blur;
            if(g.skyMode.x<0.5){
                let tapPx=clamp(vec2i(floor((uv+offset)*vec2f(histSize))),vec2i(0),histMax);
                let tap=textureLoad(history,tapPx,0);
                let tapCov=textureLoad(covHistory,tapPx,0).r;
                let keep=select(0.,1.,tapCov>0.05 && abs(tap.a)<100.);
                nearSum+=tap.rgb*keep;
                nearW+=keep;
            }else{
                nearSum+=read(history,uv+offset).rgb;
                nearW+=1.;
            }
        }
        c=mix(c,nearSum/max(1.,nearW),ramp(0.,1.16,blur));
    }
    if(abs(g.eye.y)<0.43){
        // A foreground bubble and the view through clear water have
        // different conjugate distances. Gather the film over the full
        // aperture. Use a smaller circle for the reflected scene.
        let size=portCircle(uv);
        let maxRadius=0.866*0.00108*11.83;
        let taps=65;
        var front=vec3f(0.);
        var total=0.;
        var sharp=vec3f(0.);
        var light=0.;
        var weight=0.;
        for(var i=0;i<taps;i++){
            let u=(f32(i)+0.5)/f32(taps);
            let v=u*sqrt(u);
            let spot=uv+dir(gold*f32(i))*v*maxRadius*aspect;
            let source=portCircle(spot);
            let reach=max(source,0.091);
            let w=3.*u*u*ramp(1.13*reach+0.001,0.812*reach,v)/sq(reach);
            if(w<=0.){continue;}
            let stored=read(history,spot);
            let available=ramp(0.054,0.114,source)*ramp(0.47,0.316,abs(stored.a));
            if(available<=0.){continue;}
            let pixel=vec2i(clamp((spot+g.sampleOffset.xy)*g.res.xy,vec2f(0.),g.res.xy-1.));
            let clean=textureLoad(surfaces,pixel,6,0);
            let transmit=clean.a;
            let sceneColor=min(clean.rgb,stored.rgb/max(0.073,transmit));
            let foam=max(vec3f(0.),stored.rgb-sceneColor*transmit);
            let a=w*available;
            front+=a*foam;
            total+=a;
            let radius=max(0.046,0.306*max(source,size));
            let back=available*3.*u*u*ramp(1.31*radius,0.73*radius,v)/sq(radius);
            sharp+=back*sceneColor;
            light+=back;
            weight+=a*transmit;
        }
        let behind=mix(c,sharp/max(0.001,light),sat(light/f32(taps)));
        let coverage=sat(total/f32(taps));
        let aperture=(front+weight*behind)/max(0.001,total);
        let blend=ramp(0.43,0.23,abs(g.eye.y))*coverage;
        c=mix(c,aperture,blend);
    }
    if(liquid.x>0.003){
        let spread=(0.0031+0.0134*liquid.x)*aspect;
        var diffused=c;
        for(var i=0;i<10;i++){
            let offset=dir(gold*f32(i))*sqrt((f32(i)+0.4)/10.)*spread;
            diffused+=read(history,uv+offset).rgb;
        }
        let glint=vec3f(0.69,0.76,0.71)*liquid.y;
        let wet=diffused/11.0+vec3f(0.004,0.006,0.006);
        let dispersed=mix(c,wet,min(0.97,liquid.x));
        c=mix(read(history,original).rgb,dispersed,coverage)*(1.-meniscus*0.318)+glint;
    }
    var bloom=vec3f(0.);
    var local=0.;
    for(var i=0;i<9;i++){
        let r=f32(i)/9.;
        let o=dir(f32(i)*gold)*px*(2.+r*r*39.);
        let tapPx=clamp(vec2i(floor((uv+o)*vec2f(histSize))),vec2i(0),histMax);
        let tap=textureLoad(history,tapPx,0);
        let tapCov=textureLoad(covHistory,tapPx,0).r;
        let keep=select(1.,0.,!focusIsSky && (abs(tap.a)>=100. || (g.skyMode.x<0.5 && tapCov<0.5)));
        let s=select(c,tap.rgb,keep>0.5);
        let sampleY=luminance(s);
        local+=((center-sampleY)/(0.019+center+sampleY))*keep;
        bloom+=(max(vec3f(0.),s-0.78)/(1.+0.34*luminance(s)))*keep;
    }
    c*=exp2(local*0.051*day);
    c+=bloom*0.014;
    c*=exposureMeter.y*(1.09-0.089*radius);
    let air=day;
    c=film(c*mix(vec3f(1.03,0.98,1.06),vec3f(1.121,1.083,1.019),air));
    let y=luminance(c);
    // Retain texture in the sunlit mist and a deeper toe under the canopy.
    let mid=ramp(0.11,0.336,y)*(1.-ramp(0.52,0.72,y));
    c*=1.+0.113*mid-0.014*ramp(0.58,0.89,y);
    c-=air*vec3f(0.032,0.035,0.046)*ramp(0.187,0.023,y);
    c=mix(vec3f(luminance(c)),c,0.932-0.046*air);
    c+=(hash(a.pos.xy+g.res.z)-0.5)*0.012;
    return vec4f(c,1.);
}
