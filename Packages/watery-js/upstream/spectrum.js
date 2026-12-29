import {tileLengths,windField} from './wind-spectrum.js';

// The two base periods realign after 44.8 seconds. Heights are encoded
// separately so millimetre ripples retain precision in a byte texture.
export const waveEncoding=Object.freeze({slope:346,height:700,light:52});
export const waterBands=Object.freeze(tileLengths.slice(0,2).map((length,band)=>Object.freeze({
 band,n:128,length,period:band?5.6:6.4,frames:96,focus:band?0.76:2.8,
 heightScale:band?5600:waveEncoding.height,
})));
export const [waves,ripples]=waterBands;
// An independent short-wave train fills the remaining 64 texture layers.
export const detailBand=Object.freeze({...ripples,detail:true,length:tileLengths[2],period:2.4,frames:64,focus:.16,heightScale:8000});
export const detailedBands=Object.freeze([...waterBands,detailBand]);
const tau=2*Math.PI;

function validateSpectrum(field,spec){
 if(!(field instanceof Float32Array)||field.length!==4*spec.n*spec.n)
   throw new RangeError('Invalid spectrum shape');
 const maxCycles=0x7fffffff/Math.max(1,spec.frames-1);
 for(let k=0;k<field.length;k+=4)
   if(!Number.isFinite(field[k])||!Number.isFinite(field[k+1])||!Number.isInteger(field[k+2])||
      Math.abs(field[k+2])>maxCycles)
     throw new RangeError('Expected finite amplitudes and 32-bit integer cycle indices');
}

// The seed channel is independent of the destination layer. In particular
// a short-wave band can be baked on its own or before the long-wave band.
export function waveLayout(bands=waterBands,extraLayers=0,fields){
 if(!Array.isArray(bands)||!bands.length)throw new RangeError('Expected at least one wave band');
 const n=bands[0]?.n;
 if(!Number.isInteger(n)||n<8||n>256||(n&(n-1)))throw new RangeError('Wave width must be a power of two from 8 to 256');
 if(!Number.isSafeInteger(extraLayers)||extraLayers<0)throw new RangeError('Invalid extra layer count');
 if(fields!==undefined&&(!Array.isArray(fields)||fields.length!==bands.length))throw new RangeError('Expected one spectrum per band');
 const starts=[],layerBytes=4*n*n;
 let frames=0;
 for(const [i,s]of bands.entries()){
   if(s?.n!==n||!Number.isSafeInteger(s.frames)||s.frames<1||!Number.isFinite(s.length)||s.length<=0||
     (s.period!==undefined&&(!Number.isFinite(s.period)||s.period<=0))||
     !Number.isFinite(s.focus)||s.focus<0||!Number.isFinite(s.heightScale??waveEncoding.height)||(s.heightScale??1)<=0)
     throw new RangeError('Invalid wave band '+i);
   if(fields)validateSpectrum(fields[i],s);
   starts.push(frames);
   frames+=s.frames;
 }
 const layers=frames+extraLayers,bytes=layers*layerBytes;
 if(bytes>0xffffffff)throw new RangeError('Wave atlas exceeds 32-bit byte offsets');
 return {n,starts,frames,layers,layerBytes,bytes};
}

function spectrum(spec,seed,reverseWind,seeds){
 const {period,band=0}=spec;
 if(!Number.isFinite(period)||period<=0||(band!==0&&band!==1))
   throw new RangeError('Invalid wave period or seed channel');
 if(seeds!=null && seeds.length!==4*spec.n*spec.n)throw new RangeError('Invalid wave seed shape');
 const field=windField(spec,seed,reverseWind,seeds);
 validateSpectrum(field,spec);
 return field;
}

export function makeSpectrum(spec=waves,seeds){
 waveLayout([spec]);
 return spectrum(spec,0,false,seeds);
}

export function prepareSpectra(bands=waterBands,{seed=0,reverseWind=false}={}){
 waveLayout(bands);
 if(!Number.isInteger(seed)||seed<0||seed>0xffffffff)throw new RangeError('Expected an unsigned 32-bit wave seed');
 return bands.map(spec=>spectrum(spec,seed,reverseWind));
}

export function bakeWaveAtlasCPU(fields,extraLayers=0,bands=waterBands,options={}){
 options.signal?.throwIfAborted();
 const layout=waveLayout(bands,extraLayers,fields);
 fields??=prepareSpectra(bands,options);
 const packed=new Uint8ClampedArray(layout.bytes);
 for(const [i,spec]of bands.entries())
   bakeBand(fields[i],spec,packed,layout.starts[i],options);
 return new Uint8Array(packed.buffer);
}

function butterfly(n){
 const offset=new Uint32Array(n),re=new Float64Array(n),im=new Float64Array(n);
 for(let i=0;i<n;i++){
   let x=i;
   for(let j=1;j<n;j*=2){offset[i]=offset[i]*2+(x&1);x>>=1}
   re[i]=Math.cos(tau*i/n);im[i]=Math.sin(tau*i/n);
 }
 return function line(a,b,index,stride){
   for(let i=0;i<n;i++)if(i<offset[i]){
     const p=index+i*stride,q=index+offset[i]*stride;
     let f=a[p];a[p]=a[q];a[q]=f;f=b[p];b[p]=b[q];b[q]=f;
   }
   for(let len=2;len<=n;len*=2){
     const half=len/2;
     for(let k=0;k<n;k+=len)for(let j=0;j<half;j++){
       const p=index+(k+j)*stride,q=p+half*stride,t=j*n/len;
       const u=a[q]*re[t]-b[q]*im[t],v=b[q]*re[t]+a[q]*im[t];
       a[q]=a[p]-u;b[q]=b[p]-v;a[p]+=u;b[p]+=v;
     }
   }
 };
}

// Refract four sub-cell rays into the bed and deposit each by its bilinear
// weights. The accumulated energy is one on average for a level wave field.
// This CPU path also supplies the numerical reference for the WGSL shader.
export function bakeWaterCPU(spectrum,spec=waves){
 return bakeWaveAtlasCPU(spectrum===undefined?undefined:[spectrum],0,[spec]);
}

function bakeBand(spectrum,spec,packed,first,{signal,onProgress}){
 const {n,length,frames,focus}=spec,cells=n*n,mask=n-1;
 const a=new Float64Array(cells),b=new Float64Array(cells),gx=new Float64Array(cells),gz=new Float64Array(cells);
 const light=new Float64Array(cells);
 const line=butterfly(n);
 const scale=.5*n/length,refract=(1-1/1.333)*focus*n/length;
 for(let frame=0;frame<frames;frame++){
   for(let i=0;i<cells;i++){
     const angle=-tau*spectrum[i*4+2]*frame/frames,c=Math.cos(angle),s=Math.sin(angle);
     a[i]=spectrum[i*4]*c-spectrum[i*4+1]*s;
     b[i]=spectrum[i*4+1]*c+spectrum[i*4]*s;
   }
   for(let y=0;y<n;y++)line(a,b,y*n,1);
   for(let x=0;x<n;x++)line(a,b,x,n);
   for(let y=0,i=0;y<n;y++)for(let x=0;x<n;x++,i++){
     gx[i]=(a[y*n+((x+1)&mask)]-a[y*n+((x-1)&mask)])*scale;
     gz[i]=(a[x+((y+1)&mask)*n]-a[x+((y-1)&mask)*n])*scale;
   }
   light.fill(0);
   for(let y=0,i=0;y<n;y++)for(let x=0;x<n;x++,i++){
     for(let dy=-1;dy<=1;dy+=2)for(let dx=-1;dx<=1;dx+=2){
       const left=(x+dx)&mask,up=((y+dy)&mask)*n;
       const j=y*n+left,k=up+x,l=up+left;
       const u=x+dx*.25+refract*(9*gx[i]+3*gx[j]+3*gx[k]+gx[l])/16;
       const v=y+dy*.25+refract*(9*gz[i]+3*gz[j]+3*gz[k]+gz[l])/16;
       const ix=Math.floor(u),iy=Math.floor(v),m=u-ix,t=v-iy;
       const x0=ix&mask,x1=(ix+1)&mask,y0=(iy&mask)*n,y1=((iy+1)&mask)*n;
       light[x0+y0]+=(1-m)*(1-t)*.25;light[x1+y0]+=m*(1-t)*.25;
       light[x0+y1]+=(1-m)*t*.25;light[x1+y1]+=m*t*.25;
     }
   }
   for(let i=0;i<cells;i++){
     const q=((first+frame)*cells+i)*4;
     packed[q]=128+gx[i]*waveEncoding.slope;packed[q+1]=128+gz[i]*waveEncoding.slope;
     packed[q+2]=128+a[i]*(spec.heightScale??waveEncoding.height);packed[q+3]=light[i]*waveEncoding.light;
   }
   onProgress?.(first+frame+1);
   signal?.throwIfAborted();
 }
}
