// Painted detail tiles for fibrous matter: hay, single wisps, weathered timber
// and sawn end grain. Each painter fills a linear height field and a gentle
// tint around white, so the vertex colours still decide the hue.
const TAU=Math.PI*2
function random(seed) {
  let s=seed>>>0
  return ()=>{
    s=(s+0x6d2b79f5)|0
    let t=Math.imul(s^(s>>>15),s|1)
    t^=t+Math.imul(t^(t>>>7),t|61)
    return ((t^(t>>>14))>>>0)/4294967296
  }
}
const mix=(a,b,t)=>a+(b-a)*t
const step=(a,b,x)=>{const t=Math.max(0,Math.min(1,(x-a)/(b-a)));return t*t*(3-2*t)}
/** Tiling value noise with w × h cells. */
function field(r,w,h) {
  const v=Float32Array.from({length:w*h},r)
  return (x,y)=>{
    x=(x-Math.floor(x))*w;y=(y-Math.floor(y))*h
    const i=Math.floor(x)%w,j=Math.floor(y)%h,a=x%1,b=y%1,p=(i+1)%w,q=(j+1)%h,s=a*a*(3-2*a),t=b*b*(3-2*b)
    return mix(mix(v[j*w+i],v[j*w+p],s),mix(v[q*w+i],v[q*w+p],s),t)
  }
}
const blank=size=>({rgb:new Float32Array(size*size*3),height:new Float32Array(size*size),alpha:null,rough:new Float32Array(size*size).fill(.95)})

/** One bent blade from [u,v] along angle a (0 points up +V), drawn over what lies below it. */
function blade(out,size,{u,v,a,bend,length,width,taper,tone,level},wrap) {
  const n=Math.max(4,Math.ceil(length*size*1.6))
  for (let i=0;i<=n;i++) {
    const t=i/n,b=a+bend*t,w=Math.max(.62/size,width*(1-taper*t))
    if (i) {u+=Math.sin(b)*length/n;v+=Math.cos(b)*length/n}
    const r=Math.ceil(w*size)
    for (let k=-r;k<=r;k++) {
      const d=k/size/w
      if (Math.abs(d)>1) continue
      let x=Math.round(u*size+k*Math.cos(b)),y=Math.round(v*size-k*Math.sin(b))
      if (wrap) {x=(x%size+size)%size;y=(y%size+size)%size}
      else if (x<1||y<0||x>size-2||y>size-2) continue
      const p=y*size+x,l=1-.34*d*d-.10*Math.max(0,d)
      for (let c=0;c<3;c++) out.rgb[p*3+c]=tone[c]*l
      out.height[p]=level+.22*(1-d*d)
      if (out.alpha) out.alpha[p]=1
    }
  }
}
// Dry stalk, leaf that kept some green, bleached stem.
const tones=[[1,.96,.86],[.92,.98,.86],[1,.99,.95],[.93,.88,.77]]
const shade=(r,k)=>{const q=tones[Math.floor(r()*tones.length)];return q.map(v=>v*k)}

const painters={
  // Matted stalks, mostly along V. One tile spans about .4 m.
  hay(size,r) {
    const out=blank(size),flow=field(r,4,3)
    for (let i=0;i<size*size;i++) out.rgb.set([.27,.25,.19],i*3)
    for (let i=0,n=1500;i<n;i++) {
      const q=i/n,u=r(),v=r()
      blade(out,size,{u,v,a:(flow(u,v)-.5)*1.5+(r()-.5)*(.5+(r()<.12?2:0)),bend:(r()-.5)*.7,length:mix(.16,.62,r()),
        width:mix(.0030,.0068,r()),taper:.5,tone:shade(r,mix(.34,.86,q**.8)+.16*r()),level:.6*q},true)
    }
    return out
  },
  // A loose tuft that starts unevenly near V 0 and frays towards V 1, clear in between.
  wisp(size,r) {
    const out=blank(size)
    out.alpha=new Float32Array(size*size)
    for (let i=0,n=110;i<n;i++) {
      const q=i/n,u=mix(.06,.94,r()),long=i%4===0
      blade(out,size,{u:.5+(u-.5)*.86,v:long?.02+.05*r():.30*r()**1.4,a:(u-.5)*.22+(r()-.5)*.30,bend:(r()-.5)*.6,length:long?mix(.74,.92,r()):mix(.28,.68,r()),
        width:mix(.0065,.0125,r()),taper:.6,tone:shade(r,mix(.62,1,q)*mix(.86,1,r())),level:.5*q},false)
    }
    return out
  },
  // Grey timber: raised summer wood, washed-out furrows and drying cracks along U.
  timber(size,r) {
    const out=blank(size),warp=field(r,3,5),a=field(r,2,64),b=field(r,3,150),c=field(r,7,230),stain=field(r,3,6)
    const cracks=Array.from({length:16},()=>({u:r(),v:r(),l:mix(.06,.30,r()**1.5),s:(r()-.5)*.03,w:mix(.0014,.0034,r()),k:r()*TAU}))
    for (let y=0;y<size;y++) for (let x=0;x<size;x++) {
      const u=x/size,v=y/size,q=v+.05*(warp(u,v)-.5),g=.26*a(u,q)+.38*b(u,q)+.36*c(u,q)
      let crack=0
      for (const {u:cu,v:cv,l,s,w,k} of cracks) {
        let d=u-cu;d-=Math.round(d)
        if (Math.abs(d)>l) continue
        let e=v-cv-s*d/l-.0016*Math.sin(d*26+k);e-=Math.round(e)
        const open=w*(1-(d/l)**2)
        crack=Math.max(crack,1-step(open*.35,open+.55/size,Math.abs(e)))
      }
      const ridge=step(.28,.72,g),p=y*size+x,l=mix(.83,.97,ridge)*(.93+.14*(stain(u,v)-.5)*2*.6)*(1-.62*crack)
      out.rgb.set([l,l*mix(.955,1,ridge),l*mix(.885,.995,ridge)],p*3)
      out.height[p]=.45*g+.18*ridge-.55*crack
      out.rough[p]=.92+.08*crack
    }
    return out
  },
  // Sawn end of a trunk: the pith sits at .5, .5 and the bark at radius .5.
  endgrain(size,r) {
    const out=blank(size),wave=field(r,7,3),fleck=field(r,64,64),checks=Array.from({length:9},(_,i)=>({a:(i+.8*r())/9*TAU,from:mix(.05,.5,r()),to:mix(.7,1.02,r()),w:mix(.010,.028,r())}))
    for (let y=0;y<size;y++) for (let x=0;x<size;x++) {
      const X=(x+.5)/size*2-1,Y=(y+.5)/size*2-1,d=Math.hypot(X,Y),a=Math.atan2(Y,X),k=d*(1+.10*(wave(a/TAU,.3)-.5)),ring=(k*13+.6*Math.sin(k*9))%1
      let crack=d<.05?1-d/.05:0
      for (const c of checks) {
        let e=a-c.a-.05*Math.sin(d*6+c.a);e-=TAU*Math.round(e/TAU)
        const along=step(c.from,c.from+.2,d)*(1-step(c.to-.1,c.to,d))
        crack=Math.max(crack,along*(1-step(c.w*.4,c.w+1.1/size,Math.abs(e)*d)))
      }
      const p=y*size+x,l=(1-.24*ring**2.4)*(.93+.12*(fleck(X/2,Y/2)-.5))*(1-.70*crack)*mix(.90,1,step(.2,.75,d))
      out.rgb.set([l,l*.975,l*.93],p*3)
      out.height[p]=.10*ring+.10*fleck(X/2,Y/2)-.6*crack
    }
    return out
  }
}
export const painted=kind=>Object.hasOwn(painters,kind)
export function paint(kind,size) {
  return painters[kind](size,random(0x4f1bbcdd^[...kind].reduce((n,c)=>n*31+c.charCodeAt(0)|0,7)))
}
/** Mip chain of a cut-out tile. Every level keeps the covered share of the first, so tufts do not dissolve with distance. */
export function cutoutMips(data,size,cut=.5) {
  // Hidden texels take the mean colour, otherwise the cut edge would pick up black.
  const mean=[0,0,0]
  let on=0
  for (let i=0;i<data.length;i+=4) if (data[i+3]) {on++;for (let c=0;c<3;c++) mean[c]+=data[i+c]}
  for (let i=0;i<data.length;i+=4) if (!data[i+3]) for (let c=0;c<3;c++) data[i+c]=mean[c]/on
  const share=on/(size*size),levels=[{data,width:size,height:size}]
  let from=data,raw=Float32Array.from({length:size*size},(_,i)=>data[i*4+3])
  for (let n=size>>1;n>=1;n>>=1) {
    const next=new Uint8Array(n*n*4),alpha=new Float32Array(n*n),m=n*2
    for (let y=0;y<n;y++) for (let x=0;x<n;x++) {
      const at=[0,1,m,m+1].map(k=>(y*2*m+x*2)+k),p=y*n+x
      for (let c=0;c<3;c++) next[p*4+c]=at.reduce((s,k)=>s+from[k*4+c],0)/4
      alpha[p]=at.reduce((s,k)=>s+raw[k],0)/4
    }
    const limit=Math.max(1,[...alpha].sort((a,b)=>b-a)[Math.min(n*n-1,Math.round(share*n*n))]),gain=255*cut/limit
    for (let i=0;i<n*n;i++) next[i*4+3]=Math.min(255,alpha[i]*gain)
    levels.push({data:next,width:n,height:n})
    from=next;raw=alpha
  }
  return levels
}
