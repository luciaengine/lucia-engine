import {BufferAttribute,BufferGeometry,DoubleSide,Matrix4,Mesh,MeshBasicMaterial,Vector3} from 'three'

export function requireStaticMesh(mesh){
  if(!mesh?.isMesh||mesh.isSkinnedMesh||mesh.isInstancedMesh||mesh.isBatchedMesh||mesh.morphTargetInfluences?.length){
    throw new TypeError('Expected a static mesh without a skeleton, morph targets or instances.')
  }
}

// Flatten only the active triangle positions of a static model into a
// pickable child. The original geometry, materials and UVs stay untouched.
export function createSurfaceProxy(root,{maxTriangles=524288}={}){
  if(!root?.isObject3D)throw new TypeError('Expected a static model.')
  if(!Number.isSafeInteger(maxTriangles)||maxTriangles<1)throw new RangeError('Invalid surface triangle budget.')
  root.updateWorldMatrix(true,true,true)
  const inverse=root.matrixWorld.clone().invert()
  if(!Number.isFinite(inverse.determinant())||!inverse.determinant())throw new RangeError('Degenerate model transform.')
  const parts=[]
  let count=0
  root.traverseVisible(o=>{
    if(!o.isMesh||o.material?.visible===false)return
    requireStaticMesh(o)
    const {index,attributes:{position},drawRange}=o.geometry
    if(position?.itemSize!==3)throw new RangeError('Missing mesh positions.')
    const {start}=drawRange,end=Math.min(start+drawRange.count,index?.count??position.count)
    if(!Number.isInteger(start)||start<0||start%3||!Number.isInteger(end)||end%3)throw new RangeError('Expected complete triangles.')
    if(end<=start)return
    count+=end-start
    if(count/3>maxTriangles)throw new RangeError('Scan exceeds the triangle budget. Export a smaller patch or lower detail mesh.')
    const matrix=new Matrix4().multiplyMatrices(inverse,o.matrixWorld)
    const det=matrix.determinant()
    if(!Number.isFinite(det)||!det)throw new RangeError('Degenerate mesh transform.')
    parts.push({position,index,start,end,matrix,order:det<0?[0,2,1]:[0,1,2]})
  })
  if(!count)throw new RangeError('No visible triangles in the model.')
  const positions=new Float32Array(count*3),p=new Vector3()
  let offset=0
  for(const {position,index,start,end,matrix,order} of parts){
    for(let i=start;i<end;i+=3)for(const k of order){
      const j=index?index.getX(i+k):i+k
      p.fromBufferAttribute(position,j).applyMatrix4(matrix).toArray(positions,offset)
      if(!Number.isFinite(p.lengthSq()))throw new RangeError('Invalid mesh positions.')
      offset+=3
    }
  }
  const geometry=new BufferGeometry()
  geometry.setAttribute('position',new BufferAttribute(positions,3))
  geometry.computeBoundingBox()
  const mesh=new Mesh(geometry,new MeshBasicMaterial({side:DoubleSide,visible:false}))
  mesh.name='Surface picker'
  return mesh
}
