// Growth habits. Lengths in metres for a tree of 18 m. Most numbers were set by
// eye. The girth follows the crown: a tree in the open carries a crown of about
// .72 + 17.7 d metres (oak) or .95 + 15.7 d (beech) on a stem of d metres at
// breast height (Hemery, Savill and Pryor 2005, as tabled by Hemery, extended
// beyond the 70 cm of the table).
export const habits={
  // Open-grown oak. Four or five old limbs support their own low crowns.
  // Stagger their origins over nearly four metres of stem on an 18 m tree.
  oak:{plan:{limbs:[11,13],bole:.12,leader:[.34,.40],lower:4,forkSpan:.218,lean:.6,stride:.07,kink:1.55,reach:.57,middle:.335,rim:-1,ragged:.30,
      lopsided:.12,clumps:38,inner:8,cloud:.115,spread:.31,flat:.95,long:1.04,gap:.34,along:.85,fill:7,skirt:.042,droop:1,steep:.7},
    forms:[{kink:1.4,reach:.595,skirt:.055,middle:.315},
      {lower:5,reach:.555,climb:.16,skirt:.045},
      {lower:5,reach:.60,skirt:.05,kink:1.5},null,
      {reach:.615,leader:[.32,.37],skirt:.04,lopsided:.16,limbs:[11,14],kink:1.5}],
    // The picturesque exception: long level limbs with sky between them.
    wild:{limbs:[8,11],bole:.13,forkSpan:.24,leader:[.42,.56],lean:.6,stride:.075,kink:.75,lift:.35,reach:.54,
      rise:[.05,.95],lopsided:.25,skip:.14,cloud:.158,flat:.9},
    years:16,internode:.27,leafYears:2,budYears:7,patience:3,maxRun:4,
    base:.1,width:.62,profile:[.8,1,1.02,1,.92,.76,.5,.08],lump:.2,lean:.05,
    apical:.6,apicalOld:.47,branchApical:.52,turnover:.35,vigour:2.8,shed:.045,clear:.92,snags:2,
    shade:.06,shadeFall:1.5,shadeDepth:5,veil:.02,seek:.14,crook:.33,up:0,upright:.12,angle:1.05,roll:2.4,
    heavy:1.5,girth:.027,taper:.10,tip:.0034,sag:.05,least:9000,sparse:1.1,level:.5,lonely:.29,clearance:.15,dim:.004},
  // Slender limbs climb from a low fork into a deep, rounded crown.
  beech:{plan:{limbs:[8,10],bole:.13,leader:[.52,.62],forkSpan:.238,lower:3,lowerRange:[.205,.34],lean:.25,stride:.075,kink:.5,reach:.47,middle:.43,rim:-1.1,
      lopsided:.08,clumps:32,inner:5,cloud:.112,spread:.42,flat:.72,long:1.4,gap:.6,layers:.75,climb:.8,skirt:.035,sweep:.4,along:.6,fill:7},
    forms:[null,{reach:.42,climb:1},{reach:.52,middle:.40,climb:.6},null,{lopsided:.18,skirt:.05}],
    years:16,internode:.27,leafYears:2,budYears:7,patience:3,maxRun:4,
    base:.08,width:.5,profile:[.8,1,1.02,1,.92,.76,.5,.08],lump:.2,lean:.03,
    apical:.62,apicalOld:.5,branchApical:.54,turnover:.3,vigour:2.8,shed:.045,clear:.92,snags:0,
    shade:.06,shadeFall:1.5,shadeDepth:5,veil:.02,seek:.14,crook:.18,up:0,upright:.12,angle:.95,roll:2.4,
    heavy:1.3,girth:.0265,taper:.10,tip:.0028,sag:.05,least:9000,sparse:1.1,level:.5,lonely:.42,clearance:.2,dim:.004},
  // A fluted, often twisted stem that forks low, and a dense round crown of
  // many thin limbs.
  hornbeam:{plan:{limbs:[9,12],bole:.10,leader:[.46,.56],forkSpan:.227,lower:4,lowerRange:[.165,.28],lean:.4,stride:.07,kink:.9,reach:.48,middle:.42,rim:-1.15,
      lopsided:.10,clumps:36,inner:7,cloud:.108,spread:.45,flat:.85,long:1.25,gap:.5,layers:.4,climb:.7,skirt:.03,sweep:.35,along:.6,fill:7},
    forms:[null,{reach:.44,climb:.9},{reach:.54,middle:.39},{bole:.13},{lopsided:.2,skirt:.045}],
    years:16,internode:.27,leafYears:2,budYears:7,patience:3,maxRun:4,flute:.14,
    base:.08,width:.5,profile:[.8,1,1.02,1,.92,.76,.5,.08],lump:.2,lean:.04,
    apical:.62,apicalOld:.5,branchApical:.54,turnover:.3,vigour:2.8,shed:.045,clear:.92,snags:0,
    shade:.06,shadeFall:1.5,shadeDepth:5,veil:.02,seek:.14,crook:.28,up:0,upright:.12,angle:.95,roll:2.4,
    heavy:1.3,girth:.023,taper:.10,tip:.0028,sag:.05,least:9000,sparse:1.1,level:.5,lonely:.42,clearance:.2,dim:.004},
  // A tall, closed dome with foliage far down.
  lime:{plan:{limbs:[8,10],bole:.11,leader:[.58,.68],forkSpan:.235,lower:3,lowerRange:[.19,.30],lean:.2,stride:.075,kink:.65,reach:.42,middle:.38,rim:-1.2,
      lopsided:.07,clumps:34,inner:6,cloud:.114,spread:.34,flat:1,long:1.1,gap:.6,climb:.6,skirt:.02,sweep:.4,along:.45,fill:7},
    forms:[null,{reach:.38},{reach:.46},null,{lopsided:.15,skirt:.035}],
    years:16,internode:.27,leafYears:2,budYears:7,patience:3,maxRun:4,
    base:.08,width:.5,profile:[.8,1,1.02,1,.92,.76,.5,.08],lump:.2,lean:.03,
    apical:.62,apicalOld:.5,branchApical:.54,turnover:.3,vigour:2.8,shed:.045,clear:.92,snags:0,
    shade:.06,shadeFall:1.5,shadeDepth:5,veil:.02,seek:.14,crook:.24,up:0,upright:.12,angle:.95,roll:2.4,
    heavy:1.4,burls:.35,girth:.0225,taper:.12,tip:.0032,sag:.05,least:9000,sparse:1.1,level:.5,lonely:.42,clearance:.2,dim:.004}
}

// In the open, low branches get side light. These profiles apply only to
// free-standing trees. A forest, a roadside or a nursery supplies its own
// habit and keeps the existing branch and shade rules.
export const openGrown={
  hornbeam:{roundTop:.878},
  beech:{plan:{limbs:[11,13],bole:.124,leader:[.46,.57],forkSpan:.238,lower:5,lowerRange:[.139,.218],
      reach:.46,middle:.36,rim:-1.17,lopsided:.10,clumps:39,inner:8,cloud:.125,spread:.22,flat:1.04,long:1.13,
      gap:.14,layers:.19,climb:.47,skirt:.026,along:.9,fill:9,fillRim:.09,droop:.47},
    forms:[null,{reach:.44,climb:.58},{reach:.478,middle:.36,climb:.44,clumps:42,fill:10},null,{lopsided:.14,skirt:.035}],
    lonely:.26,clearance:.13,shade:.05,veil:.018},
  lime:{plan:{limbs:[11,13],leader:[.55,.64],lower:5,lowerRange:[.147,.205],reach:.378,middle:.335,rim:-1.18,
      clumps:38,inner:7,cloud:.125,spread:.21,flat:1.26,long:1.08,gap:.125,climb:.52,skirt:.025,
      along:.94,fill:11,fillRim:.22,droop:1.04,taper:.325,kink:.53},
    forms:[null,{reach:.36},{reach:.40},null,{lopsided:.10,skirt:.028}],
    lonely:.28,clearance:.14,hang:.18,shade:.047,veil:.017}
}

// Shoots and leaves. Leaf length and width as ranges in metres, area as the
// share of that rectangle a real blade covers.
export const foliage={
  // Five rounded lobes a side with narrow bays, widest above the middle.
  oak:{length:[.066,.104],width:.56,area:.60,shoot:.78,arms:10,rosette:6,
    outline:[.05,.05,.25,.33,.34,.31,.21,.52,.62,.64,.58,.4,.74,.88,.9,.83,.59,.83,.97,1.0,.93,.69,.61,.69,.73,.74,.69,.55,.02],veins:7,
    // Linear reflectance of the upper face, the underside, and transmittance.
    face:[.074,.095,.052],back:[.108,.138,.096],through:[.078,.108,.032],
    // Mean leaf tilt of a mature crown: about 21 degrees in the shade and 41
    // in the sun. level is the pull towards that, clumping and the projected
    // area per leaf area from above and from the side feed the light volume.
    level:.62,clumping:.65,above:.87,beside:.28,
    // Shoot size at 1, 1/2, 1/4 ... of the shoots that keeps the crown's
    // measured coverage. See scripts/canopy-coverage.mjs.
    cover:[1.00,1.33,1.77,2.37],
    young:[1.34,1.2,.95],gloss:.46,gold:[.300,.205,.046],rust:[.185,.088,.032],stem:[.075,.058,.038],bark:[.185,.166,.118]},
  // Leaves in two rows along flat sprays, oval with a short point.
  beech:{length:[.057,.088],width:.64,area:.68,shoot:.78,arms:10,spray:true,
    outline:[.05,.44,.74,.92,1,1,.95,.85,.70,.50,.27,.04],veins:8,
    face:[.068,.096,.047],back:[.100,.136,.082],through:[.082,.118,.032],
    level:.72,clumping:.68,above:.90,beside:.24,
    cover:[1.00,1.31,1.73,2.28],
    young:[1.3,1.18,.95],gloss:.42,gold:[.432,.338,.039],rust:[.267,.083,.024],stem:[.070,.056,.044],bark:[.172,.166,.143],grain:.5},
  // Longer and more pointed than beech leaves, with close, straight veins.
  hornbeam:{length:[.054,.084],width:.54,area:.67,shoot:.74,arms:10,spray:true,
    outline:[.22,.68,.90,.99,1,.97,.90,.79,.65,.47,.27,.12,.02],veins:12,
    face:[.070,.100,.048],back:[.102,.138,.080],through:[.084,.120,.033],
    level:.68,clumping:.68,above:.89,beside:.26,
    cover:[1.00,1.34,1.80,2.40],
    gold:[.400,.290,.045],rust:[.270,.160,.050],
    young:[1.3,1.18,.95],gloss:.44,stem:[.068,.054,.040],bark:[.168,.160,.132],grain:.5},
  // Cordate: two unequal ears behind the stalk and a short terminal point.
  lime:{length:[.060,.090],width:1,area:.69,cordate:true,shoot:.76,arms:10,spray:true,
    outline:[.42,.72,.86,.94,.98,1,.998,.98,.94,.89,.82,.75,.66,.55,.42,.115,0],veins:6,
    face:[.067,.094,.052],back:[.112,.144,.098],through:[.079,.112,.035],
    level:.60,clumping:.62,above:.86,beside:.30,
    cover:[1.00,1.30,1.70,2.23],
    young:[1.28,1.18,.95],gloss:.50,gold:[.420,.335,.050],rust:[.270,.170,.050],stem:[.070,.052,.036],bark:[.200,.184,.142]}
}
