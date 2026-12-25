// World units are metres. Two substeps keep the nine-point wave stencil stable
// at 60 Hz. The GPU and CPU receive the same impulses in the same order.
const stride=481;
const cells=stride*stride;
const half=(stride-1)/2;
const spacing=.01875;
const stepSeconds=1/120;
const waveSpeed=1.48;
const k=(waveSpeed*stepSeconds/spacing)**2;
const bound=(x,lo,hi)=>Math.max(lo,Math.min(hi,x));
const fade=t=>{t=bound(t,0,1);return t*t*(3-2*t)};
const bell=x=>Math.exp(-x*x);
// Soften high crests for drawing and contact without damping the simulation.
const limitedHeight=h=>h/(1+Math.abs(h)*2.8);

// Direction (x,z), angular frequency and amplitude for the undisturbed
// surface. The vertex shader uses this same list for positions and slopes.
export const swells=[
  [3.6,4.7,-3.05,.0074],
  [8.2,-3.9,-4.08,.0041],
  [-6.2,15.3,5.74,.00162]
];

export class Surface {
  #ranges=new Uint32Array(2*stride);
  time=0;
  segments=stride-1;
  span=this.segments*spacing;
  stepSize=spacing;
  now=new Float32Array(cells);
  last=new Float32Array(cells);
  height=new Float32Array(cells);
  foam=new Float32Array(cells);
  retention=new Float32Array(cells);
  impacts=[];
  constructor(ground,createGrid){
    for(let j=0;j<stride;j++)for(let i=0;i<stride;i++){
      const x=(i-half)*spacing,z=(j-half)*spacing;
      const edge=Math.min(i,j,this.segments-i,this.segments-j);
      const depth=-ground(x,z);
      this.retention[j*stride+i]=.9925*fade(edge/15)*(.52+.48*fade((depth+.03)/.16));
    }
    this.#contactRows(!!createGrid);
    if(createGrid){
      this.kicks=new Float32Array(cells);
      this.grid=createGrid(this,k);
      this.field=this.grid.field;
      // The shader needs just the crest offset. Contacts sample the combined height.
      this.lip=new Float32Array(cells);
    }
    // Only the CPU mesh and explicit GPU readback need four channels per cell.
    if(!this.grid||this.grid.direct)this.shape=new Float32Array(4*cells);
  }
  // Each row has one interval for the CPU's collision calculation. Include
  // the damped shoreline on all four sides to absorb waves before the edge.
  #contactRows(gpu){
    const n=this.segments,guard=24;
    for(let z=1;z<n;z++){
      this.#ranges[2*z]=gpu?n:1;
      this.#ranges[2*z+1]=n;
    }
    if(!gpu)return;
    for(let z=1;z<n;z++){
      const row=z*stride;
      let x=1,end=n;
      while(x<end&&this.retention[row+x]<.6)x++;
      while(end>x&&this.retention[row+end-1]<.6)end--;
      if(x===end)continue;
      for(let j=Math.max(1,z-guard);j<=Math.min(n-1,z+guard);j++){
        const q=2*j;
        const empty=this.#ranges[q]===n;
        this.#ranges[q]=Math.max(1,Math.min(this.#ranges[q],x-guard));
        this.#ranges[q+1]=Math.min(n,Math.max(empty?0:this.#ranges[q+1],end+guard));
      }
    }
  }
  // Apply a short impulse on the grid. A negative speed opens a depression.
  push(x,z,r,speed,air=0){
    const cx=x/spacing+half,cz=z/spacing+half,width=Math.max(1.75,r/spacing);
    const minX=Math.max(1,Math.ceil(cx-width)), maxX=Math.min(this.segments-1,cx+width);
    const minZ=Math.max(1,Math.ceil(cz-width)), maxZ=Math.min(this.segments-1,cz+width);
    if(this.grid)this.grid.force(minX,minZ,Math.floor(maxX)+1,Math.floor(maxZ)+1,air);
    for(let j=minZ;j<=maxZ;j++)for(let i=minX;i<=maxX;i++){
      const u=1-((i-cx)**2+(j-cz)**2)/(width*width);
      if(u<=0)continue;
      const q=j*stride+i;
      const kick=u*u*stepSeconds*speed;
      this.last[q]-=kick;
      if(this.grid)this.kicks[q]-=kick;
      this.foam[q]=Math.min(1,this.foam[q]+u*air);
    }
  }
  impact(x,z,power,radius,phase){
    const p=bound(power,.16,1.25);
    const entry=radius>0;
    const a={x,z,p,phase,entry,age:0,radius:entry?.164:.059*p,
      speed:entry?1.18:1.07,period:entry?.287:.24*Math.sqrt(p)};
    if(this.impacts.length===10)this.impacts.shift().expired=true;
    this.impacts.push(a);
    this.push(x,z,entry?.311:.196*p,entry?-1.6:-1.95*p,.32);
    // Transmit the displaced volume into a longer, outward travelling swell.
    const count=entry?23:14;
    for(let i=0;i<count;i++){
      const theta=i*6.283185/count,dir=theta+phase;
      const d=(entry?.245:.127*p)+.013*Math.sin(5*dir);
      this.push(x+Math.cos(theta)*d,z+Math.sin(theta)*d,entry?.109:.083*p,
        (entry?.59:.775*p)*(1+.21*Math.cos(3*dir)+.19*Math.sin(7*dir)),.13);
    }
    return a;
  }
  // Pressure on the leading half of the ball, rarefaction on the trailing half.
  moveBody(x,z,r,vx,vz,vy,entering){
    if(r<.015)return;
    const v=Math.hypot(vx,vz),heading=Math.atan2(vz,vx);
    const pressure=entering?0:bound(-vy*.045,-.075,.075);
    if(v<.005&&Math.abs(pressure)<.001)return;
    for(let i=0;i<20;i++){
      const theta=i*Math.PI/10;
      const c=Math.cos(theta),dx=Math.cos(heading+theta),dz=Math.sin(heading+theta);
      const w=Math.min(v,2.52);
      const force=pressure+(.154-.044*Math.min(1,w/1.5))*w*c;
      this.push(x+r*dx,z+r*dz,.091,force,.031*Math.max(0,w-.56)*Math.abs(c));
    }
  }
  advance(){
    const {now,last,retention}=this;
    // Match the GPU's nine-point Laplacian. The four side neighbours
    // carry four times the weight of the corners to keep ripples round.
    for(let z=1;z<stride-1;z++){
      const row=z*stride;
      const end=row+this.#ranges[2*z+1];
      for(let i=row+this.#ranges[2*z];i<end;i++){
        const h=now[i];
        const sides=now[i-1]+now[i+1]+now[i-stride]+now[i+stride];
        const corners=now[i-stride-1]+now[i-stride+1]+now[i+stride-1]+now[i+stride+1];
        const laplace=(4*sides+corners-20*h)/6;
        const velocity=h-last[i];
        last[i]=h+retention[i]*(velocity+k*laplace);
      }
    }
    this.now=last;this.last=now;
  }
  // The steep near-field lip needs to break before linear ripples take over.
  // Displace the same vertices as the waves, including the floor of the cavity.
  breakCrest(a){
    const {x,z,entry,p,age:t,period,phase}=a;
    const life=t/period;
    const rise=Math.sin(Math.PI*Math.pow(life,.73))**1.48;
    const r0=a.radius+a.speed*t;
    const ext=r0+.216;
    const size=entry?.079:.065;
    const cx=x/spacing+half,cz=z/spacing+half;
    const ix=Math.max(1,Math.floor(cx-ext/spacing)),ex=Math.min(this.segments-1,cx+ext/spacing);
    const iz=Math.max(1,Math.floor(cz-ext/spacing)),ez=Math.min(this.segments-1,cz+ext/spacing);
    if(this.grid)this.grid.lip(ix,iz,Math.floor(ex)+1,Math.floor(ez)+1);
    for(let j=iz;j<=ez;j++)for(let i=ix;i<=ex;i++){
      const dx=(i-cx)*spacing,dz=(j-cz)*spacing;
      const r=Math.hypot(dx,dz);
      if(r>ext)continue;
      const theta=Math.atan2(dz,dx),q=j*stride+i;
      const b=theta+phase+.067*Math.sin(6*theta+phase+life*3.4);
      const low=.39*Math.cos(3*b)+.24*Math.sin(5*theta+phase);
      const high=.23*Math.cos(9*b+.35+life*2)+.16*Math.sin(14*b+1.21-life*2.3)+.13*Math.cos(23*b-.68+life*3);
      const shift=(low*.028+high*.039)*Math.min(1,t*19);
      const d=r-r0-shift;
      const width=(d>0?.074:.045)*(.81+life*.42);
      const rim=bell(d/width);
      const crest=Math.max(.06,.79+low+.88*high);
      const trough=bell(r/(a.radius+.45*t));
      const returnJet=entry?0:.093*bell((t-.167)/.046)*bell(r/.058);
      const offset=rise*(size*p*rim*crest-.039*trough*p)+returnJet;
      if(this.grid)this.lip[q]=this.#at(q)+offset;
      this.height[q]+=offset;
      const turbulent=rim*rise*(.66+high*.77+.18*Math.cos(36*theta+t*8));
      this.foam[q]=Math.max(this.foam[q],Math.min(.86,turbulent));
    }
  }
  step(dt){
    this.time+=dt;
    if(this.grid){
      this.grid.advance();
      this.kicks.fill(0);
    }
    if(!this.grid?.direct){this.advance();this.advance()}
    const {foam,height,now}=this;
    for(let i=0;i<cells;i++)foam[i]*=.934;
    if(this.grid)height.fill(0);
    else for(let i=0;i<cells;i++)height[i]=limitedHeight(now[i]);
    let alive=0;
    for(const a of this.impacts){
      a.age+=dt;
      // The cavity collapses, then retreats. Pair the impulses to send out
      // a wave with a trough behind it and avoid adding net momentum.
      const u=a.age/a.period;
      if(!a.rebounded&&u>=.49){
        a.rebounded=true;
        this.push(a.x,a.z,a.entry?.21:.146*a.p,a.entry?1.62:1.95*a.p,.24);
      }
      if(u>=1){
        this.push(a.x,a.z,a.entry?.21:.146*a.p,a.entry?-1.62:-1.95*a.p,.075);
        continue;
      }
      this.breakCrest(a);
      this.impacts[alive++]=a;
    }
    this.impacts.length=alive;
  }
  #at(i){
    if(!this.grid)return this.height[i];
    if(this.height[i]!==0)return this.lip[i];
    return Math.fround(limitedHeight(this.grid.direct?this.shape[4*i]:this.now[i]));
  }
  pack(){
    if(this.grid){this.grid.pack();return}
    const {height,shape,foam}=this;
    const diameter=2*spacing;
    for(let z=1;z<stride-1;z++){
      const row=z*stride;
      for(let i=row+1;i<row+stride-1;i++){
        shape[4*i]=height[i];
        shape[4*i+1]=(height[i+1]-height[i-1])/diameter;
        shape[4*i+2]=(height[i+stride]-height[i-stride])/diameter;
        shape[4*i+3]=foam[i];
      }
    }
  }
  sample(x,z){
    const u=bound(x/spacing+half,0,this.segments-.001),v=bound(z/spacing+half,0,this.segments-.001);
    const i=Math.floor(u),j=Math.floor(v),q=j*stride+i;
    const dx=u-i,dz=v-j;
    let wind=0;
    for(const a of swells)wind+=a[3]*Math.sin(x*a[0]+z*a[1]+this.time*a[2]);
    return wind+(1-dz)*((1-dx)*this.#at(q)+dx*this.#at(q+1))+dz*((1-dx)*this.#at(q+stride)+dx*this.#at(q+stride+1));
  }
}
