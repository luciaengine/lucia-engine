export function bottle(b,id='bottle',o={}) {
  const shape=[[0,.006],[.018,.006],[.026,.001],[.031,0],[.034,.003],[.0355,.01],[.0355,.158],
    [.035,.177],[.032,.19],[.023,.209],[.017,.222],[.014,.236],[.0138,.278],
    [.0154,.28],[.0155,.285],[.014,.287],[.014,.29],[.016,.291],[.016,.298],[.015,.3],
    [.009,.3],[.008,.297],[.008,.271],[.01,.26]]
  b.lathe(id+'.body','glass',shape,{color:0x304e2b,
    shade:(x,y,z)=>.62+.23*Math.sin(y*9)+.24*Math.max(0,Math.cos(Math.atan2(z,x)*3)),...o,n:b.detail(36,18,10)})
  if (!b.far) {
    b.lathe(id+'.label','paper',[[.03585,.058],[.03585,.128]],{...o,color:0xdfd5ad,n:b.detail(36,18,10)})
    b.lathe(id+'.band','paint',[[.036,.062],[.036,.066],[.036,.069]],{...o,color:0x953e2b,n:b.detail(36,18,10)})
    b.lathe(id+'.punt','glass',[[.008,.268],[0,.268]],{...o,color:0x101607,n:12})
    // Thick moulded toe and cork finish catch separate glints in backlight.
    b.ring(id+'.toe','glass',[0,.012,0],.0351,.00085,{color:0x436637,n:b.detail(28,16,10),sides:4})
    b.ring(id+'.lip','glass',[0,.298,0],.0155,.00079,{color:0x50602b,n:b.detail(24,16,8),sides:4})
    if (b.near&&id==='bottle') {
      for (const s of [-1,1]) {
        b.tube(id+'.seam.'+s,'glass',[[s*.0354,.015,0],[s*.0354,.163,0],[s*.0346,.177,0],
          [s*.0318,.19,0],[s*.0233,.209,0],[s*.0171,.222,0],[s*.0141,.236,0],[s*.0139,.278,0]],
          .00032,{sides:4,steps:24,color:0x486736})
      }
      b.ring(id+'.return','glass',[0,.025,0],.03545,.00047,{color:0x536e3c,n:32,sides:4})
      for (let i=0;i<24;i++) {
        const a=i/12*Math.PI
        b.ball(id+'.stamp.'+i,'glass',[.0338*Math.sin(a),.004,.0338*Math.cos(a)],
          [.00093,.00154,.00093],{n:5,color:0x526539})
      }
    }
  }
}
