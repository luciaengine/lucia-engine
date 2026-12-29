import { Y, Z } from '../math.js'

// Fittings of a post room about 1900. The clerk stands at +Z.
const signs=[-1,1]

export const specs={
  // Open pigeonholes on a sorting table. The seed decides which holes hold letters.
  sortingFrame: {family:'market',size:[2.00,1.98,.76],
    measures:{length:2.00,depth:.76,table:.86,frame:[1.90,.30],rear:-.36,base:.92,top:1.94,columns:10,rows:6,filled:39}},
}
export function pose(plan,_,{anchor,contact,surface,box,access,result}) {
  if (!Object.hasOwn(specs,plan.kind)) throw new RangeError('Unknown post room object '+plan.kind)
  const m=plan.measures,z=m.rear+m.frame[1],h=(m.top-m.base)/m.rows,p=m.frame[0]/m.columns
  for (const i of signs) for (const j of signs) contact('leg.'+i+'.'+j,[i*(m.length/2-.08),0,j*(m.depth/2-.07)],'fixed',.03)
  surface('table',[0,m.table,.14],[m.length-.1,.40])
  for (let r=0;r<m.rows;r++) for (let c=0;c<m.columns;c++) anchor('hole.'+r+'.'+c,'cargo',[(c+.5)*p-m.frame[0]/2,m.base+r*h+.012,z-.12],'fixed',Z,Y)
  box('table',[0,.80,0],[m.length,.12,m.depth]);box('frame',[0,(m.table+m.top)/2,m.rear+m.frame[1]/2],[m.frame[0]+.06,m.top-m.table,m.frame[1]])
  for (const i of signs) box('trestle.'+i,[i*(m.length/2-.08),.37,0],[.10,.74,m.depth-.08])
  access(.8,1.8)
  result.holes=m.rows*m.columns;result.filled=m.filled
}
