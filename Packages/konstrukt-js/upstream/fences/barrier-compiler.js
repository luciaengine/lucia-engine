// Terrain-aware timber bays and clipped living hedges.
import { createArcTable, resamplePolyline, sampleArc, tangentArc } from '../timber/path-layout.js';
import { threshold } from '../apertures.js';
// Bauteil-Primitive. Siehe holzbau.js - ein Bauteil wird durch seine ACHSE gesetzt.
import { balken as holzBalken, stiel as holzStiel } from '../timber/holzbau.js';
// Die Liste der Zaunarten liegt an EINER Stelle. Hier stand sie als viertes Literal -
// und ein Literal, das eine neue Art vergisst, faellt still auf 'latte' zurueck.
const FENCE_TYPES = ['latte', 'staket', 'sichtschutz', 'koppel', 'seil', 'kreuz', 'querstab'];
import { setzeHolzUv, setzeWeltUv } from '../timber/uv-weltmass.js';
import { createFenceConstructionPlan } from './fence-construction-plan.js';

const hash01 = seed => {
  const wert = Math.sin(seed * 12.9898 + 78.233) * 43758.5453123;
  return wert - Math.floor(wert);
};

// Dieselben artspezifischen Ausgangswerte wie im PBR-Manifest. Der Compiler
// kennt damit die Wuchsgrammatik; das Materialmodul besitzt nur die Texturen.
// Materialwahl ist also nicht länger ein bloßer Farbwechsel.
export const HEDGE_SPECIES_PRESETS = Object.freeze({
  hornbeam: Object.freeze({ label: 'Hornbuche', leafScaleM: 0.085, growth: 0.56, trim: 0.48, crownRoundness: 0.52, sprayBias: 0.20, tint: [0.98, 1.00, 0.95] }),
  yew: Object.freeze({ label: 'Eibe', leafScaleM: 0.045, growth: 0.34, trim: 0.76, crownRoundness: 0.34, sprayBias: 0.88, tint: [0.90, 0.98, 0.93] }),
  boxwood: Object.freeze({ label: 'Buchsbaum', leafScaleM: 0.032, growth: 0.20, trim: 0.90, crownRoundness: 0.68, sprayBias: 0.08, tint: [0.96, 1.00, 0.94] }),
  'cherry-laurel': Object.freeze({ label: 'Kirschlorbeer', leafScaleM: 0.145, growth: 0.68, trim: 0.38, crownRoundness: 0.58, sprayBias: 0.34, tint: [0.98, 1.00, 0.98] })
});

// Gitterrauschen mit weicher Interpolation. Braucht es, weil Zufall PRO ECKE keine
// Silhouette macht, sondern Salz und Pfeffer: benachbarte Ecken springen unabhaengig
// voneinander, das Auge liest Rauschen statt Form. Ein Gitterrauschen ist zwischen den
// Stuetzstellen stetig - benachbarte Ecken wandern gemeinsam, und daraus werden Ballen.
const glaetten = t => t * t * (3 - 2 * t);

function wert3d(x, y, z, seed) {
  const gx = Math.floor(x);
  const gy = Math.floor(y);
  const gz = Math.floor(z);
  const fx = glaetten(x - gx);
  const fy = glaetten(y - gy);
  const fz = glaetten(z - gz);
  const ecke = (ix, iy, iz) => hash01(seed * 97.13 + ix * 157.31 + iy * 311.7 + iz * 74.7);
  const misch = (a, b, t) => a + (b - a) * t;
  const x00 = misch(ecke(gx, gy, gz), ecke(gx + 1, gy, gz), fx);
  const x10 = misch(ecke(gx, gy + 1, gz), ecke(gx + 1, gy + 1, gz), fx);
  const x01 = misch(ecke(gx, gy, gz + 1), ecke(gx + 1, gy, gz + 1), fx);
  const x11 = misch(ecke(gx, gy + 1, gz + 1), ecke(gx + 1, gy + 1, gz + 1), fx);
  return misch(misch(x00, x10, fy), misch(x01, x11, fy), fz);
}

// Zwei Oktaven: grosse Ballen, feinere Zweigenden darauf. Mittelwertfrei, damit die
// Hecke im Mittel ihre eingestellte Groesse behaelt statt zu wachsen.
function knollen(x, y, z, seed) {
  const roh = (wert3d(x, y, z, seed) - 0.5) * 0.68
    + (wert3d(x * 2.9, y * 2.9, z * 2.9, seed + 41) - 0.5) * 0.32;
  // Die weiche Interpolation zieht das Rauschen stark zur Mitte: roh bleibt in der
  // Praxis unter einem Drittel des nominellen Bereichs. Ohne diese Verstaerkung waere
  // die Staerke weiter unten eine Zahl, die nicht das bedeutet, was sie sagt - und
  // genau daran hat man bei der Kronentiefe schon einmal danebengegriffen.
  return Math.max(-0.5, Math.min(0.5, roh * 2.2));
}

const finite = (wert, ersatz) => (Number.isFinite(Number(wert)) ? Number(wert) : ersatz);

// #rrggbb oder 0xrrggbb zu linearen Anteilen. Ohne Angabe Weiss - dann faellt es auf die
// Materialfarbe zurueck und faellt wenigstens auf.
export function farbeZuTeilen(wert, ersatz = [1, 1, 1]) {
  if (typeof wert === 'number' && Number.isFinite(wert)) {
    return [((wert >> 16) & 255) / 255, ((wert >> 8) & 255) / 255, (wert & 255) / 255];
  }
  const text = String(wert || '');
  const treffer = /^#?([0-9a-f]{6})$/i.exec(text);
  if (!treffer) return ersatz;
  const zahl = parseInt(treffer[1], 16);
  return [((zahl >> 16) & 255) / 255, ((zahl >> 8) & 255) / 255, (zahl & 255) / 255];
}

// Der Faktor, mit dem die eingebauten Streuungswerte skaliert werden. 8 Grad ist die
// Vorgabe beider Sperrenprofile, dort ist er also genau 1 - das heutige Aussehen bleibt
// bei unveraenderter Einstellung erhalten.
function streuungsFaktor(plan) {
  return Math.max(0, Math.min(2.5, finite(plan?.settings?.hueVariationDeg, 8) / 8));
}

function faerbe(THREE, geometry, teile, streuung = 0, seed = 1) {
  const anzahl = geometry.attributes.position.count;
  const farben = new Float32Array(anzahl * 3);
  for (let index = 0; index < anzahl; index += 1) {
    const schimmer = streuung > 0 ? 1 + (hash01(seed + index * 0.37) - 0.5) * 2 * streuung : 1;
    farben[index * 3] = Math.max(0, Math.min(1, teile[0] * schimmer));
    farben[index * 3 + 1] = Math.max(0, Math.min(1, teile[1] * schimmer));
    farben[index * 3 + 2] = Math.max(0, Math.min(1, teile[2] * schimmer));
  }
  geometry.setAttribute('color', new THREE.BufferAttribute(farben, 3));
  return geometry;
}

// Gelaendehoehe an einer STELLE, nicht an einem Bogenanteil.
//
// Das Stuetzprofil gehoert zu plan.compilerReadyPoints. Der Zaun laeuft dagegen ueber
// eine neu abgetastete Linie (resamplePolyline) und die winkelgerasterten adapted.points -
// drei verschiedene Parametrisierungen derselben Linie. Wer sie ueber den Bogenanteil
// verknuepft, greift bei jeder Rasterung woanders hin: gemessen standen am Hang die
// Latten in der Luft, weil ihr Fusspunkt aus dem falschen Abschnitt kam.
//
// Deshalb wird nach LAGE gesucht - der naechste Stuetzpunkt zur tatsaechlichen Position.
// Das ist unabhaengig davon, wie dicht die jeweilige Linie abgetastet ist.
// Wo der FUSS eines Bauteils aufsetzt.
//
// Normalerweise dasselbe wie die Stuetzlinie. Beim Gelaender nicht: dessen Stuetzlinie ist
// die GEGLAETTETE Oberkante des Belags - ein Handlauf folgt der Steigung und springt
// nicht mit jeder Stufe. Der Fuss eines Stabes muss aber auf dem TRITT stehen, auf dem er
// sitzt, sonst schwebt er eine halbe Steigung darueber. Gemessen an einer Treppe: 9 cm.
//
// Liegt kein eigenes Fussprofil vor, ist das hier die Stuetzlinie - fuer jeden
// freistehenden Zaun bleibt also alles wie bisher.
function fussAtPoint(plan, punkt) {
  if (!plan.fussProfile?.length) return supportAtPoint(plan, punkt);
  return supportAtPoint({ ...plan, supportProfile: plan.fussProfile }, punkt);
}

function supportAtPoint(plan, punkt) {
  if (plan.heightAt) return plan.heightAt(punkt.x, punkt.z);
  const profil = plan.supportProfile || [];
  const stuetzpunkte = plan.compilerReadyPoints || plan.adapted?.points || plan.points || [];
  if (!profil.length) return finite(plan.startY, 0);
  if (profil.length === 1 || stuetzpunkte.length !== profil.length) return finite(profil[0], 0);

  let bester = 0;
  let besteDistanz = Infinity;
  for (let index = 0; index < stuetzpunkte.length; index += 1) {
    const distanz = (stuetzpunkte[index].x - punkt.x) ** 2 + (stuetzpunkte[index].z - punkt.z) ** 2;
    if (distanz < besteDistanz) { besteDistanz = distanz; bester = index; }
  }
  // Zwischen den beiden naechsten Stuetzpunkten interpolieren, damit keine Stufen
  // entstehen.
  const nachbar = bester === 0 ? 1
    : bester === stuetzpunkte.length - 1 ? stuetzpunkte.length - 2
    : ((stuetzpunkte[bester - 1].x - punkt.x) ** 2 + (stuetzpunkte[bester - 1].z - punkt.z) ** 2)
      < ((stuetzpunkte[bester + 1].x - punkt.x) ** 2 + (stuetzpunkte[bester + 1].z - punkt.z) ** 2)
      ? bester - 1 : bester + 1;
  const a = stuetzpunkte[bester];
  const b = stuetzpunkte[nachbar];
  const dx = b.x - a.x;
  const dz = b.z - a.z;
  const laengeQuadrat = dx * dx + dz * dz;
  if (!(laengeQuadrat > 1e-9)) return finite(profil[bester], 0);
  const anteil = Math.max(0, Math.min(1, ((punkt.x - a.x) * dx + (punkt.z - a.z) * dz) / laengeQuadrat));
  return finite(profil[bester], 0) * (1 - anteil) + finite(profil[nachbar], 0) * anteil;
}

// --- Zaun ---------------------------------------------------------------------------
export function compileFence(THREE, plan) {
  const construction = createFenceConstructionPlan(plan, {
    supportAtPoint: point => supportAtPoint(plan, point),
    fenceTypes: FENCE_TYPES
  });
  if (!construction) return null;
  const punkte = construction.points;
  const tabelle = construction.arcTable;
  const gesamt = construction.totalLength;
  const hoehe = construction.height;
  const pfostenStaerke = construction.postStrength;
  const fundament = construction.foundationDepth;
  // Zaunart. Sie setzt die Bestueckung, nicht die Mechanik - Pfostenraster, Gefaelle und
  // senkrechte Fuellung bleiben in allen Arten gleich.
  //
  //   latte        Lattenzaun: senkrechte Latten mit Abstand, gerader Kopf
  //   staket       Staketenzaun: schmaler, dichter, mit angespitztem Kopf
  //   sichtschutz  waagerechte Bohlen ohne Luecke
  //   koppel       nur Pfosten und Riegel
  //   seil         Pfosten mit durchhaengenden Seilen - der Klassiker am Weg entlang
  //   kreuz        Andreaskreuz im Feld, wie am Wildzaun oder an einer Balustrade
  //   querstab     enge waagerechte Staebe - modernes Gelaender, quer statt senkrecht
  //
  // Die drei neuen sind zuerst als GELAENDER gedacht (railing.js reicht dieselbe
  // Zaunart durch), taugen aber genauso als freistehender Zaun. Deshalb stehen sie hier
  // und nicht in einer eigenen Gelaenderliste - eine neue Art ist damit ueberall neu.
  const zaunart = construction.fenceType;
  // Lattenabstand 0 heisst: keine Latten, nur Pfosten und Riegel (Koppelzaun).
  const lattenAbstand = construction.picketGap;
  const lattenBreite = construction.picketWidth;
  const seed = construction.seed;
  const riegelZahl = construction.railCount;
  const holz = farbeZuTeilen(plan.settings.color, [0.647, 0.522, 0.310]);
  const pfostenFarbe = holz.map(teil => teil * 0.82);
  const riegelFarbe = holz.map(teil => teil * 0.94);

  // Der Abstand wird auf die Laenge GERASTERT: lieber alle Felder gleich breit als ein
  // Reststueck am Ende. Genau daran erkennt man einen gebauten Zaun.
  //
  // ECKEN sind dabei gesetzt. Ein Zaun, der um eine Ecke laeuft, hat dort einen Pfosten -
  // immer. Ohne diese Regel spannte ein Feld quer ueber die Ecke, der gerade Riegel
  // schnitt sie ab, und an beiden Seiten klaffte eine Luecke. Genau so gemeldet.
  // TORE. Sie sind Feldgrenzen wie Ecken - an beiden Seiten steht ein Pfosten, und das
  // Feld dazwischen bleibt leer.
  //
  // Bewusst dieselbe Datenform wie beim Mauerdurchgang (`overrides.openings` mit `atM`
  // und `widthM`): ein Tor IST ein Durchgang, nur in einem anderen Bauteil. Zwei
  // Schreibweisen fuer dieselbe Sache waeren zwei Stellen zum Pflegen.
  const tore = construction.gates.map(gate => ({
    ...gate,
    mitte: gate.center,
    breite: gate.width,
    von: gate.from,
    bis: gate.to
  }));
  const pfostenStationen = construction.postStations;
  const felder = pfostenStationen.length - 1;
  const abstand = construction.postSpacing;
  const imTor = station => tore.some(tor => station > tor.von + 1e-6 && station < tor.bis - 1e-6);

  const teile = [];
  let dreiecke = 0;
  // Was WO gebaut wurde, Bauteil fuer Bauteil.
  //
  // Nur zum Nachmessen - die Geometrie aendert es nicht. Ohne diese Liste laesst sich am
  // fertigen Zaun nicht mehr unterscheiden, ob ein Stueck eine Latte, ein Riegel oder ein
  // Pfosten ist: alles ist ein Vertexhaufen. Genau daran sind mehrere Messungen
  // gescheitert - zwei uebereinanderliegende Riegel sehen im Raster aus wie eine Latte,
  // die 26 cm ueber dem Boden endet, und man jagt einen Fehler, den es nicht gibt.
  const bauteile = [];
  const streuungsGrad = streuungsFaktor(plan);
  const stelleHin = (geometry, farbe, streuung = 0.05, art = 'sonstiges', achse = null) => {
    faerbe(THREE, geometry, farbe, streuung * streuungsGrad, seed + teile.length);
    // Weltmetrische UVs - siehe uv-weltmass.js. Ohne sie gibt es beim Zaun keine Flaeche,
    // auf die ein PBR-Material gehoert.
    if (art === 'seil') {
      const uv = geometry.attributes.uv;
      for (let i = 0; i < uv.count; i++) uv.setXY(i, uv.getX(i) * achse.laenge, uv.getY(i) * Math.PI * achse.breite);
    } else if (achse?.von && achse?.bis) setzeHolzUv(THREE, geometry, achse.von, achse.bis);
    else setzeWeltUv(THREE, geometry);
    const triangleStart = dreiecke;
    const triangleCount = (geometry.index ? geometry.index.count : geometry.attributes.position.count) / 3;
    dreiecke += triangleCount;
    geometry.computeBoundingBox();
    const box = geometry.boundingBox;
    // WO das Bauteil am hoechsten ist, nicht nur WIE hoch.
    //
    // Ein Kasten hat keine Richtung in seiner Bounding Box - ein Riegel, der gegen den
    // Hang ansteigt, misst sich genauso wie einer, der mit ihm faellt. Genau dieser
    // Vorzeichenfehler ist monatelang durch jede Messung gekommen und erst im Bild
    // aufgefallen. Die Lage des hoechsten Punktes macht ihn pruefbar.
    const stelle = geometry.attributes.position;
    let hochX = box.max.x;
    let hochZ = box.max.z;
    let hoechste = -Infinity;
    for (let index = 0; index < stelle.count; index += 1) {
      if (stelle.getY(index) <= hoechste) continue;
      hoechste = stelle.getY(index);
      hochX = stelle.getX(index);
      hochZ = stelle.getZ(index);
    }
    bauteile.push({
      id: art + '-' + bauteile.length,
      art,
      triangleStart,
      triangleCount,
      // Die ACHSE, wenn das Bauteil ueber ein Primitiv aus holzbau.js gesetzt wurde.
      // Ohne sie kann der Konstruktionsvertrag nur die Huelle pruefen - und eine Huelle
      // hat keine Richtung.
      ...(achse ? { von: achse.von, bis: achse.bis, laenge: achse.laenge, breite: achse.breite, hoehe: achse.hoehe } : {}),
      x: (box.min.x + box.max.x) * 0.5,
      z: (box.min.z + box.max.z) * 0.5,
      untenY: box.min.y,
      obenY: box.max.y,
      hochX,
      hochZ,
      spanneX: box.max.x - box.min.x,
      spanneZ: box.max.z - box.min.z
    });
    teile.push(geometry);
  };

  // Ein fertiges Primitiv einhaengen - es bringt seine Achse gleich mit.
  const setze = (gebaut, farbe, streuMass = 0.05) => {
    if (!gebaut) return;
    stelleHin(gebaut.geometry, farbe, streuMass, gebaut.bauteil.art, gebaut.bauteil);
  };

  // --- Pfosten mit Kopf ---------------------------------------------------------------
  for (const station of plan.closed ? pfostenStationen.slice(0, -1) : pfostenStationen) {
    const punkt = sampleArc(tabelle, station);
    const tangente = tangentArc(tabelle, station);
    const gierung = Math.atan2(tangente.x, tangente.z);
    const oben = supportAtPoint(plan, punkt);
    // Ein Torpfosten traegt das Tor und steht frei - er ist staerker und hoeher als ein
    // Feldpfosten. Genau daran erkennt man ein Tor auch ohne Torfluegel.
    const amTor = tore.some(tor => Math.abs(station - tor.von) < 1e-6 || Math.abs(station - tor.bis) < 1e-6);
    const staerke = amTor ? pfostenStaerke * 1.4 : pfostenStaerke;
    const pfostenHoehe = amTor ? hoehe * 1.12 : hoehe;

    // Der Kopf sitzt auf der Stuetzlinie, der Fuss auf dem, worauf er wirklich steht.
    // Am Gelaender einer Treppe faellt beides auseinander: die Stuetzlinie ist die
    // geglaettete Steigungslinie, der Pfosten steht auf einem Tritt darunter. Ohne diese
    // Verlaengerung endet er in der Luft.
    const pfostenUnten = Math.min(oben, fussAtPoint(plan, punkt)) - fundament;
    setze(holzStiel(THREE, {
      fuss: { x: punkt.x, y: pfostenUnten, z: punkt.z },
      kopf: { x: punkt.x, y: oben + pfostenHoehe, z: punkt.z },
      staerke,
      gierung,
      art: 'pfosten'
    }), pfostenFarbe, 0.05);

    // Ein abgeschraegter Kopf. Ohne ihn endet der Pfosten als nackter Klotz, und genau
    // das war die Beanstandung: der Zaun sah gebaut aus wie ein Palettenstapel.
    const kopf = new THREE.CylinderGeometry(staerke * 0.42, staerke * 0.78, staerke * 0.55, 4).toNonIndexed();
    kopf.computeVertexNormals();
    kopf.rotateY(gierung + Math.PI / 4);
    kopf.translate(punkt.x, oben + pfostenHoehe + staerke * 0.27, punkt.z);
    stelleHin(kopf, pfostenFarbe.map(teil => teil * 0.9), 0.05, 'pfostenkopf');
  }

  // --- Riegel und Latten je Feld ------------------------------------------------------
  //
  // Waagerechte Bauteile folgen dem BOGEN, nicht einer Geraden durch die Feldmitte.
  //
  // Vorher war jeder Riegel EIN Kasten von Bogenlaenge, gedreht nach der Tangente in der
  // Feldmitte und dorthin geschoben. Auf einer Geraden stimmt das; in jeder Kurve sind
  // Sehne und Bogen verschieden lang, der Kasten endet innerhalb der Pfosten, und an
  // jedem Pfosten klafft eine Luecke. Ueber eine Ecke gelegt schnitt er sie ab. Genau
  // diese Luecken waren gemeldet.
  //
  // Jetzt wird jedes waagerechte Bauteil in Stuecke von hoechstens 0,35 m zerlegt, und
  // jedes Stueck spannt von Bogenpunkt zu Bogenpunkt.
  for (let feld = 0; feld < felder; feld += 1) {
    const von = pfostenStationen[feld];
    const bis = pfostenStationen[feld + 1];
    const feldLaenge = bis - von;
    if (!(feldLaenge > 1e-6)) continue;
    // Im Tor bleibt das Feld leer - kein Riegel, keine Latte. Der Durchgang ist das,
    // was NICHT gebaut wird.
    if (imTor((von + bis) * 0.5)) continue;
    const punktVon = sampleArc(tabelle, von);
    const punktBis = sampleArc(tabelle, bis);
    const obenVon = supportAtPoint(plan, punktVon);
    const obenBis = supportAtPoint(plan, punktBis);

    // Ein waagerechtes Band auf einer relativen Hoehe, dem Bogen folgend.
    const legeBand = (anteil, dicke, tiefe, farbe, streuMass, bandArt = 'riegel') => {
      // EIN Brett von Pfosten zu Pfosten. Nicht ein Dutzend Stueckchen.
      //
      // Vorher wurde jedes waagerechte Bauteil in Stuecke von hoechstens 0,35 m zerlegt,
      // damit es dem Bogen folgt. Auf der Geraden faellt das nicht auf; am Hang und in
      // der Kurve bekommt jedes Stueck seine eigene Neigung, und aus dem Riegel wird eine
      // Reihe kurzer, gegeneinander verkanteter Bretter. Der Nutzer hat es auf den Punkt
      // gebracht: dort haette man in Wirklichkeit ebensolche langen Latten wie auf dem
      // ebenen Stueck, nicht Dutzende kleine.
      //
      // Ein Riegel ist gesaegtes Holz - er ist gerade. Er spannt als EIN Kasten von
      // Pfosten zu Pfosten, auf der SEHNE. Dass er dabei in der Kurve leicht innerhalb des
      // Bogens verlaeuft, ist genau das, was ein echtes Brett auch tut; und weil das
      // Pfostenraster sich am Hang von selbst verdichtet (siehe verdichteAmHang), bleiben
      // die Felder kurz genug, dass die Abweichung nicht auffaellt.
      const pa = sampleArc(tabelle, von);
      const pb = sampleArc(tabelle, bis);
      const dx = pb.x - pa.x;
      const dz = pb.z - pa.z;
      const sehne = Math.hypot(dx, dz);
      if (!(sehne > 1e-6)) return;
      // Bis in die Pfosten hinein, nicht bis an sie heran: eine sichtbare Fuge an jedem
      // Pfosten war der Fehler, gegen den die Stueckelung einmal eingefuehrt wurde.
      const steigung = obenBis - obenVon;
      // Die Laenge misst auf der GENEIGTEN Achse, nicht in der Draufsicht - sonst bliebe
      // an jedem Pfosten eine Fuge, die mit der Hangneigung waechst.
      const achsLaenge = Math.hypot(sehne, steigung);
      const laenge = Math.max(0.02, achsLaenge - pfostenStaerke * 0.2);
      // Die beiden Enden der Achse. Alles Weitere macht `balken` - dort gibt es keine
      // Drehung, die man verwechseln koennte.
      const kuerzung = (achsLaenge - laenge) * 0.5;
      const anteilAmEnde = achsLaenge > 1e-6 ? kuerzung / achsLaenge : 0;
      const mitteY = (obenVon + obenBis) * 0.5 + hoehe * anteil;
      const halbeAchse = { x: dx * 0.5, y: steigung * 0.5, z: dz * 0.5 };
      const gekuerzt = 1 - 2 * anteilAmEnde;
      const mitteX = (pa.x + pb.x) * 0.5;
      const mitteZ = (pa.z + pb.z) * 0.5;
      setze(holzBalken(THREE, {
        von: { x: mitteX - halbeAchse.x * gekuerzt, y: mitteY - halbeAchse.y * gekuerzt, z: mitteZ - halbeAchse.z * gekuerzt },
        bis: { x: mitteX + halbeAchse.x * gekuerzt, y: mitteY + halbeAchse.y * gekuerzt, z: mitteZ + halbeAchse.z * gekuerzt },
        breite: tiefe,
        hoehe: dicke,
        art: bandArt
      }), farbe, streuMass);
    };

    for (let riegel = 0; riegel < riegelZahl; riegel += 1) {
      const anteil = riegelZahl === 1 ? 0.62 : 0.26 + (riegel / Math.max(1, riegelZahl - 1)) * 0.56;
      legeBand(anteil, pfostenStaerke * 0.5, pfostenStaerke * 0.62, riegelFarbe, 0.05);
    }

    // --- Seil ---------------------------------------------------------------------
    //
    // Ein Seil haengt durch. Die Kettenlinie waere hier Ziererei - eine Parabel sieht auf
    // zwei Metern genauso aus und kostet nichts. Der Durchhang wird an der Feldlaenge
    // gemessen, damit ein kurzes Feld nicht dieselbe Bauchung bekommt wie ein langes.
    if (zaunart === 'seil') {
      const seilStaerke = Math.max(0.012, Math.min(0.05, lattenBreite * 0.42));
      const seilZahl = Math.max(1, Math.min(4, Math.round(finite(plan.settings.railCount, 2))));
      const durchhang = Math.min(0.22, feldLaenge * 0.055);
      for (let seil = 0; seil < seilZahl; seil += 1) {
        const anteil = seilZahl === 1 ? 0.72 : 0.3 + (seil / Math.max(1, seilZahl - 1)) * 0.52;
        const start = new THREE.Vector3(punktVon.x, obenVon + hoehe * anteil, punktVon.z);
        const end = new THREE.Vector3(punktBis.x, obenBis + hoehe * anteil, punktBis.z);
        const control = start.clone().lerp(end, .5);
        control.y -= 2 * Math.min(durchhang, hoehe * anteil * .65);
        const rope = new THREE.QuadraticBezierCurve3(start, control, end);
        const tube = new THREE.TubeGeometry(rope, Math.max(6, Math.ceil(feldLaenge / .2)), seilStaerke * .5, 6);
        stelleHin(tube, riegelFarbe, .05, 'seil', { von: start, bis: end, laenge: rope.getLength(), breite: seilStaerke, hoehe: seilStaerke });
      }
      continue;
    }

    // --- Andreaskreuz -----------------------------------------------------------------
    //
    // Zwei Diagonalen von Pfostenfuss zu Pfostenkopf. Sie liegen in der Zaunebene, nicht
    // quer dazu - deshalb dieselbe Basisrechnung wie beim Riegel.
    if (zaunart === 'kreuz') {
      const strebe = Math.max(0.03, Math.min(0.12, lattenBreite * 0.8));
      const pa = sampleArc(tabelle, von);
      const pb = sampleArc(tabelle, bis);
      const dx = pb.x - pa.x;
      const dz = pb.z - pa.z;
      const sehne = Math.hypot(dx, dz);
      if (sehne > 1e-6) {
        for (const richtung of [1, -1]) {
          // One diagonal on each face, let into the posts.
          const offset = richtung * (pfostenStaerke * .31 + strebe * .35 - .003);
          const endpoint = (p, y) => ({
            x: p.x - dz / sehne * offset, y, z: p.z + dx / sehne * offset
          });
          setze(holzBalken(THREE, {
            von: endpoint(pa, obenVon + hoehe * (richtung > 0 ? .08 : .92)),
            bis: endpoint(pb, obenBis + hoehe * (richtung > 0 ? .92 : .08)),
            breite: strebe * .7, hoehe: strebe, art: 'kreuzstrebe'
          }), holz, .07);
        }
      }
      continue;
    }

    // Koppel und Querstab sind mit ihren Riegeln fertig.
    if (zaunart === 'koppel' || zaunart === 'querstab') continue;

    if (zaunart === 'sichtschutz') {
      // Waagerechte Bohlen, dicht an dicht. Sie folgen dem Gefaelle wie die Riegel -
      // ein Sichtschutz wird am Hang schraeg gesetzt, sonst klafft er unten auf.
      const bohlenHoehe = Math.max(0.08, Math.min(0.3, lattenBreite * 1.9));
      const bohlenTiefe = Math.max(0.018, pfostenStaerke * 0.42);
      const anzahlBohlen = Math.max(2, Math.floor((hoehe * 0.94) / (bohlenHoehe + 0.008)));
      const teilungBohlen = (hoehe * 0.94) / anzahlBohlen;
      for (let bohle = 0; bohle < anzahlBohlen; bohle += 1) {
        legeBand((bohle + 0.5) * teilungBohlen / hoehe, bohlenHoehe, bohlenTiefe, holz, 0.07, 'bohle');
      }
      continue;
    }

    if (lattenAbstand <= 0.001 || lattenBreite <= 0.001) continue;
    // Each bay is a straight span between its posts. Following the source
    // curve here would leave pickets hanging clear of the straight rails.
    const deltaX = punktBis.x - punktVon.x, deltaZ = punktBis.z - punktVon.z;
    const chord = Math.hypot(deltaX, deltaZ);
    const laenge = chord - pfostenStaerke * 1.32;
    if (laenge < lattenBreite) continue;
    const lattenZahl = Math.max(1, Math.floor((laenge + lattenAbstand) / (lattenBreite + lattenAbstand)));
    const pitch = laenge / lattenZahl;
    const lattenHoehe = hoehe * 0.92;
    const lattenTiefe = Math.max(0.018, pfostenStaerke * 0.34);
    const offset = pfostenStaerke * .31 + lattenTiefe * .5 - .002;
    const gierung = Math.atan2(deltaX, deltaZ);
    for (let latte = 0; latte < lattenZahl; latte += 1) {
      const anteil = ((chord - laenge) * .5 + (latte + .5) * pitch) / chord;
      const punkt = {
        x: punktVon.x + deltaX * anteil - deltaZ * offset / chord,
        z: punktVon.z + deltaZ * anteil + deltaX * offset / chord
      };
      const fuss = fussAtPoint(plan, punkt);
      // So wird ein Zaun gebaut: die OBERKANTE laeuft gerade von Pfosten zu Pfosten, die
      // Latte wird unten auf den Boden abgelaengt.
      //
      // Beide anderen Varianten sind ausprobiert und schlechter. Kopf UND Fuss aus der
      // Sehne: die Latte steht ueber einer Bodenwelle in der Luft oder steckt darin.
      // Kopf UND Fuss aus dem Boden: die Oberkante wackelt mit jeder Unebenheit, und
      // Riegel und Lattenkoepfe laufen auseinander. Nur die Mischung ergibt das Bild
      // eines gebauten Zauns - und die Latten haben dann von Haus aus verschiedene
      // Laengen, genau wie am echten Hang.
      const grund = obenVon + (obenBis - obenVon) * anteil;
      const streuung = 1 + (hash01(seed * 3 + feld * 17 + latte) - 0.5) * 0.05;
      // Die Latten sitzen MITTIG auf der Achse, nicht vorgesetzt.
      //
      // Ein echter Lattenzaun hat sie auf einer Seite - dann sieht die Rueckseite aber nur
      // Riegel und Pfostenruecken, und der Nutzer hat zu Recht gesagt: so etwas muss von
      // BEIDEN Seiten taugen. Mittig gesetzt ist der Zaun spiegelsymmetrisch, und die
      // Riegel verschwinden dahinter.
      // Die Streuung sitzt an der Oberkante - ein Holzzaun ist dort nie auf den
      // Millimeter gleich. Am Fuss waere sie ein Spalt zum Boden.
      const oberkante = grund + lattenHoehe * streuung;
      // Unten etwas eingegraben, damit unter der Latte kein Lichtspalt bleibt.
      const unterkante = Math.min(oberkante - 0.1, plan.heightAt ? fuss + .038 : fuss - .03);
      setze(holzStiel(THREE, {
        fuss: { x: punkt.x, y: unterkante, z: punkt.z },
        kopf: { x: punkt.x, y: oberkante, z: punkt.z },
        staerke: lattenBreite,
        tiefe: lattenTiefe,
        gierung: gierung + Math.PI / 2,
        art: 'latte'
      }), holz, 0.09);

      if (zaunart === 'staket') {
        // Angespitzter Kopf. Ein Staketenzaun ohne Spitzen ist ein duenner Lattenzaun -
        // die Spitze ist das, woran man ihn erkennt.
        const spitze = new THREE.ConeGeometry(lattenBreite * 0.72, lattenBreite * 1.35, 4).toNonIndexed();
        spitze.computeVertexNormals();
        spitze.rotateY(gierung + Math.PI / 4);
        spitze.translate(punkt.x, oberkante + lattenBreite * 0.62, punkt.z);
        stelleHin(spitze, holz, 0.09, 'lattenspitze');
      }
    }
  }

  // --- Torfluegel --------------------------------------------------------------------
  // Der Durchgang und sein Fluegel bleiben getrennte Begriffe. `none` baut weiterhin
  // nur die Oeffnung; `closed` setzt den Fluegel in die Zaunebene; `open` dreht ihn
  // konstruktiv um den linken Torpfosten. So bleibt die Oeffnung editierbar, ohne CSG
  // oder einen zweiten Objektlebenszyklus einzufuehren.
  for (const tor of tore) {
    if (tor.leafMode === 'none') continue;
    const scharnier = sampleArc(tabelle, tor.von);
    const latch = sampleArc(tabelle, tor.bis);
    const chord = Math.hypot(latch.x - scharnier.x, latch.z - scharnier.z);
    const tangente = { x: (latch.x - scharnier.x) / chord, z: (latch.z - scharnier.z) / chord };
    const winkel = tor.leafMode === 'open' ? tor.swingDeg * Math.PI / 180 : 0;
    const richtung = {
      x: tangente.x * Math.cos(winkel) - tangente.z * Math.sin(winkel),
      z: tangente.x * Math.sin(winkel) + tangente.z * Math.cos(winkel)
    };
    const blattBreite = Math.max(0.32, chord - pfostenStaerke * 2.08);
    const blattHoehe = Math.max(0.45, hoehe * 0.84);
    const frei = pfostenStaerke * 1.04;
    const a = { x: scharnier.x + richtung.x * frei, z: scharnier.z + richtung.z * frei };
    const b = { x: a.x + richtung.x * blattBreite, z: a.z + richtung.z * blattBreite };
    const unten = Math.max(fussAtPoint(plan, scharnier), fussAtPoint(plan, b)) + 0.07;
    const rahmen = Math.max(0.045, Math.min(0.09, pfostenStaerke * 0.72));
    for (const punkt of [a, b]) {
      setze(holzStiel(THREE, {
        fuss: { x: punkt.x, y: unten, z: punkt.z },
        kopf: { x: punkt.x, y: unten + blattHoehe, z: punkt.z },
        staerke: rahmen, tiefe: rahmen * 0.72, art: 'torfluegel-stiel'
      }), holz, 0.08);
    }
    for (const anteil of [0.16, 0.82]) {
      setze(holzBalken(THREE, {
        von: { x: a.x, y: unten + blattHoehe * anteil, z: a.z },
        bis: { x: b.x, y: unten + blattHoehe * anteil, z: b.z },
        breite: rahmen * 0.72, hoehe: rahmen, art: 'torfluegel-riegel'
      }), riegelFarbe, 0.07);
    }
    setze(holzBalken(THREE, {
      von: { x: a.x, y: unten + blattHoehe * 0.18, z: a.z },
      bis: { x: b.x, y: unten + blattHoehe * 0.80, z: b.z },
      breite: rahmen * 0.62, hoehe: rahmen * 0.78, art: 'torfluegel-strebe'
    }), holz.map(teil => teil * 0.92), 0.08);
  }

  const geometry = mergeSimple(THREE, teile);
  teile.forEach(teil => teil.dispose());
  return {
    geometry, compiler: 'fence', surfaceKind: 'fence',
    topY: supportAtPoint(plan, punkte[0]) + hoehe,
    baseY: supportAtPoint(plan, punkte[0]) - fundament,
    heightM: hoehe,
    postCount: felder + (plan.closed ? 0 : 1),
    postSpacingM: Number(abstand.toFixed(4)),
    fenceType: zaunart,
    bauteile,
    gates: tore.map(tor => {
      // The closed leaf spans a straight chord even on a curved fence.
      const a = sampleArc(tabelle, tor.von), b = sampleArc(tabelle, tor.bis);
      const p = { x: (a.x + b.x) / 2, z: (a.z + b.z) / 2 };
      return {
        atM: Number(tor.mitte.toFixed(3)), widthM: Number(tor.breite.toFixed(3)),
        leafMode: tor.leafMode, swingDeg: tor.swingDeg,
        ...threshold(p, { x: a.z - b.z, z: b.x - a.x }, fussAtPoint(plan, p))
      };
    }),
    sampleCount: punkte.length,
    triangles: dreiecke
  };
}

// --- Hecke --------------------------------------------------------------------------
export function compileHedge(THREE, plan) {
  const punkte = resamplePolyline(plan.adapted.points, 0.2);
  if (punkte.length < 2) return null;
  const tabelle = createArcTable(punkte);
  const gesamt = tabelle.totalLength;
  if (!(gesamt > 0.2)) return null;

  const hoehe = Math.max(0.25, Math.min(3.0, finite(plan.settings.height, 1.0)));
  const breite = Math.max(0.2, Math.min(1.6, finite(plan.settings.width, 0.6)));
  const speciesId = Object.hasOwn(HEDGE_SPECIES_PRESETS, plan.settings.species)
    ? plan.settings.species
    : 'hornbeam';
  const art = HEDGE_SPECIES_PRESETS[speciesId];
  // Die Regler wirken RELATIV zur Art. So bleibt eine Eibe bei derselben
  // Reglerstellung dichter/ruhiger als Kirschlorbeer, ohne die Bedienung zu
  // verdoppeln.
  const wuchsRegler = Math.max(0, Math.min(1, finite(plan.settings.growth, 0.45)));
  const wuchs = Math.max(0, Math.min(1, art.growth + (wuchsRegler - 0.45) * 0.72));
  // 0 = runde Krone, 1 = Kastenschnitt. Das ist eine ANDERE Frage als der Wuchs: eine
  // Buchshecke kann kastig geschnitten und trotzdem unruhig bewachsen sein, eine
  // Ligusterhecke rund und glatt. Deshalb zwei Regler.
  const schnittRegler = Math.max(0, Math.min(1, finite(plan.settings.trim, 0.35)));
  const schnitt = schnittRegler <= 0.001
    ? 0
    : schnittRegler >= 0.999
      ? 1
      : Math.max(0, Math.min(1, art.trim + (schnittRegler - 0.35) * 0.72));
  const seed = finite(plan.settings.seed, 1);
  // Das PBR-Albedo trägt die Blattfarbe. Vertexfarben modellieren nur
  // Selbstverschattung und eine sehr leichte artspezifische Tönung.
  const benutzerFarbe = farbeZuTeilen(plan.settings.color, [1, 1, 1]);
  const laub = art.tint.map((wert, index) => wert * benutzerFarbe[index]);
  const heckenStreuung = streuungsFaktor(plan);

  // Feiner abgetastet als frueher (0,26 Breiten). Eine unruhige Silhouette braucht
  // Stuetzstellen, sonst schneidet das Gitter die Ballen wieder glatt.
  // Feiner als bisher (0,15 Breiten): die kurzwellige Oktave braucht Stuetzstellen, sonst
  // schneidet das Gitter sie weg und es bleibt bei der glatten Wurst.
  const schritt = Math.max(0.045, Math.min(breite * 0.11, art.leafScaleM * 1.6));
  const low = plan.settings.detail === 'low';
  const anzahl = Math.max(2, Math.ceil(gesamt / (low ? Math.min(.18, schritt * 2.5) : schritt)));

  // Querschnitt als SUPERELLIPSE.
  //
  // Vorher stand hier eine feste Punktliste - eine Form, kein Regler. Mit dem Exponenten
  // laesst sich stufenlos von der runden Krone (2) zum Kastenschnitt (10) fahren, und die
  // Zwischenstufen sind genau die Formen, die man im Garten sieht.
  const exponent = 2 + schnitt * 8;
  const kehrwert = 2 / exponent;
  const ringPunkte = low ? 13 : 23 + Math.round((art.crownRoundness + art.sprayBias) * 4);
  const querschnitt = [];
  for (let i = 0; i < ringPunkte; i += 1) {
    const winkel = Math.PI - (i / (ringPunkte - 1)) * Math.PI;
    const kosinus = Math.cos(winkel);
    const sinus = Math.sin(winkel);
    querschnitt.push({
      quer: Math.sign(kosinus) * Math.pow(Math.abs(kosinus), kehrwert) * 0.5,
      hoch: .12 + .88 * Math.pow(Math.max(0, sinus), kehrwert)
    });
  }
  // Fusspunkte anfuegen, damit die Hecke unten geschlossen auf dem Boden steht.
  querschnitt.unshift({ quer: -0.5, hoch: 0 });
  querschnitt.push({ quer: 0.5, hoch: 0 });
  const proRing = querschnitt.length;

  // Aussennormale JE QUERSCHNITTSPUNKT, in Metern gerechnet.
  //
  // Die Stoerung muss senkrecht auf der Oberflaeche stehen, sonst schiebt sie die Krone
  // beim Kastenschnitt seitlich weg statt sie aufzurauhen. Aus den Nachbarpunkten
  // abgeleitet, damit dieselbe Rechnung fuer jede Schnittform stimmt - von der runden
  // Krone bis zum Kasten.
  const normalen = querschnitt.map((punkt, k) => {
    const vor = querschnitt[Math.max(0, k - 1)];
    const nach = querschnitt[Math.min(proRing - 1, k + 1)];
    const dQuer = (nach.quer - vor.quer) * breite;
    const dHoch = (nach.hoch - vor.hoch) * hoehe;
    const laenge = Math.hypot(dQuer, dHoch) || 1;
    return { quer: -dHoch / laenge, hoch: dQuer / laenge };
  });

  // --- Stationen: der Weg PLUS zwei gewoelbte Enden ------------------------------------
  //
  // Ein Anschnitt am letzten Wegpunkt sieht aus wie mit der Kreissaege abgelaengt - genau
  // das war die Beanstandung. Die frueher hier stehende Loesung (den Querschnitt zum Ende
  // hin schrumpfen) hat das Problem nur verschoben: die Hecke wurde duenner und endete
  // trotzdem in einer Kante.
  //
  // Jetzt laeuft sie ueber ihr Ende HINAUS und schliesst dort in einem Punkt. Die
  // Verjuengung folgt einem Viertelkreis, also woelbt sich das Ende wie eine Kuppel.
  const kappenLaenge = Math.min(breite * (0.46 + art.crownRoundness * 0.22), gesamt * 0.2);
  const kappenRinge = plan.closed ? 0 : 3;
  const stationen = [];
  for (let i = kappenRinge; i >= 1; i -= 1) {
    stationen.push({ station: -(i / kappenRinge) * kappenLaenge, kappe: Math.sqrt(Math.max(0, 1 - (i / kappenRinge) ** 2)) });
  }
  for (let index = 0; index < anzahl + (plan.closed ? 0 : 1); index += 1) {
    stationen.push({ station: (index / anzahl) * gesamt, kappe: 1 });
  }
  for (let i = 1; i <= kappenRinge; i += 1) {
    stationen.push({ station: gesamt + (i / kappenRinge) * kappenLaenge, kappe: Math.sqrt(Math.max(0, 1 - (i / kappenRinge) ** 2)) });
  }

  const positionen = [];
  const farben = [];
  const indizes = [];

  const frequency = value => plan.closed
    ? Math.max(1, Math.round(gesamt * value / (2 * Math.PI))) * 2 * Math.PI / gesamt
    : value;
  for (const eintrag of stationen) {
    eintrag.start = positionen.length / 3;
    // Ueber die Enden hinaus geradlinig weiterlaufen, sonst klemmt sampleArc alles auf
    // den letzten Punkt und die Kuppel entartet zu einer Scheibe.
    const geklemmt = Math.max(0, Math.min(gesamt, eintrag.station));
    const basis = sampleArc(tabelle, geklemmt);
    const tangente = tangentArc(tabelle, geklemmt, Math.max(.18, breite * .45));
    const ueberstand = eintrag.station - geklemmt;
    const punkt = { x: basis.x + tangente.x * ueberstand, z: basis.z + tangente.z * ueberstand };
    const grund = supportAtPoint(plan, punkt);

    // Zwei ueberlagerte Wellen fuer die Silhouette. Beide aus dem Seed, damit derselbe
    // Garten zweimal gleich aussieht.
    const welleLang = Math.sin(eintrag.station * frequency(1.05 + art.growth * 0.65) + hash01(seed) * 6.3);
    const welleMittel = Math.sin(eintrag.station * frequency(3.1 + art.sprayBias * 2.7) + hash01(seed + 7) * 6.3);
    const kappe = eintrag.kappe;

    for (let k = 0; k < (kappe ? proRing : 1); k += 1) {
      const schnittpunkt = querschnitt[k];
      // Die WELLEN aendern das Mass der Hecke - sie wird abschnittsweise hoeher und
      // breiter. Das ist der grosse Wuchs.
      // Makroballen müssen schon aus der Designentfernung lesbar sein. Die
      // vorige Amplitude lag unter wenigen Pixeln und ließ trotz gutem PBR nur
      // einen texturierten Schlauch stehen. Artspezifischer Wuchs steuert die
      // gleiche Ursache an Krone und Flanke.
      const stoerung = wuchs * (welleLang * (0.085 + art.leafScaleM * 0.18)
        + welleMittel * (0.042 + art.sprayBias * 0.025));
      const kronenGewicht = Math.pow(Math.max(0, schnittpunkt.hoch), 1.35);
      const seitlich = schnittpunkt.quer * breite * (1 + stoerung * (0.90 + kronenGewicht * 0.75)) * kappe;
      const glatteHoehe = hoehe * (1 + stoerung * (0.82 + kronenGewicht * 0.72)) * kappe * schnittpunkt.hoch;
      const glattX = punkt.x - tangente.z * seitlich;
      const glattZ = punkt.z + tangente.x * seitlich;

      // Die BALLEN rauhen die Silhouette auf, ohne das Mass zu verschieben: das
      // Rauschen ist mittelwertfrei und wird entlang der Aussennormale aufgetragen.
      // Einzelne Blaetter entstehen dabei bewusst nicht - die feinere Oktave liegt bei
      // rund 12 cm Wellenlaenge, also bei Zweigenden, nicht bei Blattgroesse.
      // DREI Groessenordnungen statt einer.
      //
      // Mit nur einem Rauschen bei 2,3 Perioden je Meter blieb die Hecke aus einigen
      // Metern Entfernung eine glatte Wurst - genau so war sie gemeldet. Der Blick von
      // weiter weg braucht die grossen Ballen, der Blick von nahem die Zweigenden; die
      // mittlere Lage haelt beides zusammen.
      const kornFaktor = Math.max(0.55, Math.min(2.8, 0.085 / art.leafScaleM));
      const sprayPhase = eintrag.station * frequency(5.4 + art.sprayBias * 9.5) + k * 0.73 + hash01(seed + 23) * 6.3;
      const spray = Math.sin(sprayPhase) * art.sprayBias * 0.075;
      const ballen = knollen(glattX * 1.15, (grund + glatteHoehe) * 1.15, glattZ * 1.15, seed) * (0.56 - art.sprayBias * 0.08)
        + knollen(glattX * 3.7, (grund + glatteHoehe) * 3.7, glattZ * 3.7, seed + 13) * 0.30
        + knollen(glattX * 11.3 * kornFaktor, (grund + glatteHoehe) * 11.3 * kornFaktor, glattZ * 11.3 * kornFaktor, seed + 29) * (0.14 + art.sprayBias * 0.08)
        + spray;
      // Am Fuss nur halb so stark und ohne Hub - eine Hecke steht auf dem Boden auf,
      // sie schwebt nicht und gräbt sich nicht ein.
      const amBoden = schnittpunkt.hoch <= 0;
      // Grundkoernung 3 cm: auch eine frisch geschnittene Hecke ist Laub, keine Wand.
      // Sie ganz abzuschalten hat frueher genau den extrudierten Schlauch ergeben, den
      // der Nutzer beanstandet hat.
      // Kraeftiger als bisher: 5 cm Grundkoernung, bis 16 cm bei freiem Wuchs. Mit 3,2
      // bzw. 10,7 cm war der Unterschied zwischen Hecke und Schlauch aus zwei Metern
      // Entfernung nicht mehr zu sehen.
      const staerke = (Math.max(0.032, art.leafScaleM * 0.46) + wuchs * (0.105 + art.leafScaleM * 0.38)) * kappe * (amBoden ? 0.42 : 1);
      const normale = normalen[k];
      // Include the typical outward reach of the omitted leaf layer, tapering
      // it to zero at the end poles. Roots still use the local terrain.
      const leaves = low ? (.045 + art.leafScaleM * .45) * .5 * kappe : 0;
      const versatzQuer = normale.quer * (ballen * staerke + leaves);
      const versatzHoch = amBoden ? 0 : normale.hoch * (ballen * staerke + leaves);

      const x = glattX - tangente.z * versatzQuer;
      const z = glattZ + tangente.x * versatzQuer;
      const footprint = supportAtPoint(plan, { x, z });
      const base = amBoden ? footprint - .025 : grund + (footprint - grund) * (1 - schnittpunkt.hoch);
      positionen.push(x, base + glatteHoehe + versatzHoch, z);

      // Unten dunkler, oben heller - eine Hecke steht im Schatten ihrer selbst. Die
      // Flecken folgen denselben Ballen, damit Farbe und Form dieselbe Struktur zeigen.
      // Kraeftigere Zeichnung: unten im Eigenschatten deutlich dunkler, die Ballen
      // heller. Ein gleichmaessig durchgefaerbter Koerper liest sich als Knete, egal wie
      // gut seine Form ist.
      // Das Albedo enthält bereits Blattfarbe und lokale Schattierung. Die alte
      // 0,58-Basis multiplizierte das PBR ein zweites Mal dunkel und machte Eibe
      // fast schwarz. Vertexfarbe trägt jetzt nur noch sanfte Formmodulation.
      const helligkeit = 0.88 + schnittpunkt.hoch * 0.16 + ballen * 0.20 * heckenStreuung;
      farben.push(
        Math.max(0, Math.min(1, laub[0] * helligkeit)),
        Math.max(0, Math.min(1, laub[1] * helligkeit)),
        Math.max(0, Math.min(1, laub[2] * helligkeit))
      );
    }
  }

  // A single pole at each end avoids collapsed quads. The underside follows
  // the offset footprint. Closed loops share the first ring across the seam.
  for (let i = 0; i < stationen.length - (plan.closed ? 0 : 1); i++) {
    const a = stationen[i], b = stationen[(i + 1) % stationen.length];
    for (let k = 0; k < proRing; k++) {
      const next = (k + 1) % proRing;
      const a0 = a.start + (a.kappe ? k : 0), b1 = b.start + (b.kappe ? next : 0);
      if (b.kappe) indizes.push(a0, b1, b.start + k);
      if (a.kappe) indizes.push(a0, a.start + next, b1);
    }
  }

  const geometry = new THREE.BufferGeometry();
  geometry.setAttribute('position', new THREE.Float32BufferAttribute(positionen, 3));
  geometry.setAttribute('color', new THREE.Float32BufferAttribute(farben, 3));
  geometry.setIndex(indizes);
  geometry.computeVertexNormals();
  // Weltmetrische UVs - siehe uv-weltmass.js. Die Hecke ist ein Sweep, kein Kastenhaufen;
  // fuer sie gilt dieselbe Regel, damit ein Blattmaterial ueberall gleich gross liegt.
  // Feiner als bei Holz: Laub hat ein kleineres Korn.
  setzeWeltUv(THREE, geometry, 2.5);
  geometry.computeBoundingBox();
  geometry.computeBoundingSphere();
  geometry.userData.hedgeSpecies = speciesId;
  geometry.userData.hedgeSpeciesLabel = art.label;
  geometry.userData.growthGrammar = { leafScaleM: art.leafScaleM, growth: wuchs, trim: schnitt, crownRoundness: art.crownRoundness, sprayBias: art.sprayBias };

  return {
    geometry, compiler: 'hedge', surfaceKind: 'hedge',
    primaryMaterialRole: `hedge-${speciesId}`,
    topY: supportAtPoint(plan, punkte[0]) + hoehe,
    baseY: supportAtPoint(plan, punkte[0]),
    heightM: hoehe,
    widthM: breite,
    species: speciesId,
    growth: wuchsRegler,
    effectiveGrowth: wuchs,
    trim: schnittRegler,
    effectiveTrim: schnitt,
    sampleCount: stationen.length,
    triangles: indizes.length / 3
  };
}

// Kleiner Verschmelzer nur fuer diese beiden Compiler: alle Teile sind indizierte
// Koerper. Bewusst nicht der allgemeine Merger aus merge-geometry.js - der loest auf nicht
// indiziert auf und wuerde die Dreieckszahl eines Zauns unnoetig verdreifachen.
//
// Die UV-SPUR wird mitgenommen. Sie fehlte hier, und damit hatte der fertige Zaun keine
// UVs - obwohl jedes einzelne Bauteil welche trug. Fuer die Vertexfarben, die heute die
// Optik machen, faellt das nicht auf; fuer ein PBR-Material ist es die Sperre.
function mergeSimple(THREE, teile) {
  let ecken = 0;
  let indizes = 0;
  for (const teil of teile) {
    ecken += teil.attributes.position.count;
    indizes += teil.index ? teil.index.count : teil.attributes.position.count;
  }
  const positionen = new Float32Array(ecken * 3);
  const normalen = new Float32Array(ecken * 3);
  const farben = new Float32Array(ecken * 3);
  const uvs = new Float32Array(ecken * 2);
  const alleIndizes = new Uint32Array(indizes);
  let eckenCursor = 0;
  let indexCursor = 0;

  for (const teil of teile) {
    const position = teil.attributes.position;
    const normale = teil.attributes.normal;
    const farbe = teil.attributes.color;
    const uv = teil.attributes.uv;
    for (let i = 0; i < position.count; i += 1) {
      const ziel = eckenCursor + i;
      uvs[ziel * 2] = uv ? uv.getX(i) : 0;
      uvs[ziel * 2 + 1] = uv ? uv.getY(i) : 0;
      positionen[ziel * 3] = position.getX(i);
      positionen[ziel * 3 + 1] = position.getY(i);
      positionen[ziel * 3 + 2] = position.getZ(i);
      if (normale) {
        normalen[ziel * 3] = normale.getX(i);
        normalen[ziel * 3 + 1] = normale.getY(i);
        normalen[ziel * 3 + 2] = normale.getZ(i);
      }
      farben[ziel * 3] = farbe ? farbe.getX(i) : 1;
      farben[ziel * 3 + 1] = farbe ? farbe.getY(i) : 1;
      farben[ziel * 3 + 2] = farbe ? farbe.getZ(i) : 1;
    }
    const index = teil.index;
    const anzahl = index ? index.count : position.count;
    for (let i = 0; i < anzahl; i += 1) {
      alleIndizes[indexCursor + i] = (index ? index.getX(i) : i) + eckenCursor;
    }
    eckenCursor += position.count;
    indexCursor += anzahl;
  }

  const geometry = new THREE.BufferGeometry();
  geometry.setAttribute('position', new THREE.BufferAttribute(positionen, 3));
  geometry.setAttribute('normal', new THREE.BufferAttribute(normalen, 3));
  geometry.setAttribute('color', new THREE.BufferAttribute(farben, 3));
  geometry.setAttribute('uv', new THREE.BufferAttribute(uvs, 2));
  geometry.setIndex(new THREE.BufferAttribute(alleIndizes, 1));
  geometry.computeBoundingBox();
  geometry.computeBoundingSphere();
  return geometry;
}
