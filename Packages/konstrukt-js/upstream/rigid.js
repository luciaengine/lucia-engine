import { Vector3 } from 'three'

// One metre in a survey must be one metre in the scene. Take a copy so a
// subsequent Object3D.updateMatrixWorld cannot move an existing survey.
export function checkMatrix(m){
  if(!m?.isMatrix4 || !m.elements.every(Number.isFinite))
    throw new TypeError('Expected a finite Matrix4.')
  const [x,y,z]=[0,1,2].map(i=>new Vector3().setFromMatrixColumn(m,i))
  const e=m.elements
  if(e[3]||e[7]||e[11]||e[15]!==1||Math.abs(x.lengthSq()-1)>1e-5||
    Math.abs(y.lengthSq()-1)>1e-5||Math.abs(z.lengthSq()-1)>1e-5||
    Math.max(Math.abs(x.dot(y)),Math.abs(x.dot(z)),Math.abs(y.dot(z)))>1e-5||m.determinant()<0)
    throw new RangeError('Use a rigid rotation and translation in metres.')
  return m.clone()
}

export function surveyInverse(localToWorld){
  return localToWorld===undefined ? null : checkMatrix(localToWorld).invert()
}

// A loader can set matrixAutoUpdate=false and copy a plot transform before
// the first render. Force only the path to the surveyed subtree and the
// subtree itself. Three.js still honours a host-owned matrixWorld.
export function updateSurveyWorld(root){
  const parents=[]
  for(let p=root.parent;p;p=p.parent)parents.push(p)
  for(let i=parents.length-1;i>=0;i--)parents[i].updateWorldMatrix(false,false,true)
  root.updateWorldMatrix(false,true,true)
}
