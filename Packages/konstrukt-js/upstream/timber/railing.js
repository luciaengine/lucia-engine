// Gelaender fuer alles, was man begeht.
//
// EINE Umsetzung fuer Steg, Rampe, Treppe und Hoehenweg - und sie ist kein Neubau,
// sondern `compileFence` mit einem Teilplan: Stuetzprofil ist die Oberkante des Belags,
// die Mittellinie liegt um die halbe Breite versetzt. Damit gelten am Gelaender dieselben
// Arten, dasselbe Pfostenraster und dieselbe Gefaellebehandlung wie am freistehenden
// Zaun, und eine neue Zaunart ist dort automatisch eine neue Gelaenderart.
//
// Vier Seiten-Betriebsarten statt drei: "einseitig" liess offen, WELCHE Seite gemeint
// ist - bei einem Steg am Hang ist das der Unterschied zwischen Absturzsicherung und
// Zierleiste.

import { compileFence } from '../fences/barrier-compiler.js';
import { createArcTable, sampleArc } from './path-layout.js';

const finite = (wert, ersatz) => (Number.isFinite(Number(wert)) ? Number(wert) : ersatz);

export const RAILING_MODES = Object.freeze(['ohne', 'links', 'rechts', 'beidseitig']);

// Welche Seiten ein Modus bedeutet. -1 ist links in Laufrichtung, +1 rechts.
export function railingSides(modus) {
  const gewaehlt = RAILING_MODES.includes(modus) ? modus : 'ohne';
  if (gewaehlt === 'beidseitig') return [-1, 1];
  if (gewaehlt === 'links') return [-1];
  if (gewaehlt === 'rechts') return [1];
  return [];
}

// Eine seitlich versetzte Kopie der Mittellinie. Bewusst ohne Gehrung: das Gelaender ist
// schmal, und eine Gehrungsrechnung an einer 6-cm-Latte kostet mehr, als sie einbringt.
export function offsetPolyline(punkte, versatz, closed = false) {
  return punkte.map((punkt, index) => {
    const vorher = punkte[closed && index === 0 ? punkte.length - 2 : Math.max(0, index - 1)];
    const nachher = punkte[closed && index === punkte.length - 1 ? 1 : Math.min(punkte.length - 1, index + 1)];
    const dx = nachher.x - vorher.x;
    const dz = nachher.z - vorher.z;
    const laenge = Math.hypot(dx, dz) || 1;
    return { x: punkt.x - (dz / laenge) * versatz, z: punkt.z + (dx / laenge) * versatz };
  });
}

// A straight rail can cut across open water on an inside bend. Set the bay
// from its chord error. At minimum spacing move the post line slightly inboard.
function railLayout(points, edgeAt, side, width, requested, inset) {
  const guide = () => points.map((_, i) => edgeAt(i, side * (width / 2 - inset)));
  let spacing = Math.min(requested, 3), line = guide();
  for (let pass = 0; pass < 5; pass++) {
    const table = createArcTable(line), length = table.totalLength;
    const count = Math.max(1, Math.round(length / spacing));
    let a = line[0], error = 0;
    for (let i = 0; i < count; i++) {
      const b = sampleArc(table, (i + 1) * length / count);
      for (const t of [0.25, 0.5, 0.75]) {
        const p = sampleArc(table, (i + t) * length / count);
        error = Math.max(error, Math.hypot(p.x - a.x - t * (b.x - a.x), p.z - a.z - t * (b.z - a.z)));
      }
      a = b;
    }
    if (error <= inset * 0.85) break;
    if (spacing === 0.8) {
      inset = Math.min(width * 0.15, error + 0.02);
      line = guide();
      break;
    }
    spacing = Math.max(0.8, spacing * 0.9 * Math.sqrt(inset * 0.85 / error));
  }
  return { line, spacing };
}

// Baut die Gelaender eines begehbaren Bauteils.
//
//   points   Mittellinie
//   topAt    Funktion (punkt) -> Oberkante des Belags an dieser Stelle
//   width    Breite des Belags
//   settings railingMode, railingHeight, postSpacing, fenceType, railCount,
//            picketGap, picketWidth, seed, color, hueVariationDeg
//
// Liefert ein Array von Geometrien - leer, wenn kein Gelaender gewuenscht ist.
export function buildRailings(THREE, { points, topAt, surfaceAt, edgeAt, width, settings = {}, parts, closed = false }) {
  const seiten = railingSides(settings.railingMode);
  if (!seiten.length || !Array.isArray(points) || points.length < 2) return [];

  const belagBreite = Math.max(0.3, finite(width, 1.2));
  const pfosten = Math.max(0.05, Math.min(0.1, belagBreite * 0.055));
  // Ein Handlauf steht am RAND, nicht auf der Mitte der Randbohle - sonst laeuft man mit
  // der Schulter dagegen, bevor man ihn greift.
  const versatzBetrag = belagBreite * 0.5 - pfosten * 0.6;

  const geometrien = [];
  for (const seite of seiten) {
    const requested = Math.max(0.8, Math.min(4, finite(settings.postSpacing, 1.8)));
    const { line: linie, spacing } = edgeAt
      ? railLayout(points, edgeAt, seite, belagBreite, requested, pfosten * 0.6)
      : { line: offsetPolyline(points, seite * versatzBetrag, closed), spacing: requested };
    const teilPlan = {
      closed, adapted: { points: linie },
      compilerReadyPoints: linie,
      // Das Gelaender steht AUF dem Belag. Sein Stuetzprofil ist deshalb dessen
      // Oberkante, nicht das Gelaende - sonst waechst es von unten durch.
      supportProfile: linie.map((punkt, i) => topAt(punkt, i)),
      // Worauf die Staebe und Pfosten AUFSETZEN. An einer Treppe ist das der Tritt, nicht
      // die geglaettete Steigungslinie darueber - sonst schwebt das Gelaender eine halbe
      // Steigung ueber der Stufe. Ohne eigene Angabe bleibt es die Stuetzlinie.
      fussProfile: linie.map((punkt, i) => (typeof surfaceAt === 'function' ? surfaceAt(punkt, i) : topAt(punkt, i))),
      startY: topAt(linie[0], 0),
      settings: {
        height: Math.max(0.4, Math.min(1.4, finite(settings.railingHeight, 0.95))),
        width: pfosten,
        postSpacing: spacing,
        railCount: Math.max(0, Math.min(6, Math.round(finite(settings.railCount, 2)))),
        fenceType: settings.fenceType || 'staket',
        picketGap: finite(settings.picketGap, 0.1),
        picketWidth: finite(settings.picketWidth, 0.045),
        // Der Gelaenderpfosten wird am Belag befestigt, nicht eingegraben. Die 6 cm sind
        // die Ueberlaenge nach unten, mit der er durch die Bohlen greift.
        foundationDepth: 0.06,
        seed: finite(settings.seed, 1) + (seite > 0 ? 11 : 29),
        color: settings.color ?? null,
        hueVariationDeg: finite(settings.hueVariationDeg, 6)
      }
    };
    const gelaender = compileFence(THREE, teilPlan);
    if (gelaender?.geometry) {
      // The fence compiler numbers each part inside this side's merged geometry.
      // Walkways merge that geometry after their own members (and after any earlier
      // railing side), so expose the same ranges in the final wood batch.
      const last = parts?.at(-1);
      const triangleOffset = last ? last.triangleStart + last.triangleCount : 0;
      geometrien.push(gelaender.geometry);
      for (const part of gelaender.bauteile) parts?.push({
        ...part,
        role: 'railing',
        side: seite === -1 ? 'left' : 'right',
        triangleStart: triangleOffset + part.triangleStart
      });
    }
  }
  return geometrien;
}
