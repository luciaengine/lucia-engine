import {cellSeed} from './seed.js'

// Tileable tissue detail for a close inspection. The normal habitat
// shaders have no surface texture dependency. Generate only on demand.
export function reefPixels(){
  const width=128,height=128,data=new Uint8Array(width*height*4)
  const hash=(x,y,s)=>(cellSeed(s,x,y)>>>0)/4294967296
  // Neighbouring pixels sample the same 3 by 3 patch. Generate the
  // pore offsets and scales once per cell, wrapping at the tile edges.
  const n=15,pores=new Float64Array(n*n*3)
  for(let j=0,k=0;j<n;j++)for(let i=0;i<n;i++){
    pores[k++]=.76*hash(i,j,33)
    pores[k++]=.76*hash(i,j,12)
    pores[k++]=.64+.98*hash(i,j,34)
  }
  const soft=t=>t*t*(3-2*t)
  function noise(n){
    // Float32 rounding here changes the mottling byte at (98,56).
    const grid=new Float64Array(n*n)
    for(let j=0;j<n;j++)for(let i=0;i<n;i++)grid[j*n+i]=hash(i,j,41)
    return (x,y)=>{
      const u=x*n,v=y*n,i=Math.floor(u),j=Math.floor(v)
      const a=soft(u-i),b=soft(v-j)
      const next=(i+1)%n,row=j*n,below=((j+1)%n)*n
      return (1-b)*((1-a)*grid[row+i]+a*grid[row+next])+
        b*((1-a)*grid[below+i]+a*grid[below+next])
    }
  }
  const fleck=noise(31),cloud=noise(6),grain=noise(60),mottle=noise(11)
  for(let y=0,k=0;y<height;y++)for(let x=0;x<width;x++,k+=4){
    const u=(x+.5)/width,v=(y+.5)/height
    const a=u*n,b=v*n,c=Math.floor(a),r=Math.floor(b)
    let d=2
    for(let i=c-1;i<=c+1;i++)for(let j=r-1;j<=r+1;j++){
      const t=3*(((j+n)%n)*n+(i+n)%n)
      const dx=a-i-.12-pores[t],dy=b-j-.12-pores[t+1]
      const scale=pores[t+2]
      d=Math.min(d,(dx*dx+dy*dy)/scale)
    }
    const pore=Math.exp(-d*43),rim=Math.exp(-((d-.05)**2)*590)
    data[k]=Math.round(255*pore)
    data[k+1]=Math.round(255*rim)
    data[k+2]=Math.round(255*(.56*fleck(u,v)+.27*grain(u,v)+.17*hash(x,y,4)))
    data[k+3]=Math.round(255*(.69*cloud(u,v)+.31*mottle(u,v)))
  }
  return {data,width,height}
}
