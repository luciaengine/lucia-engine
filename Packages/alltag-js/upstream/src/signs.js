import { CanvasTexture, MeshStandardMaterial, SRGBColorSpace } from 'three'

const ink='#1c322f',paper='#f2e7c9',red='#aa4026',green='#23603e',gold='#e6ac39'
function poster(g,n) {
  const bg=[paper,'#d99252','#345955'][n],fg=[ink,'#4e2325',paper][n]
  g.fillStyle=bg;g.fillRect(0,0,1,1)
  g.fillStyle=fg;g.textAlign='center'
  g.font='900 .115px Georgia, serif'
  g.fillText(['WEINFEST','TANZ','KINO'][n],.5,.165,.92)
  g.font='bold .04px Arial, sans-serif'
  g.fillText(['AM MARKTPLATZ','IM SAALBAU','IM LICHTSPIELHAUS'][n],.5,.239,.87)
  g.fillStyle=[red,'#f8deb4',gold][n]
  g.beginPath();g.arc(.5,.493,.228,0,Math.PI*2);g.fill()
  g.fillStyle=fg
  if (n===0) {
    for(let i=0;i<5;i++) for(let j=0;j<=4-i;j++) {
      g.beginPath();g.arc(.5+(j-(4-i)*.5)*.084,.405+i*.069,.042,0,Math.PI*2);g.fill()
    }
    g.beginPath();g.moveTo(.515,.39);g.quadraticCurveTo(.47,.267,.666,.295)
    g.quadraticCurveTo(.645,.404,.515,.39);g.fill()
  } else if (n===1) {
    g.fillRect(.369,.389,.038,.254);g.fillRect(.621,.316,.04,.254)
    g.beginPath();g.moveTo(.369,.389);g.lineTo(.661,.316);g.lineTo(.661,.385);g.lineTo(.369,.46);g.fill()
    for (const [x,y] of [[.33,.637],[.584,.567]]) {
      g.beginPath();g.ellipse(x,y,.081,.047,-.4,0,Math.PI*2);g.fill()
    }
  } else {
    g.beginPath();g.moveTo(.441,.36);g.lineTo(.669,.49);g.lineTo(.441,.636);g.fill()
  }
  g.font='bold .075px Georgia, serif'
  g.fillText(['12. · 13. SEPT.','SAMSTAG 20 UHR','DER LETZTE ZUG'][n],.5,.832,.88)
  g.font='.046px Arial, sans-serif'
  g.fillText(['Musik und neuer Wein','Eintritt  4 DM','Täglich um 19.30 Uhr'][n],.5,.908,.86)
}

function face(g,kind,id,labels) {
  const aspect=g.canvas.width/g.canvas.height
  const text=(s,y,size,color=ink,font='bold',max=.9)=>{
    g.save()
    g.translate(.5,y)
    g.scale(1/aspect,1)
    g.font=font+' '+size+'px Arial, sans-serif'
    g.fillStyle=color
    g.fillText(s,0,0,max*aspect)
    g.restore()
  }
  const background=color=>{g.fillStyle=color;g.fillRect(0,0,1,1)}
  const frame=(color,w=.016)=>{
    g.strokeStyle=color;g.lineWidth=w
    g.strokeRect(.025,.025,.95,.95)
  }
  g.textAlign='center'
  background(paper)
  if (id.startsWith('poster')) {
    poster(g,id.endsWith('left')?1:id.endsWith('right')?2:0)
  } else if (id==='stop-mark') {
    g.clearRect(0,0,1,1)
    text('H',.925,1.18,green,'900',.97)
  } else if (id==='locality') {
    frame(ink)
    text(labels.stop??'Weinstraße',.695,.56)
  } else if (id==='schedule') {
    background('#f2ebd6');frame(ink,.007)
    g.fillStyle=green;g.fillRect(.023,.018,.954,.143)
    text('OMNIBUS',.074,.049,paper)
    text(labels.route??'17   Landau',.134,.05,paper)
    text(labels.stop??'Weinstraße',.219,.053)
    text('Montag bis Freitag',.269,.032)
    const schedule=labels.schedule??['05   32   57','06   12   32   52','07   12   32   52',
      '08   12   52','09   27','10   27','11   27','12   07   37','13   07   37',
      '14   27','15   27','16   07   37','17   07   37','18   07   37','19   12','21   02']
    const n=Math.max(schedule.length,1)
    schedule.forEach((s,i)=>{
      const y=.29+i*.59/n
      if (i%2===0) {g.fillStyle='#ded9be';g.fillRect(.067,y,.866,.59/n)}
      g.fillStyle=ink
      g.save()
      g.translate(.105,y+.482/n)
      g.scale(1/aspect,1)
      g.font='bold '+Math.min(.035,.494/n)+'px monospace'
      g.textAlign='left'
      g.fillText(s,0,0,.794*aspect)
      g.restore()
    })
    g.textAlign='center'
    text('Fahrplan  ·  Sommer '+(labels.year??1981),.938,.032)
  } else if (id==='gauge') {
    g.clearRect(0,0,1,1)
    g.fillStyle='#484a3f'
    g.font='bold .062px Arial, sans-serif'
    // The graduation spacing corresponds to one litre in the 240 mm bore.
    for(let i=1;i<=10;i++) {
      const y=.5+(6-i)/10
      g.fillRect(.048,y-.0028,i%2?.2:.344,.0056)
      if(i%2===0) {
        g.save()
        g.translate(.675,y+.023)
        g.scale(1/aspect,1)
        g.fillText(String(i)+(i===10?' l':''),0,0,.108)
        g.restore()
      }
    }
  } else if (id.startsWith('returns')) {
    g.clearRect(0,0,1,1)
    text(labels.returns??'LEERGUT',.692,.595,'#55432a','900')
    g.fillStyle='#604933'
    for(const x of [.041,.843]){
      g.fillRect(x,.41,.116,.043);g.fillRect(x,.537,.116,.043)
    }
    g.save()
    g.globalCompositeOperation='destination-out'
    for(let i=0;i<2000;i++){
      g.fillRect((i*.673875)%1,(i*.3137483)%1,.001+(i%6)*.00057,.003+(i%4)*.003)
    }
    g.restore()
  } else if (id==='wine-label') {
    background('#e5d6ac')
    g.fillStyle=red
    g.fillRect(0,.026,1,.033)
    g.fillRect(0,.915,1,.02)
    g.strokeStyle='#8c6438';g.lineWidth=.006
    g.strokeRect(.033,.095,.934,.783)
    g.fillStyle=green
    g.font='bold .154px Georgia, serif'
    g.fillText(labels.vineyard??'AM REBHANG',.5,.298,.833)
    g.strokeStyle=green
    g.lineWidth=.009
    for (let k=0;k<4;k++) {
      const h=.08*k
      g.beginPath();g.moveTo(.146,.615-h/3)
      g.quadraticCurveTo(.358,.374-h/4,.524,.513-h/3)
      g.quadraticCurveTo(.739,.372-h/5,.85,.58-h/3)
      g.stroke()
    }
    text(labels.wine??'RIESLING',.743,.117,red,'800')
    text(String((labels.year??1981)-1)+'    ·    PFALZ    ·    0,75 l',.845,.073,green,'bold')
  } else if (id==='weight') {
    g.clearRect(0,0,1,1)
    g.fillStyle='#efeada'
    g.beginPath();g.arc(.5,.5,.477,0,Math.PI*2);g.fill()
    g.strokeStyle=ink
    for (let n=0;n<=75;n++) {
      const a=.28+n/75*4.35,r=n%5?.429:.393
      const x=Math.sin(a),y=-Math.cos(a)
      g.beginPath();g.moveTo(.5+x*r,.5+y*r);g.lineTo(.5+x*.469,.5+y*.469)
      g.lineWidth=n%5?.005:.012;g.stroke()
      if (n%5===0) {
        g.fillStyle=ink;g.font='bold .062px Arial, sans-serif'
        g.fillText(String(n/5),.5+x*.332,.522+y*.332)
      }
    }
    g.fillStyle=red
    g.font='bold .089px Georgia, serif';g.fillText('kg',.288,.265)
    g.font='.044px Arial, sans-serif';g.fillText('15 kg',.272,.335)
  } else if (id==='chalk') {
    background('#20312e')
    // Old chalk leaves a faint fan of marks where the cloth last turned.
    for(let i=0;i<73;i++) {
      g.strokeStyle=i%2?'rgba(246,242,219,.025)':'rgba(249,249,242,.016)'
      g.lineWidth=.004+.016*(.5+.5*Math.cos(i))
      g.beginPath()
      g.moveTo(.078+(i%5)*.041,.048+i*.011)
      g.quadraticCurveTo(.469,.06+i*.011,.824+.11*Math.sin(i),.138+i*.0107)
      g.stroke()
    }
    frame('#bfbc99',.005)
    text('HEUTE',.148,.084,paper)
    text('vom Hof',.241,.074,'#d8bc74','italic')
    const prices=labels.prices??['Äpfel   1,20','Birnen   1,40','Trauben   2,10']
    // Longer lists close up so the last row stays above the footer.
    const step=Math.min(.14,.42/Math.max(1,prices.length-1))
    for (const [i,s] of prices.entries()) {
      text(s,.407+i*step,.087*step/.14,'#efead4','italic')
    }
    text('DM / kg',.879,.053,'#e7cb8d','normal')
  } else if (id==='produce') {
    frame(red,.019)
    text(labels.stall??'OBST  ·  WEIN',.705,.58,red,'800')
  } else if (id==='edition') {
    background('#ebe0c4')
    text(labels.paper??'Landbote',.147,.13,ink,'bold italic')
    text('WOCHENBLATT  ·  SÜDPFALZ',.205,.038)
    g.fillStyle=ink
    g.fillRect(.048,.228,.904,.008)
    text('Der Herbst beginnt',.321,.074)
    g.fillStyle='#827956';g.fillRect(.06,.359,.553,.316)
    g.fillStyle='#c3ae84';g.beginPath();g.moveTo(.06,.55);g.lineTo(.18,.48);g.lineTo(.33,.56)
    g.lineTo(.46,.463);g.lineTo(.613,.575);g.lineTo(.613,.675);g.lineTo(.06,.675);g.fill()
    g.fillStyle='#554f43'
    for(let i=0;i<3;i++) for(let y=i===2?.37:.714;y<.949;y+=.019)
      g.fillRect(.063+i*.299,y,.24+(Math.sin(y*383)*.019),.007)
  } else if (id==='lettering') {
    // Painted straight on the board: the ground stays clear and shows its paint.
    g.clearRect(0,0,1,1)
    const [title,...lines]=labels.board??['E. Winter','Kolonialwaren','Tee · Kaffee','Tabak','Spirituosen'],gilt='#e3bd68'
    const row=lines.length?.62/lines.length:0
    text(title,lines.length?.22:.60,Math.min(.22,.34*aspect),gilt,'900')
    for (const [i,s] of lines.entries()) text(s,.36+row*(i+.62),Math.min(row*.62,.2*aspect),'#efe3c4',i%2?'italic bold':'bold')
  } else if (id==='enamel') {
    g.clearRect(0,0,1,1)
    text(labels.plate??'KAKAO',.68,Math.min(.55,.36*aspect),'#1d3c6b','900',.86)
  } else if (id==='masthead') {
    background(red);text(labels.paper??'Landbote',.708,.65,paper,'bold italic')
  } else if (id==='telephone-sign') {
    text('Fernsprecher',.705,.62,ink)
  } else if (id==='service') {
    background('#e8d9ae');frame(ink)
    text('LEERUNG',.38,.29)
    text('8 · 12 · 17 Uhr',.795,.29)
  } else {
    background('#ecdcb6')
    frame(ink,.027)
    text(kind==='ashBin'?'ASCHE':kind==='dustbin'?'17':'ABFÄLLE',.715,.61)
  }
}

// Canvas is requested only when the first panel is built. Pass a canvas
// factory on a worker, or supply your own get(plan,panel) material provider.
export function createGraphics({labels={},draw,canvas=()=>document.createElement('canvas'),resolution=1024}={}) {
  if (!Number.isInteger(resolution)||resolution<64||resolution>4096) throw new RangeError('Invalid resolution: expected an integer in [64, 4096]')
  const bank=new Map()
  let disposed=false
  return {
    get(plan,panel) {
      if (disposed) throw new Error('Graphics bank is disposed')
      const name=[plan.kind,panel.id,plan.style.year,draw?plan.id:'',+(panel.width/panel.height).toFixed(3)].join('/')
      // A custom draw may read anything in the plan or panel.
      const key=draw?JSON.stringify([plan,panel]):name
      if (bank.has(key)) return bank.get(key)
      const c=canvas()
      const aspect=panel.width/panel.height
      c.width=Math.round(resolution*Math.min(1,aspect))
      c.height=Math.round(resolution/Math.max(1,aspect))
      const g=c.getContext('2d')
      g.setTransform(c.width,0,0,c.height,0,0)
      if (!draw||draw(g,plan,panel)===false) face(g,plan.kind,panel.id,{year:plan.style.year,...labels})
      const map=new CanvasTexture(c)
      map.colorSpace=SRGBColorSpace
      map.anisotropy=4
      const material=new MeshStandardMaterial({name:'print.'+name,map,alphaTest:.42,roughness:.72,
        polygonOffset:true,polygonOffsetFactor:-1,polygonOffsetUnits:-1})
      bank.set(key,material)
      return material
    },
    dispose(){
      if (disposed) return
      disposed=true
      bank.forEach(m=>{m.map.dispose();m.dispose()})
      bank.clear()
    }
  }
}
