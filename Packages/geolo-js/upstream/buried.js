import {heightAt} from './contact.js'

const GRID_EPS=1e-10
const GAP_EPS=1e-7

function validTerrain(grid) {
  if(!grid||!Array.isArray(grid.origin)||grid.origin.length!==2||!grid.origin.every(Number.isFinite)||
    !Array.isArray(grid.step)||grid.step.length!==2||!grid.step.every(v=>Number.isFinite(v)&&v>0)||
    !Array.isArray(grid.rows)||grid.rows.length<2) return false
  const width=grid.rows[0]?.length
  if(!(width>=2))return false
  for(const row of grid.rows) {
    if(row?.length!==width)return false
    for(let i=0;i<width;i++)if(!Number.isFinite(row[i]))return false
  }
  return true
}

function cellHeightBounds(grid) {
  const {rows}=grid,columns=rows[0].length,nx=columns-1,nz=rows.length-1
  const min=new Float64Array(nx*nz),max=new Float64Array(nx*nz)
  for(let j=0;j<nz;j++)for(let i=0;i<nx;i++) {
    const a=rows[j][i],b=rows[j][i+1],c=rows[j+1][i],d=rows[j+1][i+1],k=j*nx+i
    min[k]=Math.min(a,b,c,d);max[k]=Math.max(a,b,c,d)
  }
  const [originX,originZ]=grid.origin,[dx,dz]=grid.step
  return {
    min,max,nx,nz,originX,originZ,dx,dz,
    xmax:originX+nx*dx,zmax:originZ+nz*dz,
    areaEps:1e-12*Math.max(1,dx*dx,dz*dz,dx*dz)
  }
}

function clipToHostTriangle(src,count,ax,az,bx,bz,cx,cz,areaEps,bufA,bufB) {
  bufA.set(src.subarray(0,count*2))
  let input=bufA,output=bufB,n=count
  const orientation=(bx-ax)*(cz-az)-(bz-az)*(cx-ax),sign=orientation>=0?1:-1
  for(let edge=0;edge<3;edge++) {
    let hx,hz,hqx,hqz
    if(edge===0){hx=ax;hz=az;hqx=bx;hqz=bz}
    else if(edge===1){hx=bx;hz=bz;hqx=cx;hqz=cz}
    else {hx=cx;hz=cz;hqx=ax;hqz=az}
    const ex=hqx-hx,ez=hqz-hz
    let m=0
    for(let i=0;i<n;i++) {
      const j=(i+1)%n,px=input[2*i],pz=input[2*i+1],qx=input[2*j],qz=input[2*j+1]
      const dp=sign*(ex*(pz-hz)-ez*(px-hx))
      const dq=sign*(ex*(qz-hz)-ez*(qx-hx))
      const pin=dp>=-areaEps,qin=dq>=-areaEps
      if(pin!==qin) {
        const den=dp-dq
        if(Math.abs(den)>1e-30) {
          const t=dp/den
          output[2*m]=px+(qx-px)*t
          output[2*m+1]=pz+(qz-pz)*t
          m++
        }
      }
      if(qin) {output[2*m]=qx;output[2*m+1]=qz;m++}
    }
    n=m
    if(n===0)return 0
    const swap=input;input=output;output=swap
  }
  if(input!==bufA)bufA.set(input.subarray(0,n*2))
  return n
}

function vertexGap(positions,id,terrain,gaps,known) {
  if(!known[id]) {
    const k=3*id
    gaps[id]=positions[k+1]-heightAt(terrain,positions[k],positions[k+2])
    known[id]=1
  }
  return gaps[id]
}

function triangleBuried(positions,indices,offset,terrain,bounds,clearance,scratch,gaps,known) {
  const ia=indices[offset]*3,ib=indices[offset+1]*3,ic=indices[offset+2]*3
  const ax=positions[ia],ay=positions[ia+1],az=positions[ia+2]
  const bx=positions[ib],by=positions[ib+1],bz=positions[ib+2]
  const cx=positions[ic],cy=positions[ic+1],cz=positions[ic+2]
  const {originX,originZ,dx,dz,xmax,zmax,nx,nz}=bounds
  const minX=Math.min(ax,bx,cx),maxX=Math.max(ax,bx,cx),minZ=Math.min(az,bz,cz),maxZ=Math.max(az,bz,cz)

  // Any part beyond the sampled host remains available to the renderer.
  if(minX<originX||maxX>xmax||minZ<originZ||maxZ>zmax) return false
  const ix0=Math.max(0,Math.floor((minX-originX)/dx))
  const ix1=Math.min(nx-1,Math.floor((maxX-originX)/dx))
  const iz0=Math.max(0,Math.floor((minZ-originZ)/dz))
  const iz1=Math.min(nz-1,Math.floor((maxZ-originZ)/dz))
  if(ix0>ix1||iz0>iz1)return false
  const cellsX=ix1-ix0+1,cellsZ=iz1-iz0+1,cellCount=cellsX*cellsZ
  // A larger footprint needs full overlap clipping. Keep it conservatively
  // without spending time sampling each of its vertices first.
  if(cellCount>4)return false
  let minGround=Infinity,maxGround=-Infinity
  for(let j=iz0;j<=iz1;j++)for(let i=ix0;i<=ix1;i++) {
    const k=j*bounds.nx+i
    minGround=Math.min(minGround,bounds.min[k])
    maxGround=Math.max(maxGround,bounds.max[k])
  }
  const minY=Math.min(ay,by,cy),maxY=Math.max(ay,by,cy)
  if(minY>maxGround+GAP_EPS)return false
  if(maxY<minGround-clearance-GAP_EPS)return true

  const det=(bx-ax)*(cz-az)-(bz-az)*(cx-ax)
  const edgeScale=Math.max((bx-ax)**2+(bz-az)**2,(cx-bx)**2+(cz-bz)**2,(ax-cx)**2+(az-cz)**2)
  if(Math.abs(det)<Math.max(1e-14,edgeScale*1e-12)) {
    // Projected-degenerate facets cannot be classified safely when the
    // conservative cell bound straddles the rock, so leave them visible.
    return false
  }

  const threshold=-clearance-GAP_EPS
  if(vertexGap(positions,indices[offset],terrain,gaps,known)>=threshold||
    vertexGap(positions,indices[offset+1],terrain,gaps,known)>=threshold||
    vertexGap(positions,indices[offset+2],terrain,gaps,known)>=threshold) return false

  if(cellCount===1) {
    const x0=originX+ix0*dx,z0=originZ+iz0*dz
    const da=(ax-x0)/dx+(az-z0)/dz-1
    const db=(bx-x0)/dx+(bz-z0)/dz-1
    const dc=(cx-x0)/dx+(cz-z0)/dz-1
    const lowerA=da<=0,lowerB=db<=0,lowerC=dc<=0
    // On either side of the host diagonal both surfaces are linear, so
    // buried vertices prove the whole triangle buried.
    if(lowerA===lowerB&&lowerB===lowerC)return true
    if(da*db<0) {
      const t=da/(da-db),x=ax+(bx-ax)*t,z=az+(bz-az)*t,y=ay+(by-ay)*t
      if(y-heightAt(terrain,x,z)>=threshold)return false
    }
    if(db*dc<0) {
      const t=db/(db-dc),x=bx+(cx-bx)*t,z=bz+(cz-bz)*t,y=by+(cy-by)*t
      if(y-heightAt(terrain,x,z)>=threshold)return false
    }
    if(dc*da<0) {
      const t=dc/(dc-da),x=cx+(ax-cx)*t,z=cz+(az-cz)*t,y=cy+(ay-cy)*t
      if(y-heightAt(terrain,x,z)>=threshold)return false
    }
    return true
  }

  // The rock facet is linear in XZ. For each host terrain facet, clip the
  // projected rock triangle to that facet and test every overlap vertex.
  const inv=1/det
  const gx=((by-ay)*(cz-az)-(cy-ay)*(bz-az))*inv
  const gz=((bx-ax)*(cy-ay)-(cx-ax)*(by-ay))*inv
  const gy=ay-gx*ax-gz*az
  const areaEps=bounds.areaEps
  const source=scratch.source,bufA=scratch.a,bufB=scratch.b
  source[0]=ax;source[1]=az;source[2]=bx;source[3]=bz;source[4]=cx;source[5]=cz
  let touched=false
  for(let j=iz0;j<=iz1;j++) {
    const z0=originZ+j*dz,z1=z0+dz
    for(let i=ix0;i<=ix1;i++) {
      const x0=originX+i*dx,x1=x0+dx
      if(x1<minX-GRID_EPS||x0>maxX+GRID_EPS||z1<minZ-GRID_EPS||z0>maxZ+GRID_EPS)continue
      for(let f=0;f<2;f++) {
        const n=f===0
          ? clipToHostTriangle(source,3,x0,z0,x1,z0,x0,z1,areaEps,bufA,bufB)
          : clipToHostTriangle(source,3,x1,z1,x0,z1,x1,z0,areaEps,bufA,bufB)
        if(!n)continue
        touched=true
        for(let k=0;k<n;k++) {
          const x=bufA[2*k],z=bufA[2*k+1]
          const gap=gx*x+gz*z+gy-heightAt(terrain,x,z)
          if(gap>=-clearance-GAP_EPS)return false
        }
      }
    }
  }
  // A nondegenerate projected triangle inside the grid should intersect its
  // covering terrain facets. Keep it if numeric clipping could not prove that.
  return touched
}

function rangesFor(cell) {
  return Array.isArray(cell.ranges)?cell.ranges:[{start:0,count:cell.indices.length}]
}

// Whole-range bounds can skip triangle work for pieces wholly above or below
// every host cell touched by their vertex bounds.
function rangeState(positions,range,bounds,clearance) {
  if(!Number.isInteger(range.vertex)||!Number.isInteger(range.vertices)||range.vertex<0||range.vertices<1||
    range.vertex+range.vertices>positions.length/3)return 0
  const {originX,originZ,dx,dz,xmax,zmax,nx,nz}=bounds
  let minX=Infinity,maxX=-Infinity,minZ=Infinity,maxZ=-Infinity,minY=Infinity,maxY=-Infinity
  for(let i=range.vertex*3,end=(range.vertex+range.vertices)*3;i<end;i+=3) {
    const x=positions[i],y=positions[i+1],z=positions[i+2]
    if(!Number.isFinite(x)||!Number.isFinite(y)||!Number.isFinite(z))return 0
    minX=Math.min(minX,x);maxX=Math.max(maxX,x);minZ=Math.min(minZ,z);maxZ=Math.max(maxZ,z)
    minY=Math.min(minY,y);maxY=Math.max(maxY,y)
  }
  if(minX<originX||maxX>xmax||minZ<originZ||maxZ>zmax)return 0
  const ix0=Math.max(0,Math.floor((minX-originX)/dx)),ix1=Math.min(nx-1,Math.floor((maxX-originX)/dx))
  const iz0=Math.max(0,Math.floor((minZ-originZ)/dz)),iz1=Math.min(nz-1,Math.floor((maxZ-originZ)/dz))
  if(ix0>ix1||iz0>iz1||(ix1-ix0+1)*(iz1-iz0+1)>64)return 0
  let minGround=Infinity,maxGround=-Infinity
  for(let j=iz0;j<=iz1;j++)for(let i=ix0;i<=ix1;i++) {
    const k=j*bounds.nx+i
    minGround=Math.min(minGround,bounds.min[k]);maxGround=Math.max(maxGround,bounds.max[k])
  }
  if(minY>maxGround+GAP_EPS)return 1
  if(maxY<minGround-clearance-GAP_EPS)return -1
  return 0
}

export function visibleIndices(cell,terrain,{clearance=.015}={}) {
  const indices=cell?.indices,positions=cell?.positions
  if(!ArrayBuffer.isView(indices)||indices instanceof DataView||!Number.isInteger(indices.length)||
    !ArrayBuffer.isView(positions)||positions instanceof DataView||!Number.isInteger(positions.length)||positions.length%3)
    throw new TypeError('cell must have positions and a typed index array')
  if(!Number.isFinite(clearance)||clearance<0)throw new RangeError('clearance must be a nonnegative finite number')
  const sourceRanges=rangesFor(cell)
  if(!validTerrain(terrain)||indices.length<3) {
    return {indices,ranges:sourceRanges.map(range=>({...range})),removedTriangles:0}
  }

  const mask=new Uint8Array(Math.ceil(indices.length/3));mask.fill(1)
  const ranges=[]
  const scratch={source:new Float64Array(6),a:new Float64Array(16),b:new Float64Array(16)}
  const bounds=cellHeightBounds(terrain)
  const vertexGaps=new Float64Array(positions.length/3),gapKnown=new Uint8Array(positions.length/3)
  let cursor=0,outputCursor=0,removedTriangles=0
  for(const oldRange of sourceRanges) {
    const {start,count}=oldRange
    if(!Number.isInteger(start)||!Number.isInteger(count)||start<cursor||count<0||start+count>indices.length||start%3||count%3)
      throw new RangeError('cell ranges must be ordered triangle-aligned index spans')
    // Preserve un-ranged source indices verbatim.
    outputCursor+=start-cursor
    const newStart=outputCursor,end=start+count
    const state=rangeState(positions,oldRange,bounds,clearance)
    if(state===1) {
      outputCursor+=count
      ranges.push({...oldRange,start:newStart,count})
      cursor=end
      continue
    }
    if(state===-1) {
      mask.fill(0,start/3,end/3)
      removedTriangles+=count/3
      ranges.push({...oldRange,start:newStart,count:0})
      cursor=end
      continue
    }
    for(let f=start;f<end;f+=3) {
      if(triangleBuried(positions,indices,f,terrain,bounds,clearance,scratch,vertexGaps,gapKnown)) {
        mask[f/3]=0
        removedTriangles++
      } else outputCursor+=3
    }
    ranges.push({...oldRange,start:newStart,count:outputCursor-newStart})
    cursor=end
  }
  if(removedTriangles===0)return {indices,ranges,removedTriangles:0}

  const result=new indices.constructor(indices.length-removedTriangles*3)
  let write=0
  for(let f=0;f+2<indices.length;f+=3) {
    if(mask[f/3]) {result[write++]=indices[f];result[write++]=indices[f+1];result[write++]=indices[f+2]}
  }
  for(let f=Math.floor(indices.length/3)*3;f<indices.length;f++)result[write++]=indices[f]
  return {indices:result,ranges,removedTriangles}
}
