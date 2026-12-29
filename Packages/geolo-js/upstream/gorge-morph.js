// Interpolate between nested wall samples in the generating domain, where
// even a deep overhang has a single address. Everything off the grid (the
// fresh interior, the seated stone and the chock) keeps its exact position.
const stride=128
const lod={near:2,mid:1,far:0}
const fields={positions:3,rockPositions:3,normals:3,colors:3,masks:4,visibility:1,exposure:1}

function addresses(range,visit) {
  const {columns,levels,rows,lip}=range.grid
  let k=range.vertex
  for(let i=0;i<columns.length;i++){
    const u=columns[i]*stride
    if(i===0||i===columns.length-1){
      for(let j=0;j<=rows;j++)visit(u+j,k++)
    }else{
      for(const j of levels)visit(u+j,k++)
    }
    for(let j=0;j<3;j++)visit(u+rows+j+1,range.vertex+lip[i*3+j])
  }
}

// Ledge anchors belong to the common station lattice. Their vertex index
// changes at a tier switch, but the key and the position do not. Ignore the
// hidden outer rail, buried row, duplicate station and newly exposed scars.
export function gorgeAnchors(section) {
  const {rock,id}=section
  const {positions:p,normals:n,masks:m,exposure}=rock
  const sites=[]
  for(const range of rock.ranges.slice(0,2)){
    const {rows}=range.grid
    addresses(range,(key,k)=>{
      const u=key>>7,v=key%stride
      if(u===48||u%4||!v||v===rows+3||v<=rows&&v%4||!exposure[k])return
      const j=3*k,i=4*k
      sites.push({key:id+'/'+range.id+'/'+u+'/'+v,side:range.id,vertex:k,
        x:p[j],y:p[j+1],z:p[j+2],normal:[n[j],n[j+1],n[j+2]],
        soil:m[i]/255,wet:m[i+1]/255,fracture:m[i+2]/255,cover:m[i+3]/255})
    })
  }
  return sites
}

export function gorgeMorph(fine,coarse) {
  if(!fine||!coarse||fine.id!==coarse.id||fine.rock.material!==coarse.rock.material||
     !(lod[fine.lod]>lod[coarse.lod])||fine.fracture?.side!==coarse.fracture?.side)
    throw RangeError('Expected finer and coarser versions of the same gorge section')
  const target=fine.rock,base=coarse.rock,out={...target}
  const attrs=[]
  for(const [name,size] of Object.entries(fields)){
    if(name==='rockPositions'&&target.positions===target.rockPositions){out[name]=out.positions;continue}
    const data=out[name]=target[name].slice()
    attrs.push({data,src:base[name],size,bytes:data instanceof Uint8Array})
  }
  for(const side of [0,1]){
    const from=base.ranges[side],to=target.ranges[side]
    const uv=new Int32Array(from.vertices).fill(-1)
    const points=new Int32Array(stride*49).fill(-1)
    addresses(from,(key,id)=>{uv[id-from.vertex]=key})
    addresses(to,(key,id)=>{points[key]=id})
    const end=from.start+from.visible
    for(let k=from.start;k<end;k+=3){
      const a=base.indices[k],b=base.indices[k+1],c=base.indices[k+2]
      const ka=uv[a-from.vertex],kb=uv[b-from.vertex],kc=uv[c-from.vertex]
      if(ka<0||kb<0||kc<0)continue
      const x=ka>>7,y=ka%stride,u=kb>>7,v=kb%stride,s=kc>>7,t=kc%stride
      const det=(u-x)*(t-y)-(v-y)*(s-x)
      if(!det)continue
      const right=Math.max(x,u,s),top=Math.max(y,v,t)
      for(let i=Math.min(x,u,s);i<=right;i++)for(let j=Math.min(y,v,t);j<=top;j++){
        const key=i*stride+j,l=points[key]
        if(l<0)continue
        const du=((i-x)*(t-y)-(j-y)*(s-x))/det,dv=((u-x)*(j-y)-(v-y)*(i-x))/det
        if(du<0||dv<0||du+dv>1)continue
        points[key]=-1
        for(const {data,src,size,bytes} of attrs)for(let f=0;f<size;f++){
          const value=src[size*a+f]*(1-du-dv)+src[size*b+f]*du+src[size*c+f]*dv
          data[size*l+f]=bytes?Math.round(value):value
        }
      }
    }
  }
  return out
}
