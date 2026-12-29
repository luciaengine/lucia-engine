// Metric, consistently wound section profiles for split rails and their footings.
const EPSILON = 1e-8;


function hash01(value) {
  const x = Math.sin(value * 77.731 + 11.913) * 43758.5453;
  return x - Math.floor(x);
}

function normiereUmlauf(punkte) {
  let flaeche2 = 0;
  for (let index = 0; index < punkte.length; index += 1) {
    const a = punkte[index], b = punkte[(index + 1) % punkte.length];
    flaeche2 += a[0] * b[1] - b[0] * a[1];
  }
  return flaeche2 < 0 ? punkte.slice().reverse() : punkte;
}

// Das Profil MUSS so breit und so dick sein, wie das Bauteil behauptet. Vorher
// reichte der Spaltkeil nur von -0,62 bis +0,94 Halbdicken - der Riegel war
// real 22 Prozent duenner als sein Nennmass, und im Stapel blieb genau diese
// Luft zwischen den Hoelzern. Nach der Normierung liegt die Unterkante exakt
// bei -dicke/2: das ist die Auflageflaeche.
function normiereMasse(punkte, breiteM, dickeM) {
  let minU = Infinity, maxU = -Infinity, minV = Infinity, maxV = -Infinity;
  for (const [u, v] of punkte) { minU = Math.min(minU, u); maxU = Math.max(maxU, u); minV = Math.min(minV, v); maxV = Math.max(maxV, v); }
  const su = breiteM / Math.max(EPSILON, maxU - minU);
  const sv = dickeM / Math.max(EPSILON, maxV - minV);
  return punkte.map(([u, v]) => [(u - minU) * su - breiteM * 0.5, (v - minV) * sv - dickeM * 0.5]);
}

export function querschnitt(form, breiteM, dickeM, seed) {
  return normiereUmlauf(normiereMasse(querschnittRoh(form, breiteM, dickeM, seed), breiteM, dickeM));
}

function querschnittRoh(form, breiteM, dickeM, seed) {
  const asym = (hash01(seed * 17) - 0.5) * 0.22;
  const b = breiteM * 0.5, d = dickeM * 0.5;
  if (form === 'rundling') {
    const seiten = 8, radius = Math.max(b, d);
    return Array.from({ length: seiten }, (_, index) => {
      const winkel = (index / seiten) * Math.PI * 2;
      const rauheit = 1 + (hash01(seed * 31 + index * 19) - 0.5) * 0.16;
      return [Math.cos(winkel) * radius * rauheit, Math.sin(winkel) * radius * rauheit * (d / Math.max(EPSILON, radius) * 0.5 + 0.5)];
    });
  }
  if (form === 'kantholz') {
    const fase = Math.min(b, d) * 0.22;
    return [
      [-b + fase, -d], [b - fase, -d], [b, -d + fase],
      [b, d - fase], [b - fase, d], [-b + fase, d], [-b, d - fase], [-b, -d + fase]
    ];
  }
  if (form === 'halbholz') {
    const bogen = [];
    for (let index = 0; index <= 5; index += 1) {
      const winkel = Math.PI * (index / 5);
      const rauheit = 1 + (hash01(seed * 23 + index * 11) - 0.5) * 0.13;
      // Die Rundung reicht bis zur halben Dicke, nicht bis zur anderthalbfachen.
      bogen.push([-Math.cos(winkel) * b * rauheit, Math.sin(winkel) * d * 1.35 * rauheit - d * 0.35]);
    }
    return [[-b, -d * 0.72], ...bogen, [b, -d * 0.72]];
  }
  // spaltkeil: EINE glatte Spaltflaeche (die lange Unterkante), daran zwei
  // Bruchflaechen und oben die gewachsene, gerundete Ruecken- oder Rindenseite.
  // Der Keil ist absichtlich unsymmetrisch - ein symmetrisches Sechseck liest
  // sofort als gefraestes Profil.
  return [
    [-b, -d * (0.62 + asym * 0.5)],
    [b * (0.86 + asym * 0.3), -d],
    [b, -d * (0.1 - asym * 0.6)],
    [b * (0.58 - asym * 0.4), d * (0.94 + asym * 0.2)],
    [-b * (0.24 + asym * 0.5), d],
    [-b * (0.9 - asym * 0.2), d * (0.5 - asym * 0.4)]
  ];
}

// ---------------------------------------------------------------------------
// Ein Bauteil = ein Sweep. Kein Kaestchenstapel.
// ---------------------------------------------------------------------------

const laenge3 = vector => Math.hypot(vector.x, vector.y, vector.z);
const norm3 = vector => {
  const length = laenge3(vector) || 1;
  return { x: vector.x / length, y: vector.y / length, z: vector.z / length };
};
const kreuz = (a, b) => ({ x: a.y * b.z - a.z * b.y, y: a.z * b.x - a.x * b.z, z: a.x * b.y - a.y * b.x });

function bauteilRahmen(von, bis) {
  const vorwaerts = norm3({ x: bis.x - von.x, y: bis.y - von.y, z: bis.z - von.z });
  let seite = kreuz({ x: 0, y: 1, z: 0 }, vorwaerts);
  if (laenge3(seite) < 1e-5) seite = { x: 1, y: 0, z: 0 };
  seite = norm3(seite);
  const oben = norm3(kreuz(vorwaerts, seite));
  return { vorwaerts, seite, oben, laenge: laenge3({ x: bis.x - von.x, y: bis.y - von.y, z: bis.z - von.z }) };
}

// Verjuengung: gespaltenes Holz laeuft an den Enden leicht aus. Ein Zapfenriegel
// wird am Ende gezielt schmaler, damit er ins Loch geht.
function skalaBei(t, endSkala, verjuengungsLaenge) {
  if (t <= verjuengungsLaenge) return endSkala + (1 - endSkala) * (t / verjuengungsLaenge);
  if (t >= 1 - verjuengungsLaenge) return endSkala + (1 - endSkala) * ((1 - t) / verjuengungsLaenge);
  return 1;
}

function emitSweep(THREE, writer, teil, farbe, endFarbe) {
  const rahmen = bauteilRahmen(teil.von, teil.bis);
  if (rahmen.laenge < 0.02) return 0;
  const profil = querschnitt(teil.form || 'spaltkeil', teil.breiteM, teil.dickeM, teil.seed || 1);
  const bogen = teil.bogenM || 0;
  const ringZahl = Math.min(
    teil.maxRinge ?? 5,
    Math.abs(bogen) > 0.004 || Math.abs(teil.drallGrad || 0) > 6 ? 5 : 3
  );
  // Ein gespaltener Riegel laeuft am Ende NICHT spitz zu - er bricht ab. Die
  // frueheren 0,82 auf 18 Prozent der Laenge lasen als angespitzter Federkiel.
  const endSkala = teil.verjuengung ?? 0.93;
  const verjuengungsLaenge = teil.verjuengung ? 0.12 : 0.06;
  const drall = (teil.drallGrad || 0) * Math.PI / 180;

  const ringe = [];
  const uMeter = [0];
  for (let index = 1; index <= profil.length; index += 1) {
    const a = profil[index - 1], b = profil[index % profil.length];
    uMeter.push(uMeter[index - 1] + Math.hypot(b[0] - a[0], b[1] - a[1]));
  }

  for (let ring = 0; ring < ringZahl; ring += 1) {
    const t = ring / (ringZahl - 1);
    const bogenAnteil = Math.sin(Math.PI * t) * bogen;
    const mitte = {
      x: teil.von.x + (teil.bis.x - teil.von.x) * t + rahmen.seite.x * bogenAnteil,
      y: teil.von.y + (teil.bis.y - teil.von.y) * t + rahmen.seite.y * bogenAnteil + rahmen.oben.y * bogenAnteil * 0.35,
      z: teil.von.z + (teil.bis.z - teil.von.z) * t + rahmen.seite.z * bogenAnteil
    };
    const skala = skalaBei(t, endSkala, verjuengungsLaenge);
    const winkel = drall * (t - 0.5);
    const cos = Math.cos(winkel), sin = Math.sin(winkel);
    ringe.push(profil.map(([u, v], vertex) => {
      const rauheit = 1 + (hash01((teil.seed || 1) * 67 + vertex * 19 + ring * 43) - 0.5) * 0.03;
      const du = (u * cos - v * sin) * skala * rauheit;
      const dv = (u * sin + v * cos) * skala * rauheit;
      return {
        x: mitte.x + rahmen.seite.x * du + rahmen.oben.x * dv,
        y: mitte.y + rahmen.seite.y * du + rahmen.oben.y * dv,
        z: mitte.z + rahmen.seite.z * du + rahmen.oben.z * dv
      };
    }));
  }

  let dreiecke = 0;
  for (let ring = 0; ring < ringZahl - 1; ring += 1) {
    const vA = (ring / (ringZahl - 1)) * rahmen.laenge, vB = ((ring + 1) / (ringZahl - 1)) * rahmen.laenge;
    for (let seite = 0; seite < profil.length; seite += 1) {
      const naechste = (seite + 1) % profil.length;
      const flaeche = farbe.clone().offsetHSL(0, 0, (hash01((teil.seed || 1) * 59 + seite * 17) - 0.5) * 0.075);
      // Reihenfolge so, dass die Flaechennormale nach AUSSEN zeigt. Geprueft
      // wird das nicht per Augenmass, sondern ueber das vorzeichenbehaftete
      // Volume of the individual member.
      writer.addQuad(
        ringe[ring][seite], ringe[ring][naechste], ringe[ring + 1][naechste], ringe[ring + 1][seite], flaeche,
        [uMeter[seite], vA], [uMeter[seite + 1], vA], [uMeter[seite + 1], vB], [uMeter[seite], vB]
      );
      dreiecke += 2;
    }
  }

  // Spaltenden: die Kappe wird leicht aus der Ebene gekippt, sonst liest das Ende
  // wie ein Saegeschnitt. Historisch sind es gebrochene, schraege Enden.
  for (const [ringIndex, richtung] of [[0, -1], [ringZahl - 1, 1]]) {
    const ring = ringe[ringIndex];
    const mitte = ring.reduce((sum, punkt) => ({ x: sum.x + punkt.x / ring.length, y: sum.y + punkt.y / ring.length, z: sum.z + punkt.z / ring.length }), { x: 0, y: 0, z: 0 });
    // Ein gespaltenes Ende bricht ab, es laeuft nicht spitz zu. Der Versatz
    // der Kappenmitte bleibt darum klein - eine schraege Bruchflaeche, kein Federkiel.
    const kipp = (hash01((teil.seed || 1) * 89 + ringIndex * 7) - 0.45) * teil.breiteM * 0.09;
    const spitze = {
      x: mitte.x + rahmen.vorwaerts.x * kipp * richtung,
      y: mitte.y + rahmen.vorwaerts.y * kipp * richtung,
      z: mitte.z + rahmen.vorwaerts.z * kipp * richtung
    };
    for (let seite = 0; seite < profil.length; seite += 1) {
      const naechste = (seite + 1) % profil.length;
      if (richtung > 0) writer.addTriangle(ring[naechste], spitze, ring[seite], endFarbe, [uMeter[seite + 1], 0], [0, 0.02], [uMeter[seite], 0]);
      else writer.addTriangle(ring[seite], spitze, ring[naechste], endFarbe, [uMeter[seite], 0], [0, 0.02], [uMeter[seite + 1], 0]);
      dreiecke += 1;
    }
  }
  return dreiecke;
}

// Feldstein unter der Ecke: unregelmaessige flache Platte, keine Kiste. Braucht
// die Ecke mehr Hoehe, als ein Stein hergibt, werden es MEHRERE Lagen - genau so
// wird auf dem Feld ausgeglichen. Ein 30-cm-Monolith waere ein Fundament, und ein
// Fundament hat der Wurmzaun gerade nicht.
const STEIN_LAGE_MAX_M = 0.115;

function emitStein(THREE, writer, stein, farbe) {
  const lagen = Math.max(1, Math.ceil(stein.hoeheM / STEIN_LAGE_MAX_M));
  const lagenHoehe = stein.hoeheM / lagen;
  const seiten = 7;
  let dreiecke = 0;
  for (let lage = 0; lage < lagen; lage += 1) {
    const streuung = hash01(stein.x * 91 + stein.z * 37 + lage * 53);
    const drehung = stein.drehung + (streuung - 0.5) * 1.4;
    const cos = Math.cos(drehung), sin = Math.sin(drehung);
    // Obere Lagen werden kleiner - der grosse Stein liegt unten.
    const groesse = 1 - lage * 0.13;
    const versatzX = (hash01(stein.x * 17 + lage * 29) - 0.5) * stein.breiteM * 0.18;
    const versatzZ = (hash01(stein.z * 23 + lage * 31) - 0.5) * stein.tiefeM * 0.18;
    const untenY = stein.grundY + lagenHoehe * lage - (lage === 0 ? 0.06 : 0.006);
    const obenY = stein.grundY + lagenHoehe * (lage + 1);
    const ring = anteil => Array.from({ length: seiten }, (_, index) => {
      const winkel = (index / seiten) * Math.PI * 2;
      const rauheit = 0.7 + hash01(stein.x * 13 + stein.z * 7 + index * 19 + lage * 41) * 0.58;
      const u = Math.cos(winkel) * stein.breiteM * 0.5 * rauheit * anteil * groesse;
      const v = Math.sin(winkel) * stein.tiefeM * 0.5 * rauheit * anteil * groesse;
      return { x: stein.x + versatzX + u * cos - v * sin, y: 0, z: stein.z + versatzZ + u * sin + v * cos };
    });
    const unten = ring(1).map(punkt => ({ ...punkt, y: untenY }));
    const oben = ring(0.88).map(punkt => ({ ...punkt, y: obenY }));
    const lagenFarbe = farbe.clone().offsetHSL(0, 0, (streuung - 0.5) * 0.14);
    for (let seite = 0; seite < seiten; seite += 1) {
      const naechste = (seite + 1) % seiten;
      writer.addQuad(unten[seite], oben[seite], oben[naechste], unten[naechste],
        lagenFarbe.clone().offsetHSL(0, 0, (hash01(seite * 31 + stein.x + lage) - 0.5) * 0.1));
      dreiecke += 2;
    }
    const mitte = { x: stein.x + versatzX, y: obenY, z: stein.z + versatzZ };
    for (let seite = 0; seite < seiten; seite += 1) {
      writer.addTriangle(mitte, oben[(seite + 1) % seiten], oben[seite], lagenFarbe.clone().offsetHSL(0, 0, 0.07));
      dreiecke += 1;
    }
    const fussMitte = { x: stein.x + versatzX, y: untenY, z: stein.z + versatzZ };
    for (let seite = 0; seite < seiten; seite += 1) {
      writer.addTriangle(fussMitte, unten[seite], unten[(seite + 1) % seiten], lagenFarbe);
      dreiecke += 1;
    }
  }
  return dreiecke;
}

// Material-independent copy of the ACTUAL emitted surfaces. Connection planning
// and independent mesh checks can use these, including taper, twist and caps.
// No nominal bounding capsule and no second approximation of the wood profile.
export function bauteilOberflaeche(teil, typ = 'riegel') {
  const triangles = [];
  const neutral = { clone() { return this; }, offsetHSL() { return this; } };
  const endNeutral = { endGrain:true, clone(){return this;},offsetHSL(){return this;} };
  const writer = {
    addTriangle(a, b, c, color, uvA = [0, 0], uvB = [0, 0], uvC = [0, 0]) {
      triangles.push({ points: [a, b, c].map(p => ({ ...p })), uv: [uvA, uvB, uvC],endGrain:!!color?.endGrain });
    },
    addQuad(a, b, c, d, color, ua, ub, uc, ud) {
      this.addTriangle(a, b, c, color, ua, ub, uc);
      this.addTriangle(a, c, d, color, ua, uc, ud);
    }
  };
  if (typ === 'stein') emitStein(null, writer, teil, neutral);
  
  else emitSweep(null, writer, teil, neutral, endNeutral);
  return triangles;
}
