// Leaf area and sky light of one crown on a lattice of 48 cells a side. The
// shaders walk through the first towards the sun and read the second as
// ambient visibility, at every distance and for any direction of light.
export const cells=48

export function lightVolume(packets,count,area,height,{clumping=.7,above=.5,beside=.5}={}){
  const box=[Infinity,Infinity,Infinity,-Infinity,-Infinity,-Infinity]
  for(let i=0;i<count;i++)for(let k=0;k<3;k++){
    const v=packets[12*i+k]
    box[k]=Math.min(box[k],v);box[k+3]=Math.max(box[k+3],v)
  }
  const size=Math.max(box[3]-box[0],box[4]-box[1],box[5]-box[2])+.14*height
  const low=[0,1,2].map(k=>(box[k]+box[k+3]-size)/2),cell=size/cells,plane=cells*cells,total=plane*cells
  const density=new Float32Array(total),sky=new Float32Array(total),path=new Float32Array(total)
  for(let i=0;i<count;i++){
    const s=packets[12*i+3],[a,b,c,w]=packets.subarray(12*i+4,12*i+8)
    // Local Y of the shoot: the middle of its leaves.
    const y=[2*(a*b-c*w),1-2*(a*a+c*c),2*(b*c+a*w)]
    for(const t of [.15,.45]){
      const g=[0,1,2].map(k=>(packets[12*i+k]+y[k]*t*s-low[k])/cell-.5),f=g.map(Math.floor)
      for(let j=0;j<8;j++){
        let weight=.5*area*s*s,at=0
        for(let k=0;k<3;k++){
          const o=j>>k&1,p=Math.max(0,Math.min(cells-1,f[k]+o))
          weight*=o?g[k]-f[k]:1-g[k]+f[k]
          at+=p*(k===0?1:k===1?cells:plane)
        }
        density[at]+=weight
      }
    }
  }
  // Leaf area per cell face. Flat leaves stop more light from above than
  // from the side, so the projection factor waits for the direction.
  const depth=clumping/(cell*cell)
  let sum=0,peak=0
  for(let i=0;i<total;i++){density[i]*=depth;peak=Math.max(peak,density[i])}
  for(let dz=-1;dz<=1;dz++)for(let dy=-1;dy<=1;dy++)for(let dx=-1;dx<=1;dx++){
    if(!dx&&!dy&&!dz)continue
    const length=Math.hypot(dx,dy,dz),offset=dx+dy*cells+dz*plane
    const weight=(dy>0?1:dy===0?.5:.16)/length,facing=(beside+(above-beside)*(dy/length)**2)*length
    sum+=weight
    for(let j=0;j<total;j++){
      const i=offset>0?total-1-j:j,x=i%cells,y=Math.floor(i/cells)%cells,z=Math.floor(i/plane)
      const out=x+dx<0||x+dx>=cells||y+dy<0||y+dy>=cells||z+dz<0||z+dz>=cells
      const before=out?0:path[i+offset]
      path[i]=before+density[i]*facing
      sky[i]+=weight*Math.exp(-before-.4*density[i]*facing)
    }
  }
  const data=new Uint8Array(total*2)
  for(let i=0;i<total;i++){
    data[2*i]=Math.round(255*density[i]/peak)
    data[2*i+1]=Math.round(255*sky[i]/sum)
  }
  return {data,low,size,peak:peak/cell}
}
