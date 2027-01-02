// Tileable bark, one metre around the stem by two along it. Every lattice
// wraps, so the charts repeat without a seam. Heights in metres.
const clamp=x=>x<0?0:x>1?1:x
function hash(x,y,s){
  let a=Math.imul(x+7,374761393)^Math.imul(y+13,668265263)^Math.imul(s+1,1274126177)
  a=Math.imul(a^a>>>13,1274126177)
  return ((a^a>>>16)>>>0)/4294967296
}
// Value noise with m by n cells on the tile. The random numbers at the corners
// are drawn once per lattice, with one row and column more for the wrap.
const lattices=[]
function noise(u,v,m,n,s){
  let g=lattices[s]
  if(!g||g.m!==m||g.n!==n){
    g=lattices[s]={m,n,at:new Float64Array((m+1)*(n+1))}
    for(let l=0;l<=n;l++)for(let k=0;k<=m;k++)g.at[l*(m+1)+k]=hash(k%m,l%n,s)
  }
  const x=u*m,y=v*n,i=Math.floor(x),j=Math.floor(y),a=x-i,b=y-j,p=a*a*(3-2*a),q=b*b*(3-2*b)
  const o=(j-Math.floor(j/n)*n)*(m+1)+i-Math.floor(i/m)*m,t=g.at,r=o+m+1
  return (t[o]*(1-p)+t[o+1]*p)*(1-q)+(t[r]*(1-p)+t[r+1]*p)*q
}
// The living layer pushes the old bark apart around the stem, so it tears in
// long vertical lines. Every line wanders by itself: where two come together
// the ridge between them runs out to a point, where one closes for a while two
// ridges join. What is left dries out and breaks across.
const wave=(y,n,k,s)=>{const i=Math.floor(y),t=y-i,a=hash(((i%n)+n)%n,k,s),b=hash((((i+1)%n)+n)%n,k,s);return a+(b-a)*t*t*(3-2*t)-.5}
const rows=new Map()
// Place and strength of each line in one row of the tile.
function tears(v,o){
  let r=rows.get(o.s)
  if(!r)rows.set(o.s,r={v:NaN,x:new Float64Array(o.m),d:new Float64Array(o.m)})
  if(r.v!==v){
    r.v=v
    for(let k=0;k<o.m;k++){
      r.x[k]=k+.5+o.wander*(1.25*wave(v*9,9,k,o.s)+.55*wave(v*23,23,k,o.s+1)+.16*wave(v*67,67,k,o.s+2))
      r.d[k]=clamp((wave(v*7+hash(k,1,o.s+4),7,k,o.s+3)+.5-o.closed)/(1-o.closed)*1.5)
    }
  }
  return r
}
// Strips between the lines, cut into plates. Distances in metres.
const plate={id:0,lift:0,low:0,face:0,piece:0}
function plates(u,v,y,o,chip){
  const r=tears(v,o),x=(u-Math.floor(u))*o.m,i=Math.floor(x)
  let left=-9,right=99,own=i-3,a=0,b=0
  for(let k=i-2;k<=i+2;k++){
    const c=(k+o.m)%o.m,q=r.x[c]+(k-c)
    if(q<=x){own++;if(q>left){left=q;a=r.d[c]}}else if(q<right){right=q;b=r.d[c]}
  }
  // Strips are counted, not named after their line, so nothing jumps where two
  // lines cross.
  own=(own+o.m)%o.m
  let lift=0,low=0,face=1
  const tear=(d,strength)=>{
    if(strength<=0)return
    const half=o.half*(.25+.75*strength),depth=o.deep*(.35+.65*strength),flank=o.flank*(.6+.4*strength),t=clamp((d-half+chip)/flank)
    lift=Math.max(lift,depth*(1-t)**1.25);low=Math.max(low,strength*(1-t));face=Math.min(face,t)
  }
  tear((x-left)/o.m,a);tear((right-x)/o.m,b)
  const id=hash(own,2,o.s+5),{gap,piece,depth}=cuts(y*o.cuts+7*id+o.slant*(hash(own,5,o.s+6)-.5)*(x-left),o.cuts,own)
  const k=clamp((depth-o.whole)/(1-o.whole))
  if(k>0){const t=clamp((gap*2/o.cuts-.0022*k+1.1*chip)/(.0026+.0036*k));lift=Math.max(lift,o.crack*(.3+.7*k)*(1-t));low=Math.max(low,.75*k*(1-t));face=Math.min(face,t)}
  plate.id=id;plate.piece=piece;plate.lift=lift;plate.low=low;plate.face=face
  return plate
}
// A surface that came off in layers: level steps with a broken edge.
function layers(x,sharp){const f=Math.floor(x),t=x-f;return f+clamp(t*sharp)}

// Irregular cuts along a line, wrapped over n steps. Returns the distance to
// the nearest one in steps, and a random number for the piece and the cut.
const cut={gap:0,piece:0,depth:0}
function cuts(y,n,s){
  const j=Math.floor(y),at=k=>{const w=((k%n)+n)%n;return k+.5+.86*(hash(w,s,71)-.5)}
  const own=y<at(j)?j-1:j,a=y-at(own),b=at(own+1)-y,near=a<b?own:own+1
  cut.gap=Math.min(a,b);cut.piece=hash(((own%n)+n)%n,s,72);cut.depth=hash(((near%n)+n)%n,s,73)
  return cut
}
const step=(a,b,x)=>{const t=clamp((x-a)/(b-a));return t*t*(3-2*t)}
const oakTears={m:28,s:31,wander:1.05,closed:.20,half:.0024,deep:.0235,flank:.0085,cuts:31,slant:.35,whole:.10,crack:.0165}
const limeTears={m:34,s:41,wander:1.7,closed:.40,half:.0013,deep:.0085,flank:.0085,cuts:21,slant:.6,whole:.22,crack:.0055}
const skins={
  // Old oak: ridges two to five centimetres wide that fork and close again,
  // broken across into plates three to ten centimetres long. Between them run
  // narrow tears one to two and a half centimetres deep.
  oak(u,v,out){
    const slow=noise(u,v,3,3,1),mid=noise(u,v,13,15,2),lump=noise(u,v,31,38,63),rough=noise(u,v,62,84,3),fine=noise(u,v,130,170,4),dust=noise(u,v,260,460,10),grain=noise(u,v,150,36,61)
    // Broken cork has sharp crests, not waves.
    const crest=1-Math.abs(2*noise(u+.030*(lump-.5),v+.040*(mid-.5)+.02*(rough-.5),46,40,64)-1),crumb=1-Math.abs(2*noise(u+.014*(rough-.5),v+.02*(lump-.5),104,110,65)-1)
    const chip=.0060*(lump-.5)+.0050*(rough-.5)+.0036*(fine-.5)+.0016*(dust-.5)
    const {id,piece,lift,low,face}=plates(u+.016*(noise(u,v,12,16,13)-.5)+.006*(lump-.5),v,v+.022*(noise(u,v,25,8,14)-.5)+.007*(noise(u,v,70,20,66)-.5)+.007*(rough-.5),oakTears,chip)
    // Plates flake off in layers; finer splits follow the grain.
    const scale=noise(u,v,30,24,57)*.55+noise(u+.01*(rough-.5),v,76,62,58)*.45,x=scale*3+piece*3,peel=.0016*(layers(x,4)-piece*3-1.5),broke=step(.70,1,x-Math.floor(x))
    const split=clamp(1-Math.abs(noise(u+.012*(rough-.5),v,38,8,59)-.5)/.05)*step(.42,.62,noise(u,v,17,12,60))
    const h=Math.max(0,.0262+.0085*(piece-.5)+.0040*(id-.5)+.0036*(mid-.5)+peel-.0036*split-lift)+(.0040*(lump-.5)+.0052*(crest-.6)+.0030*(rough-.5)+.0030*(crumb-.6)+.0028*(fine-.5)+.0021*(dust-.5)+.0024*(grain-.5))*(.55+.45*face)
    // Weathered grey faces, browner where a layer came off, brown to grey
    // floors. The shade in the tears is light that does not arrive, not paint.
    const floor=step(.25,1,low),edge=step(.05,.5,low)*(1-floor),fresh=clamp(.45*broke*step(.42,.66,noise(u,v,9,8,62))+.55*edge+.3*split)
    const grey=1.10+.34*(piece-.5)+.22*(slow-.5)+.30*(mid-.5)+.24*(lump-.5)+.40*(crest-.6)+.34*(rough-.5)+.36*(crumb-.6)+.40*(fine-.5)+.34*(dust-.5)+.26*(grain-.5)-.18*split
    const g=Math.max(.16,grey*(1-.55*floor)*(1-.14*edge)),warm=clamp(.75*fresh+.65*floor)
    out[0]=g*(1+.10*warm);out[1]=g*(1-.07*warm);out[2]=g*(1.04-.30*warm)
    return h
  },
  // Beech: a smooth, grained skin, stretched sideways as the stem grows. It
  // folds in fine level wrinkles, which bend around the scars of lost limbs.
  // Crusts of lichen lie on it in pale, sharp patches.
  beech(u,v,out){
    const slow=noise(u,v,3,4,1),mid=noise(u,v,9,16,2),rough=noise(u,v,28,60,3),fine=noise(u,v,100,190,4),dust=noise(u,v,250,500,10)
    let y=v+.014*(noise(u,v,5,7,22)-.5)+.005*(mid-.5),near=0,ring=0,pit=0
    // Scars: a sunken eye in a raised ring, with wrinkles pushed up over it
    // and two creases that hang down on either side.
    const X=u*3,Y=v*5,I=Math.floor(X),J=Math.floor(Y)
    for(let l=J-1;l<=J+1;l++)for(let k=I-1;k<=I+1;k++){
      const c=(k+3)%3,d=(l+5)%5,size=hash(c,d,81)
      if(size<.58)continue
      // No two are alike: some are an open eye, most have closed to a fold.
      const open=step(.45,.9,hash(c,d,88)),R=.012+.085*(size-.58)*(.5+hash(c,d,89)),tilt=(hash(c,d,90)-.5)*.5
      const X0=((k+.2+.6*hash(c,d,82))-X)/3+.020*(mid-.5)+.008*(rough-.5),z=((l+.2+.6*hash(c,d,83))-Y)*.4+.016*(mid-.5)+.007*(rough-.5)+tilt*X0,x=X0,e=Math.hypot(x,z*1.5)/R
      if(e>7)continue
      const g=Math.exp(-e*e/8);near=Math.max(near,g)
      y+=.34*R*g*(z<0?-1:.4)
      const part=.35+.65*noise(u,v,26,40,97),hoop=Math.exp(-(((e-1)/.34)**2))*part
      ring=Math.max(ring,hoop*(.35+.65*open));pit=Math.max(pit,open*part*Math.exp(-((e/.62)**2)),.5*part*Math.exp(-(((e-.66)/.13)**2)))
      const brow=z-.42*Math.abs(x)*(1+.5*tilt*Math.sign(x))+.85*R,span=Math.abs(x)/R
      if(span<4)pit=Math.max(pit,.5*part*Math.exp(-((brow/(.10*R+.0008))**2))*(1-span/4))
    }
    // Wrinkles at two scales, in bundles, closer beside a scar.
    const bundle=step(.34,.66,noise(u,v,4,13,85)+.5*near),folds=noise(u,y,5,120,84)-.5,lines=1-clamp(Math.abs(noise(u,y,6,90,86)-.5)/.055),hair=1-clamp(Math.abs(noise(u,y,11,230,87)-.5)/.09)
    const crease=lines*bundle*(.4+.6*mid),pore=clamp((noise(u,y,70,300,24)-.72)*7)*clamp((noise(u,v,7,60,23)-.45)*5)
    // Lichen: round crusts that run into each other, and dots.
    const crust=noise(u,v,9,17,27)*.62+noise(u,v,31,60,28)*.26+fine*.12,patch=step(.700,.735,crust),spot=step(.745,.765,noise(u,v,24,48,29)*.8+.2*fine)
    const green=step(.48,.62,noise(u,v,5,7,30)+.3*(rough-.5)),stain=step(.52,.72,noise(u,v,13,5,31)+.2*(rough-.5)),swell=noise(u,v,5,9,20)
    const h=.0040*(swell-.5)+.0011*(mid-.5)+.0008*(rough-.5)+.0009*(fine-.5)+.0006*(dust-.5)+.0008*pore+.0010*folds*(.4+bundle)-.0030*crease-.0012*hair*bundle+.0042*ring*(1-pit)-.0060*pit+.0007*Math.max(patch,spot)
    const g=Math.max(.2,(1.02+.20*(slow-.5)+.22*(mid-.5)+.22*(rough-.5)+.34*(fine-.5)+.22*(dust-.5))*(1-.20*stain)*(1-.42*crease)*(1-.16*hair*bundle)*(1-.36*pit)*(1+.08*ring))
    const pale=Math.max(patch,spot),k=pale*(.20+.16*slow)
    out[0]=g*(1-.04*green)+k*.86;out[1]=g*(1+.01*green)+k;out[2]=g*(1-.08*green)+k*.80
    return h
  },
  // Hornbeam: smooth like a beech, with pale lines that run up the stem between
  // darker, slightly sunken bands.
  hornbeam(u,v,out){
    const h=skins.beech(u,v,out),x=u+.030*(noise(u,v,4,5,91)-.5)+.012*(noise(u,v,13,17,92)-.5)
    const band=noise(x,v,15,3,93),line=clamp(1-Math.abs(noise(x+.41,v,24,4,94)-.5)/.055)*step(.35,.6,noise(u,v,9,7,95))
    const tone=.70+.38*step(.3,.7,band)+.48*line
    out[0]*=tone*1.02;out[1]*=tone;out[2]*=tone*(.95-.06*line)
    return h+.0030*(band-.5)-.0014*line
  },
  // Lime: a shallow net of long, flat ridges that lace into each other.
  lime(u,v,out){
    const slow=noise(u,v,3,3,1),mid=noise(u,v,14,12,2),rough=noise(u,v,46,50,3),fine=noise(u,v,110,120,4),dust=noise(u,v,240,420,10),grain=noise(u,v,130,26,61)
    const lump=noise(u,v,33,30,63),crumb=1-Math.abs(2*noise(u+.014*(rough-.5),v+.02*(lump-.5),104,90,65)-1),chip=.0034*(lump-.5)+.0028*(rough-.5)+.0024*(fine-.5)+.0012*(dust-.5)
    const {id,piece,lift,low:deep,face}=plates(u+.014*(noise(u,v,12,11,13)-.5)+.004*(lump-.5),v,v+.030*(noise(u,v,25,6,14)-.5),limeTears,chip)
    const split=clamp(1-Math.abs(noise(u+.01*(rough-.5),v,52,6,57)-.5)/.05)*step(.38,.6,noise(u,v,15,10,60)),flaky=noise(u,v,44,22,58),peel=.0012*layers(flaky*4,5)
    const h=Math.max(0,.0118+.0026*(id-.5)+.0020*(piece-.5)+.0020*(mid-.5)+peel-.0020*split-lift)+(.0022*(lump-.5)+.0022*(rough-.5)+.0020*(crumb-.6)+.0015*(fine-.5)+.0010*(dust-.5)+.0016*(grain-.5))*(.6+.4*face)
    const low=step(.25,1,deep),warm=clamp(.6*low+.35*step(.6,.8,noise(u,v,20,16,62))+.2*split)
    const g=Math.max(.2,(1.08+.16*(id-.5)+.20*(slow-.5)+.26*(mid-.5)+.24*(lump-.5)+.30*(crumb-.6)+.28*(rough-.5)+.34*(fine-.5)+.28*(dust-.5)+.28*(grain-.5)-.12*split)*(1-.48*low))
    out[0]=g*(1+.07*warm);out[1]=g*(1-.04*warm);out[2]=g*(1.02-.22*warm)
    return h
  }
}
// Cork seen from close by, on a tile of a fifth of a metre: short fibres
// along the grain, pores and a few hairline cracks.
function crumbs(u,v,out){
  const a=noise(u,v,9,5,41),b=noise(u,v,31,13,42),c=noise(u,v,64,27,43),d=noise(u,v,128,70,44),e=noise(u,v,150,190,47)
  const pore=clamp((noise(u,v,58,40,45)-.77)*6),hair=clamp(1-Math.abs(noise(u+.03*(b-.5),v+.06*(c-.5),13,5,46)-.5)/.012)*clamp(3*a-1.1)
  const h=.0007*(b-.5)+.0008*(c-.5)+.0007*(d-.5)+.0005*(e-.5)-.0011*pore-.0012*hair
  const g=.5+.10*(a-.5)+.16*(b-.5)+.20*(c-.5)+.22*(d-.5)+.18*(e-.5)-.16*pore-.18*hair
  out[0]=g*1.01;out[1]=g;out[2]=g*.98
  return h
}

/** Two RGBA charts: colour (square root coded) with height, and normal with
 * cavity and roughness. The colour multiplies the bark colour of the species. */
export const barkCharts=(skin,width=1024)=>charts(skins[skin]??skins.oak,width,width*2,1,2)
export const corkCharts=(width=384)=>charts(crumbs,width,width,.2,.2)
/** The same in parts for several workers: some rows each, then the rest. */
export const barkRows=(skin,from,to,width=1024)=>draw(skins[skin]??skins.oak,width,width*2,from,to)
export function joinBark(parts,width=1024){
  const h=new Float32Array(width*width*2),colour=new Uint8Array(width*width*8)
  let at=0
  for(const p of parts){h.set(p.h,at);colour.set(p.colour,4*at);at+=p.h.length}
  return finish(h,colour,width,width*2,1,2)
}
function charts(f,width,height,across,along){
  const {h,colour}=draw(f,width,height,0,height)
  return finish(h,colour,width,height,across,along)
}
function draw(f,width,height,from,to){
  const rgb=[0,0,0],h=new Float32Array(width*(to-from)),colour=new Uint8Array(4*h.length)
  for(let y=from,i=0;y<to;y++)for(let x=0;x<width;x++,i++){
    h[i]=f((x+.5)/width,(y+.5)/height,rgb)
    for(let k=0;k<3;k++)colour[4*i+k]=Math.round(255*Math.sqrt(clamp(rgb[k]*.5)))
  }
  return {h,colour}
}
function finish(h,colour,width,height,across,along){
  const surface=new Uint8Array(width*height*4)
  let low=Infinity,high=-Infinity
  for(const v of h){low=Math.min(low,v);high=Math.max(high,v)}
  // The difference to a blurred height gives the cavity.
  const wide=blur(h,width,height,Math.round(width*.02))
  for(let y=0,i=0;y<height;y++)for(let x=0;x<width;x++,i++){
    const row=y*width,l=h[row+(x+width-1)%width],r=h[row+(x+1)%width]
    const d=h[((y+height-1)%height)*width+x],t=h[((y+1)%height)*width+x]
    const gx=(l-r)*width*.5/across,gy=(d-t)*height*.5/along,s=1/Math.hypot(gx,gy,1),sunk=wide[i]-h[i]
    surface[4*i]=Math.round(127.5+127.5*gx*s);surface[4*i+1]=Math.round(127.5+127.5*gy*s)
    surface[4*i+2]=Math.round(255/(1+(Math.max(0,sunk)/(.010*across))**1.4))
    surface[4*i+3]=Math.round(255*(.8+.2*clamp(sunk*60/across+.5)))
    colour[4*i+3]=Math.round(255*(h[i]-low)/(high-low))
  }
  return {width,height,colour,surface,relief:(high-low)/across}
}
function blur(a,w,H,r){
  const k=1/(2*r+1)
  for(let pass=0;pass<2;pass++){
    const b=new Float32Array(a.length),c=new Float32Array(a.length)
    for(let y=0;y<H;y++){let s=0;for(let i=-r;i<=r;i++)s+=a[y*w+(i+w)%w];for(let x=0;x<w;x++){b[y*w+x]=s*k;s+=a[y*w+(x+r+1)%w]-a[y*w+(x-r+w)%w]}}
    for(let x=0;x<w;x++){let s=0;for(let i=-r;i<=r;i++)s+=b[(i+H)%H*w+x];for(let y=0;y<H;y++){c[y*w+x]=s*k;s+=b[(y+r+1)%H*w+x]-b[(y-r+H)%H*w+x]}}
    a=c
  }
  return a
}
