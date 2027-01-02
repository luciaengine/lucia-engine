// Half width of a blade along its length, as a smooth curve through the
// outline of its species: rounded lobes, no corners.
export function outlineAt(outline,t){
  const last=outline.length-1,x=Math.max(0,Math.min(1,t))*last,i=Math.min(last-1,Math.floor(x)),u=x-i,p=k=>outline[Math.max(0,Math.min(last,k))]
  const [a,b,c,d]=[p(i-1),p(i),p(i+1),p(i+2)]
  return Math.max(0,Math.min(1,b+.5*u*(c-a+u*(2*a-5*b+4*c-d+u*(3*(b-c)+d-a)))))
}
// Lobes point towards the tip, by this share of the length at full width.
export const slant=t=>.36*t*(1-t)
// The lime midrib starts inside the outline. Below the widest part
// one basal lobe reaches almost twice as far back as the other.
export const sinus=.16,shortEar=.08
export const limeY=(t,side)=>side>0?t+shortEar*(1-t)**3:t
export const limeNotch=a=>sinus*Math.max(0,1-a/.42)**2
// One blade: x across in half widths, y along, z lifted by the fold.
export function bladeShape(outline,fine=1,cordate=false){
  const p=[],index=[],rows=fine*(outline.length-1)
  for(let i=0;i<=rows;i++){
    const t=i/rows,w=outlineAt(outline,t),y=t+slant(t)*w
    if(cordate){
      p.push(-w,t-sinus,w, 0,t*(1-sinus),0, w,limeY(t,1)-sinus,w)
    }else p.push(-w,y,w, 0,t,0, w,y,w)
    if(i){const a=3*i;index.push(a-3,a-2,a, a-2,a+1,a, a-2,a-1,a+1, a-1,a+2,a+1)}
  }
  // Fill the inside arcs, from each ear back to the petiole.
  if(cordate)for(const side of [-1,1]){
    let prev=side<0?0:2
    for(let j=1;j<6;j++){
      const a=.42*(1-j/6),i=p.length/3
      p.push(side*a,limeNotch(a)*(side>0?.5:1)+(side>0?shortEar:0)-sinus,a)
      index.push(1,prev,i);prev=i
    }
  }
  return {p,index}
}
// Envelopes of the cutout for both levels, sampled across both sides,
// seeds and the whole near fade. Half widths at eighths for the curved
// surface, then base, shoulder height, shoulder width and tip for the flat.
// Mixed stands share the same mesh so the bounds must fit every species.
const envelopes={
  oak:     [[.24,.54,.75,.95,.97,1.06,1.10,1.04,.72],[.38,.64,1.25,.66]],
  beech:   [[.39,.82,1,1.09,1.12,1.12,.93,.61,.10],[.74,.62,1.33,.23]],
  hornbeam:[[.34,.89,1.07,1.11,1.11,1.04,.71,.29,.08],[.89,.56,1.21,.08]],
  lime:    [[.77,1.01,1.11,1.12,1.09,1.02,.87,.68,.12],[1.04,.64,1.12,.39]]
}
export function hullShape(kinds,rows){
  const p=[],index=[]
  if(rows){
    const bounds=kinds.map(k=>envelopes[k][0])
    for(let i=0;i<=rows;i++){
      const t=i/rows,j=Math.min(7,Math.floor(t*8)),u=t*8-j
      const w=Math.max(...bounds.map(a=>a[j]+(a[j+1]-a[j])*u))
      p.push(-w,t,w, 0,t,0, w,t,w)
      if(i){const a=3*i;index.push(a-3,a-2,a, a-2,a+1,a, a-2,a-1,a+1, a-1,a+2,a+1)}
    }
  }else{
    const [a,m,c,b]=kinds.length===1?envelopes[kinds[0]][1]:[1.07,.72,1.12,.67]
    p.push(-a,0,a,a,0,a,-c,m,.5,c,m,.5,-b,1,b,b,1,b);index.push(0,1,2,1,3,2,2,3,4,3,5,4)
  }
  return {p,index}
}
export const twigShape={p:[-1,0,0, 1,0,0, -.7,1,0, .7,1,0],index:[0,1,2,1,3,2]}
