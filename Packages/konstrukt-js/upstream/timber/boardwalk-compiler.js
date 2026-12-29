// Holzweg und Steg.
//
// Die vierte Sperren-/Wegfamilie neben Mauer, Zaun und Hecke - und die erste, die
// AUFGESTAENDERT ist: der Belag liegt nicht auf dem Boden, sondern ueber ihm, getragen
// von Laengstraegern und Stuetzen. Genau daraus ergibt sich der Steg ueber Wasser, ohne
// dass er ein Sonderfall waere: die Lauflaeche folgt der Stuetzhoehe (ueber Wasser also
// dem Spiegel plus Freibord), die Stuetzen reichen bis zum GRUND darunter. Auf dem
// Gelaende ist derselbe Koerper ein leicht erhoehter Holzweg mit kurzen Fuessen.
//
// Zwei Profile, EIN Compiler. Ein zweiter Compiler fuer "dasselbe, nur ueber Wasser"
// waere zwei Stellen, an denen der Belag anders gebaut wird.
//
// Das GELAENDER erbt vom Zaun - es wird nicht nachgebaut. compileFence bekommt einen
// Teilplan, dessen Stuetzprofil die Deckoberkante ist und dessen Mittellinie um die halbe
// Deckbreite versetzt liegt. Damit gelten dort dieselben Zaunarten, dasselbe
// Pfostenraster und dieselbe Gefaellebehandlung wie beim freistehenden Zaun.

import { farbeZuTeilen } from '../fences/barrier-compiler.js';
// Bauteil-Primitive. Siehe holzbau.js: ein Bauteil wird durch seine ACHSE gesetzt, nie
// durch Laenge plus Drehung. Alle drei bisherigen Verdrehfehler dieses Compilers waren
// Drehfehler; hier gibt es keine Drehung mehr zu verwechseln.
import {
  balken, bohle as bohlenKoerper, verschmelze
} from './holzbau.js';
import { baueFachwerkPlan, planeFachwerk } from './fachwerk-planer.js';
import { RAILING_MODES, buildRailings } from './railing.js';
import { createArcTable, sampleArc, tangentArc } from './path-layout.js';
import { setzeHolzUv } from './uv-weltmass.js';
import { createBoardwalkConstructionPlan } from './boardwalk-construction-plan.js';

export { MAX_AUFSTAENDERUNG } from './boardwalk-construction-plan.js';

const finite = (wert, ersatz) => (Number.isFinite(Number(wert)) ? Number(wert) : ersatz);

function hash01(seed) {
  const wert = Math.sin(seed * 12.9898 + 78.233) * 43758.5453123;
  return wert - Math.floor(wert);
}

function prepareBoardwalkJoints(plan, insetQuerstrebe) {
  const nodes = new Map(plan.knoten.map(knoten => [knoten.id, knoten]));
  const bracesAt = new Map();
  for (const mitglied of plan.mitglieder) {
    const von = nodes.get(mitglied.von), bis = nodes.get(mitglied.bis);
    if (!von || !bis) continue;
    if (mitglied.rolle === 'laengsstrebe') {
      for (const [node, other, end] of [[von,bis,'schnittVon'],[bis,von,'schnittBis']]) {
        const x = other.x - node.x, y = other.y - node.y, z = other.z - node.z;
        const run = Math.hypot(x, y, z);
        if (run < 1e-6) continue;
        const row = bracesAt.get(node.id) ?? [];
        row.push({ mitglied, end, node, direction: { x:x/run, y:y/run, z:z/run } });
        bracesAt.set(node.id, row);
      }
    } else if (insetQuerstrebe && mitglied.rolle === 'querstrebe') {
      // House a narrower cheek inside the 140 mm bearer while keeping the
      // brace's vertical depth and both real connection nodes unchanged.
      mitglied.breite = Math.min(0.128, mitglied.staerke - 0.008);
      mitglied.hoehe = mitglied.staerke;
    }
  }
  for (const row of bracesAt.values()) {
    if (row.length !== 2) continue;
    const [a, b] = row;
    const da = a.direction, db = b.direction;
    const normal = { x:da.x-db.x, y:da.y-db.y, z:da.z-db.z };
    const length = Math.hypot(normal.x, normal.y, normal.z);
    if (length < 1e-6) continue;
    // Both caps use the true shared divider plane, recessed along their own
    // run so they meet inside the post without coplanar faces at its centre.
    const normale = { x:normal.x/length, y:normal.y/length, z:normal.z/length };
    for (const { mitglied, end, node, direction } of row) {
      mitglied[end] = {
        punkt: { x:node.x+direction.x*0.0045, y:node.y+direction.y*0.0045, z:node.z+direction.z*0.0045 },
        normale: { ...normale }
      };
    }
  }
}

// Hoehe eines Profils an einem Punkt: naechste Stuetzstelle, zwischen den beiden
// naechsten interpoliert. Dieselbe Rechnung wie beim Zaun - dort ist sie eingefuehrt
// worden, weil eine Suche ueber den Bogenanteil bei drei verschiedenen
// Parametrisierungen danebenlag und der Zaun am Hang schwebte.
// Wie hoch ein Steg aufgestaendert werden darf.
//
// Vorher 1,2 m - gemeldet als "Holzweg geht nicht hoeher als 1,2 m??". Die Grenze war
// nicht begruendet, und sie schliesst genau die Faelle aus, fuer die ein Steg da ist:
// ueber einen Teich, ueber eine Boeschung, als Podest an einem Hang. 3 m ist die Hoehe,
// ab der ein Holzsteg ein Bauwerk mit eigener Statik wird - dort ist eine Grenze
// begruendbar, bei 1,2 m war sie es nicht.
//
// Sie steht hier und wird von runtime-product-state.js und der Bedienoberflaeche
// uebernommen, damit Regler, Zustand und Compiler nicht auseinanderlaufen koennen.
export function compileBoardwalk(THREE, plan) {
  const construction = createBoardwalkConstructionPlan(plan);
  if (!construction) return null;
  const punkte = construction.points;
  const tabelle = construction.arcTable;
  const gesamt = construction.totalLength;
  const breite = construction.width;
  // Wie hoch die Lauflaeche ueber ihrer Stuetze liegt. Ueber Wasser ist die Stuetze der
  // Spiegel plus Freibord, an Land das Gelaende - in beiden Faellen soll der Belag
  // erkennbar aufgestaendert sein und nicht aufliegen.
  const aufstaenderung = construction.deckRise;
  const bohlenFuge = construction.plankGap;
  const bohlenDicke = construction.plankThickness;
  const laengs = construction.deckPattern === 'laengs';
  const stuetzAbstand = construction.postSpacingTarget;

  const { postSize: stuetzStaerke, joistHeight: traegerHoehe, halfSpan, joistGaps, sleeperHeight, bearerHeight } = construction;
  const seed = construction.seed;
  const holz = farbeZuTeilen(plan.settings.color, [0.588, 0.463, 0.302]);
  const streuung = construction.hueVariation;

  // Der GRUND unter dem Steg. Ueber Wasser ist das die Sohle, nicht der Spiegel - nur so
  // reichen die Stelzen bis nach unten. Fehlt das Profil, stehen sie auf der Stuetzhoehe;
  // das ist der Holzweg an Land.
  const stuetzpunkte = construction.supportPoints;

  const teile = [];
  // Bauteilliste zum Nachmessen - siehe barrier-compiler.js. Ohne sie ist am fertigen
  // Steg nicht mehr zu unterscheiden, ob ein Stueck eine Bohle, ein Traeger, eine Stelze
  // oder ein Querriegel ist.
  const bauteile = [];
  let dreiecke = 0;
  // Ein fertiges Primitiv aus holzbau.js einhaengen: Farbe, UVs, Bauteilliste.
  //
  // Der Bauteil-Datensatz kommt vom Primitiv MIT SEINER ACHSE. Frueher wurde er hier aus
  // der Huelle gebaut - und eine Huelle hat keine Richtung. Am geneigten Balken sitzt ihre
  // Oberkante am oberen Ende; wer sie mit der Unterkante eines Nachbarn vergleicht,
  // vergleicht zwei verschiedene Stellen.
  const setze = (gebaut, farbe, streuMass = 0.06) => {
    if (!gebaut) return null;
    faerbeTeil(THREE, gebaut.geometry, farbe, streuMass * streuung * 3.2, seed + teile.length);
    setzeHolzUv(THREE, gebaut.geometry, ...(gebaut.grain ?? [gebaut.bauteil.von, gebaut.bauteil.bis]));
    gebaut.bauteil.triangleStart = dreiecke;
    gebaut.bauteil.triangleCount = (gebaut.geometry.index?.count ?? gebaut.geometry.attributes.position.count) / 3;
    dreiecke += gebaut.bauteil.triangleCount;
    bauteile.push(gebaut.bauteil);
    teile.push(gebaut.geometry);
    return gebaut;
  };

  const stelleHin = (geometry, farbe, streuMass, art, start, end) => {
    faerbeTeil(THREE, geometry, farbe, streuMass * streuung * 3.2, seed + teile.length);
    setzeHolzUv(THREE, geometry, start, end);
    const triangleCount = (geometry.index?.count ?? geometry.attributes.position.count) / 3;
    geometry.computeBoundingBox();
    const box = geometry.boundingBox;
    bauteile.push({
      art, von: start, bis: end, laenge: Math.hypot(end.x - start.x, end.y - start.y, end.z - start.z),
      triangleStart: dreiecke, triangleCount,
      x: (box.min.x + box.max.x) * 0.5,
      z: (box.min.z + box.max.z) * 0.5,
      untenY: box.min.y,
      obenY: box.max.y,
      spanneX: box.max.x - box.min.x,
      spanneZ: box.max.z - box.min.z
    });
    dreiecke += triangleCount;
    teile.push(geometry);
  };

  const deckOben = construction.deckTopAt;
  const deckFrame = station => {
    if (construction.cutAt) {
      const [l, r] = construction.cutAt(station);
      const x = r.x - l.x, z = r.z - l.z, length = Math.hypot(x, z);
      const center = { x: (l.x + r.x) / 2, z: (l.z + r.z) / 2 };
      const tangent = { x: z / length, z: -x / length };
      const at = (d, y = l.y) => ({ x: center.x + x * d / breite, y, z: center.z + z * d / breite });
      return { station, center, tangent, at, top: l.y };
    }
    const center = sampleArc(tabelle, station), tangent = tangentArc(tabelle, station);
    const top = deckOben(center, station);
    const at = (d, y = top) => ({ x: center.x - tangent.z * d, y, z: center.z + tangent.x * d });
    return { station, center, tangent, at, top };
  };
  // Der Grund unter einem Punkt.
  //
  // `grundProfil` ist punktweise an die MITTELLINIE gebunden - fuer alles, was auf ihr
  // liegt, ist das richtig. Eine Stelze steht aber 0,6 m daneben, und auf welligem
  // Gelaende ist der Boden dort ein halber Meter hoeher oder tiefer. Gemessen: Stelzen,
  // deren Fuss 0,10 m ueber dem Boden endete - sie standen sichtbar in der Luft.
  //
  // Liegt eine echte Gelaendeabfrage bei, wird sie fuer solche Punkte benutzt. Fehlt sie
  // (Tests, Vorschau ohne Gelaendequelle), bleibt es beim Profil der Mittellinie.
  const grundUnter = construction.groundAt;

  // --- Belag ---------------------------------------------------------------------------
  //
  // Jede Bohle ist ein QUERSCHNITTSKOERPER, kein Quader.
  //
  // Ein Quader hat vier rechte Winkel. In einer Kurve stehen die beiden Enden einer Bohle
  // aber nicht parallel: aussen ist sie laenger als innen. Aus Quadern gebaut klaffte der
  // Belag deshalb auf der Aussenseite jeder Kurve keilfoermig auf und ueberlappte sich
  // innen - genau das war auf den Bildern zu sehen. Jetzt bekommt jede Bohle ihre vier
  // Eckpunkte aus den Querschnitten an ihren beiden Stationen und passt damit von selbst.
  const bohleAus = (vonStation, bisStation, querVon, querBis, dicke, farbe, streuMass) => {
    const a = deckFrame(vonStation), b = deckFrame(bisStation);
    const ecken = [a.at(querVon), a.at(querBis), b.at(querBis), b.at(querVon)];
    setze(bohlenKoerper(THREE, { ecken, dicke, art: 'bohle' }), farbe, streuMass);
  };

  if (laengs) {
    // Laengsbohlen: DURCHGEHENDE Bretter mit versetzten Stoessen.
    //
    // Vorher war jedes Band in Stuecke von einer viertel Wegbreite zerlegt, jedes Stueck
    // mit eigener Farbe. Im Bogen las sich das als Folge konzentrischer Ringe - "sieht
    // unnatuerlich aus", und zwar zu Recht: eine Diele ist ein Brett, kein Fliesenband.
    //
    // Jetzt ist jedes Brett EIN Koerper aus vielen Quads: innen keine Fuge, keine
    // Farbstufe, nur die Kruemmung. Gestossen wird alle paar Meter, und die Stoesse sind
    // von Bahn zu Bahn versetzt - genau daran erkennt man einen verlegten Belag.
    const bahnen = construction.boardLanes;
    const teilung = breite / bahnen;
    // Brettlaenge wie im Handel: rund 3 m, auf die Strecke gerastert, damit kein
    // Reststueck von 20 cm am Ende liegt.
    const wunschLaenge = construction.boardRun;
    const schritt = Math.max(0.12, breite * 0.14);
    for (let bahn = 0; bahn < bahnen; bahn += 1) {
      const quer = -breite * 0.5 + teilung * bahn;
      const querVon = quer + bohlenFuge * 0.5;
      const querBis = quer + teilung - bohlenFuge * 0.5;
      // Versatz der Stoesse: jede Bahn faengt woanders an. Ein Drittel Brettlaenge je
      // Bahn ergibt den ueblichen Verband; alle in einer Linie waere ein Fugenkreuz
      // ueber die ganze Breite.
      const versatz = (wunschLaenge / 3) * (bahn % 3);
      let von = -versatz;
      let stossZaehler = 0;
      while (von < gesamt) {
        const bis = Math.min(gesamt, von + wunschLaenge);
        const sichtbarVon = Math.max(0, von) + (von < 0 ? 0 : bohlenFuge * 0.5);
        const sichtbarBis = bis - (bis >= gesamt ? 0 : bohlenFuge * 0.5);
        if (sichtbarBis - sichtbarVon > 0.05) {
          // Ein Brett aus vielen Quads: die Kruemmung wird nachgezogen, ohne dass eine
          // sichtbare Fuge entsteht.
          // All longitudinal lanes bend at the same grade breaks, including
          // the staggered end boards. Keep the original dry tessellation.
          const stations = [sichtbarVon];
          if (construction.cutAt) {
            const pitch = construction.pitch;
            for (let k = Math.ceil((sichtbarVon + 0.001) / pitch); k * pitch < sichtbarBis - 0.001; k++)
              stations.push(k * pitch);
          } else {
            const n = Math.max(1, Math.ceil((sichtbarBis - sichtbarVon) / schritt));
            for (let k = 1; k < n; k++) stations.push(sichtbarVon + (sichtbarBis - sichtbarVon) * k / n);
          }
          stations.push(sichtbarBis);
          const schimmer = 1 + (hash01(seed * 7 + bahn * 31 + stossZaehler * 13) - 0.5) * 0.16 * (0.4 + streuung);
          const farbe = holz.map(teil => teil * schimmer);
          const geometry = bandKoerper(THREE, {
            deckFrame, stations,
            querVon, querBis, dicke: bohlenDicke
          });
          if (geometry) {
            const axisPoint = s => deckFrame(s).at((querVon + querBis) / 2);
            stelleHin(geometry, farbe, 0.04, 'bohle', axisPoint(sichtbarVon), axisPoint(sichtbarBis));
          }
        }
        von = bis;
        stossZaehler += 1;
      }
    }
  } else {
    // Querbohlen: die klassische Steg- und Terrassenbauweise.
    const anzahl = construction.surfaces.length;
    const gerastert = construction.pitch;
    for (let index = 0; index < anzahl; index += 1) {
      const von = index * gerastert + bohlenFuge * 0.5;
      const bis = (index + 1) * gerastert - bohlenFuge * 0.5;
      // Jede Bohle etwas anders: gewachsenes Holz ist nie zweimal gleich hell.
      const schimmer = 1 + (hash01(seed * 3 + index * 1.7) - 0.5) * 0.18 * (0.4 + streuung);
      bohleAus(von, bis, -breite * 0.5, breite * 0.5, bohlenDicke, holz.map(teil => teil * schimmer), 0.05);
    }
  }

  // The actual deck direction determines the substructure. Transverse boards
  // span a grid of joists. Longitudinal boards sit on a row of sleepers.
  const frameAt = station => {
    const frame = deckFrame(station);
    frame.y = frame.top - bohlenDicke - sleeperHeight;
    return frame;
  };
  const beamColor = holz.map(value => value * 0.86);
  const transverse = (frame, half, top, depth, width, art) => setze(balken(THREE, {
    von: frame.at(-half, top), bis: frame.at(half, top), breite: width, hoehe: depth,
    bezug: 'oben', art
  }), beamColor, 0.05);
  if (laengs) {
    const n = Math.ceil(gesamt / 0.55);
    for (let i = 0; i <= n; i++) {
      const frame = frameAt(0.06 + (gesamt - 0.12) * i / n);
      transverse(frame, breite / 2 - 0.015, frame.y + sleeperHeight, sleeperHeight + 0.005, 0.11, 'schwelle');
    }
  }

  // Straight sections get a single joist per bay. Subdivide only if a chord
  // would miss a board on a bend or pass through an undulation in the ground.
  const emitField = (a, b) => {
    const mid = frameAt((a.station + b.station) / 2);
    const drift = Math.hypot(mid.center.x - (a.center.x + b.center.x) / 2,
      mid.center.z - (a.center.z + b.center.z) / 2);
    if (b.station - a.station > 0.35 &&
        (drift > 0.024 || Math.abs(mid.y - (a.y + b.y) / 2) > 0.012)) {
      emitField(a, mid);
      emitField(mid, b);
      return;
    }
    const cut = (frame, point) => ({ punkt: point, normale: { ...frame.tangent, y: 0 } });
    for (let i = 0; i <= joistGaps; i++) {
      const offset = halfSpan * (2 * i / joistGaps - 1);
      const von = a.at(offset, a.y + 0.002), bis = b.at(offset, b.y + 0.002);
      const outer = i === 0 || i === joistGaps;
      setze(balken(THREE, {
        von, bis, breite: outer ? stuetzStaerke * 0.75 : 0.11, hoehe: traegerHoehe,
        schnittVon: cut(a, von), schnittBis: cut(b, bis), bezug: 'oben', art: 'traeger'
      }), beamColor, 0.05);
    }
  };
  const fields = construction.postStations.map(frameAt);
  for (let i = 1; i < fields.length; i++) emitField(fields[i - 1], fields[i]);

  const fachwerkJoche = [];
  let tiefsteStuetze = Infinity;
  let hoechsteStelze = 0;
  for (const frame of fields.slice(0, plan.closed ? -1 : undefined)) {
    const joch = { station: frame.station };
    const kopfY = frame.y - traegerHoehe + 0.008;
    if (bearerHeight) transverse(frame, halfSpan, kopfY, bearerHeight, 0.14, 'jochbalken');
    // The piles enter the bearer as short housed heads. This buries their end
    // caps in the beam while leaving the bearing sections joined in the same
    // construction station.
    const kopfEinbindungM = bearerHeight > 0 ? Math.min(0.012, bearerHeight * 0.08) : 0;
    for (const side of [-1, 1]) {
      const p = frame.at(side * halfSpan, kopfY - kopfEinbindungM);
      const groundY = grundUnter(p);
      const fussY = groundY - Math.max(0.12, stuetzStaerke);
      tiefsteStuetze = Math.min(tiefsteStuetze, fussY);
      hoechsteStelze = Math.max(hoechsteStelze, p.y - fussY);
      joch[side < 0 ? 'links' : 'rechts'] = {
        x: p.x, z: p.z, fussY, kopfY: p.y, groundY, gierung: Math.atan2(frame.tangent.x, frame.tangent.z)
      };
    }
    fachwerkJoche.push(joch);
  }
  const fachwerkPlan = planeFachwerk({ bauart: 'boardwalk', breite, joche: fachwerkJoche, closed: plan.closed });
  prepareBoardwalkJoints(fachwerkPlan, bearerHeight > 0);
  for (const { gebaut, mitglied } of baueFachwerkPlan(THREE, fachwerkPlan)) {
    const ton = mitglied.rolle === 'tragstiel' ? 0.78 : mitglied.rolle === 'querriegel' ? 0.80 : 0.82;
    setze(gebaut, holz.map(teil => teil * ton), mitglied.rolle === 'tragstiel' ? 0.06 : 0.05);
  }

  // --- Gelaender: geerbt vom Zaun ------------------------------------------------------
  //
  // Ueber das gemeinsame Modul, damit Rampe, Treppe und Hoehenweg dasselbe Gelaender
  // bekommen wie der Steg - und eine Verbesserung dort ueberall ankommt.
  const gelaenderTeile = buildRailings(THREE, {
    points: punkte, parts: bauteile, closed: plan.closed,
    edgeAt: construction.cutAt && ((i, d) => deckFrame(tabelle.lengths[i]).at(d)),
    topAt: (p, i) => deckOben(p, tabelle.lengths[i]),
    width: breite,
    settings: {
      railingMode: plan.settings.railingMode,
      railingHeight: plan.settings.railingHeight,
      postSpacing: stuetzAbstand,
      fenceType: plan.settings.fenceType,
      railCount: plan.settings.railCount,
      picketGap: plan.settings.picketGap,
      picketWidth: plan.settings.picketWidth,
      seed,
      color: plan.settings.color ?? null,
      hueVariationDeg: plan.settings.hueVariationDeg
    }
  });
  for (const gelaender of gelaenderTeile) {
    teile.push(gelaender);
    dreiecke += (gelaender.index ? gelaender.index.count : gelaender.attributes.position.count) / 3;
  }
  const gelaenderModus = RAILING_MODES.includes(plan.settings.railingMode) ? plan.settings.railingMode : 'ohne';

  if (!teile.length) return null;
  // Die LAUFFLAECHE als Linie - dieselbe Zusage wie bei den Massivkoerpern.
  //
  // Ohne sie kann die Kreuzungsangleichung nicht sagen, wie hoch der Steg an einer
  // Kreuzung liegt, und lehnt jede Kreuzung mit ihm ab. Beim Steg ist sie billig zu haben:
  // `deckOben` kennt sie ohnehin fuer jede Bohle.
  const supportArc = createArcTable(stuetzpunkte);
  const laufFlaeche = () => ({
    punkte: stuetzpunkte.map(punkt => ({ x: punkt.x, z: punkt.z })),
    profil: stuetzpunkte.map((punkt, i) => deckOben(punkt, supportArc.lengths[i] * gesamt / supportArc.totalLength))
  });

  const geometry = verschmelze(THREE, teile);
  const anfang = deckOben(punkte[0], 0);
  return {
    geometry,
    laufFlaeche,
    compiler: 'boardwalk',
    surfaces: construction.surfaces,
    surfaceKind: 'boardwalk-deck',
    topY: anfang,
    baseY: Number.isFinite(tiefsteStuetze) ? tiefsteStuetze : anfang,
    heightM: aufstaenderung,
    widthM: breite,
    deckPattern: laengs ? 'laengs' : 'quer',
    bauteile,
    fachwerkPlan,
    railingMode: gelaenderModus,
    railingSides: gelaenderTeile.length,
    postCount: fachwerkJoche.length,
    maxPostLengthM: Number(hoechsteStelze.toFixed(3)),
    triangles: dreiecke
  };
}

// Ein durchgehendes Brett entlang des Bogens: EIN Koerper aus vielen Quads, ohne innere
// Fuge und ohne Farbstufe. Genau das unterscheidet ein Brett von einer Reihe Fliesen.
function bandKoerper(THREE, { deckFrame, stations, querVon, querBis, dicke }) {
  const oben = [];
  const unten = [];
  const stufen = stations.length - 1;
  for (const station of stations) {
    const frame = deckFrame(station);
    for (const quer of [querVon, querBis]) {
      oben.push(frame.at(quer));
      unten.push(frame.at(quer, frame.top - dicke));
    }
  }
  const positionen = [];
  for (const ecke of oben) positionen.push(ecke.x, ecke.y, ecke.z);
  for (const ecke of unten) positionen.push(ecke.x, ecke.y, ecke.z);
  const versatzUnten = oben.length;
  const indizes = [];
  for (let stufe = 0; stufe < stufen; stufe += 1) {
    const a = stufe * 2;
    const b = (stufe + 1) * 2;
    // Deckflaeche
    indizes.push(a, a + 1, b + 1, a, b + 1, b);
    // Unterseite
    indizes.push(versatzUnten + a, versatzUnten + b, versatzUnten + b + 1, versatzUnten + a, versatzUnten + b + 1, versatzUnten + a + 1);
    // Beide Laengsflanken
    indizes.push(a, b, versatzUnten + b, a, versatzUnten + b, versatzUnten + a);
    indizes.push(a + 1, versatzUnten + a + 1, versatzUnten + b + 1, a + 1, versatzUnten + b + 1, b + 1);
  }
  // Stirnseiten
  const letzte = stufen * 2;
  indizes.push(0, versatzUnten, versatzUnten + 1, 0, versatzUnten + 1, 1);
  indizes.push(letzte, letzte + 1, versatzUnten + letzte + 1, letzte, versatzUnten + letzte + 1, versatzUnten + letzte);
  const geometry = new THREE.BufferGeometry();
  geometry.setAttribute('position', new THREE.Float32BufferAttribute(positionen, 3));
  geometry.setIndex(indizes);
  const flat = geometry.toNonIndexed();
  geometry.dispose();
  flat.computeVertexNormals();
  return flat;
}

// Vertexfarben sind Pflicht: die Materialien laufen weiss mit vertexColors.
function faerbeTeil(THREE, geometry, teile, streuMass, seed) {
  const anzahl = geometry.attributes.position.count;
  const farben = new Float32Array(anzahl * 3);
  for (let index = 0; index < anzahl; index += 1) {
    const schimmer = streuMass > 0 ? 1 + (hash01(seed + index * 0.37) - 0.5) * 2 * streuMass : 1;
    farben[index * 3] = Math.max(0, Math.min(1, teile[0] * schimmer));
    farben[index * 3 + 1] = Math.max(0, Math.min(1, teile[1] * schimmer));
    farben[index * 3 + 2] = Math.max(0, Math.min(1, teile[2] * schimmer));
  }
  geometry.setAttribute('color', new THREE.BufferAttribute(farben, 3));
  return geometry;
}

