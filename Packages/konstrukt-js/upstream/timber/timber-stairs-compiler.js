// Holztreppe mit Fachwerk.
//
// WOZU. Ein Holzweg, der einem Hang folgt, wird irgendwann zu steil zum Gehen. Ab etwa
// 20 Prozent ist eine Rampe unangenehm, ab 30 unbegehbar - dort baut man in echt keine
// steilere Rampe, sondern eine Treppe. Aus Holz heisst das: zwei WANGEN als schraege
// Traeger, dazwischen die TRITTSTUFEN, darunter STIELE bis auf den Boden und STREBEN,
// die das Ganze gegen das Wegkippen halten. Das ist das Fachwerk.
//
// Sie gibt es aus zwei Gruenden einzeln und nicht nur als Teil des Holzwegs:
//   - man will sie auch ohne Steg, als Aufgang im Hang;
//   - und ein Bauteil, das nur im Inneren eines anderen existiert, laesst sich nicht
//     einzeln ansehen und nicht einzeln pruefen.
//
// GEBAUT WIRD AUSSCHLIESSLICH MIT holzbau.js. Kein `rotateY`, kein Neigungswinkel, kein
// nachtraegliches Drehen - jedes Bauteil kennt seine beiden Enden und legt sich selbst auf
// die Achse dazwischen. Die drei Verdrehfehler, die diesen Umbau ausgeloest haben, koennen
// hier deshalb gar nicht erst entstehen.

import { createArcTable, sampleArc, tangentArc } from './path-layout.js';
import { setzeHolzUv } from './uv-weltmass.js';
import { balken, bohle, verschmelze } from './holzbau.js';
import { baueFachwerkPlan, planeFachwerk } from './fachwerk-planer.js';
import { buildRailings } from './railing.js';
import { planTimberStairsConstruction } from './timber-stairs-construction-plan.js';
import { section, walkPlate } from './walkways.js';

const finite = (wert, ersatz) => (Number.isFinite(Number(wert)) ? Number(wert) : ersatz);
const clamp = (wert, min, max) => Math.max(min, Math.min(max, wert));
const hash01 = seed => { const wert = Math.sin(seed * 12.9898 + 78.233) * 43758.5453123; return wert - Math.floor(wert); };

function farbeZuTeilen(farbe, ersatz) {
    if (typeof farbe !== 'string' || !/^#[0-9a-f]{6}$/i.test(farbe)) return ersatz;
    return [
        parseInt(farbe.slice(1, 3), 16) / 255,
        parseInt(farbe.slice(3, 5), 16) / 255,
        parseInt(farbe.slice(5, 7), 16) / 255
    ];
}

function faerbeTeil(THREE, geometry, teile, streuMass, seed) {
    const anzahl = geometry.attributes.position.count;
    const farben = new Float32Array(anzahl * 3);
    for (let index = 0; index < anzahl; index += 1) {
        const schimmer = streuMass > 0 ? 1 + (hash01(seed + index * 0.37) - 0.5) * 2 * streuMass : 1;
        farben[index * 3] = clamp(teile[0] * schimmer, 0, 1);
        farben[index * 3 + 1] = clamp(teile[1] * schimmer, 0, 1);
        farben[index * 3 + 2] = clamp(teile[2] * schimmer, 0, 1);
    }
    geometry.setAttribute('color', new THREE.Float32BufferAttribute(farben, 3));
}

// Hoehe der Stuetzlinie an einem Bogenanteil.
function hoeheBeiAnteil(profil, anteil) {
    if (!profil?.length) return 0;
    if (profil.length === 1) return finite(profil[0], 0);
    const stelle = clamp(anteil, 0, 1) * (profil.length - 1);
    const unten = Math.floor(stelle);
    const oben = Math.min(profil.length - 1, unten + 1);
    const rest = stelle - unten;
    return finite(profil[unten], 0) * (1 - rest) + finite(profil[oben], 0) * rest;
}

export function compileTimberStairs(THREE, plan) {
    const punkte = plan.adapted?.points || plan.compilerReadyPoints || [];
    if (punkte.length < 2) return null;
    const tabelle = createArcTable(punkte);
    const gesamt = tabelle.totalLength;
    if (!(gesamt > 0.4)) return null;

    const seed = finite(plan.settings.seed, 1);
    const holz = farbeZuTeilen(plan.settings.color, [0.545, 0.412, 0.259]);
    const streuung = clamp(finite(plan.settings.hueVariationDeg, 6), 0, 20) / 20;

    const stuetzProfil = plan.supportProfile || [];
    const startY = stuetzProfil.length ? finite(stuetzProfil[0], 0) : finite(plan.startY, 0);
    const endY = stuetzProfil.length ? finite(stuetzProfil.at(-1), startY) : startY + finite(plan.settings.rise, 0);
    const konstruktionsPlan = planTimberStairsConstruction({
        length: gesamt,
        startY,
        endY,
        settings: plan.settings
    });
    if (!konstruktionsPlan) return null;
    const {
        width: breite,
        riseCount: stufen,
        riser: steigung,
        going: auftritt,
        stairLength: stufenLaenge,
        landingLength: podestLaenge,
        topY: obenY,
        stringerHeight: wangenHoehe,
        stringerWidth: wangenBreite,
        treadThickness: stufenDicke,
        postSize: stielStaerke,
        stringerOffset: wangenVersatz,
        nose: nase
    } = konstruktionsPlan;

    const teile = [];
    const bauteile = [];
    let dreiecke = 0;
    const setze = (gebaut, farbe, streuMass = 0.05) => {
        if (!gebaut) return;
        faerbeTeil(THREE, gebaut.geometry, farbe, streuMass * streuung * 3.2, seed + teile.length);
        setzeHolzUv(THREE, gebaut.geometry, ...(gebaut.grain ?? [gebaut.bauteil.von, gebaut.bauteil.bis]));
        gebaut.bauteil.triangleStart = dreiecke;
        gebaut.bauteil.triangleCount = (gebaut.geometry.index?.count ?? gebaut.geometry.attributes.position.count) / 3;
        dreiecke += gebaut.bauteil.triangleCount;
        bauteile.push(gebaut.bauteil);
        teile.push(gebaut.geometry);
    };

    // Die NASENLINIE: die Gerade durch die Vorderkanten aller Stufen. Auf ihr liegt die
    // Oberkante der Wange. Alles andere - Stufen, Stiele, Streben - haengt daran.
    // Die Nasenlinie steigt ueber die Treppe und laeuft danach waagerecht als Podest weiter.
    const rohNasenY = station => (clamp(station, 0, gesamt) >= stufenLaenge
        ? obenY
        : startY + steigung * (clamp(station, 0, gesamt) / auftritt));
    const querPunkt = (station, quer) => {
        const geklemmt = clamp(station, 0, gesamt);
        const basis = sampleArc(tabelle, geklemmt);
        const tangente = tangentArc(tabelle, geklemmt);
        return {
            x: basis.x - tangente.z * quer,
            z: basis.z + tangente.x * quer,
            tangente
        };
    };
    const grundBei = punkt => {
        if (typeof plan.terrainAt === 'function') {
            const wert = Number(plan.terrainAt(punkt.x, punkt.z));
            if (Number.isFinite(wert)) return wert;
        }
        const anteil = clamp(punkt.station / gesamt, 0, 1);
        return hoeheBeiAnteil(stuetzProfil, anteil);
    };

    // Clear the ground under the boards, sampling the full walking width.
    // The stringers themselves can be embedded at the entrance.
    let hebung = 0;
    const steps = Math.max(8, Math.ceil(gesamt / 0.2));
    for (let i = 0; i <= steps; i++) {
        const station = gesamt * i / steps;
        for (const offset of [-breite / 2, 0, breite / 2]) {
            const ground = grundBei({ ...querPunkt(station, offset), station });
            hebung = Math.max(hebung, ground + stufenDicke + 0.008 - rohNasenY(station));
        }
    }
    const nasenY = station => rohNasenY(station) + hebung;

    // Sawtooth stringers. Both halves of a tread bear on a level shoulder.
    // The underside follows the incline and the two cuts meet at one section.
    const endPlateReveal = Math.min(0.008, wangenBreite * 0.1);
    for (const { from, to } of konstruktionsPlan.stringerFields) {
        const y0 = nasenY(from) - wangenHoehe;
        const y1 = nasenY(to) - wangenHoehe;
        const top = nasenY(to) - stufenDicke + 0.002;
        // The end grain steps back under the first and last tread. Each board
        // keeps its full width; the shoulder remains at the measured tread seat.
        const geometryFrom = from <= 1e-8 ? from + endPlateReveal : from;
        const geometryTo = Math.abs(to - stufenLaenge) <= 1e-8 ? to - endPlateReveal : to;
        for (const side of [-1, 1]) {
            const center = side * wangenVersatz, half = wangenBreite / 2;
            const corner = (station, offset) => {
                const { x, z } = querPunkt(station, offset);
                return { x, y: top, z };
            };
            const ecken = [corner(geometryFrom, center - half), corner(geometryFrom, center + half),
                corner(geometryTo, center + half), corner(geometryTo, center - half)];
            const member = bohle(THREE, {
                ecken, dicke: top - Math.min(y0, y1), underside: [y0, y0, y1, y1], art: 'wange'
            });
            member.grain = [{ ...member.bauteil.von, y: y0 }, { ...member.bauteil.bis, y: y1 }];
            member.bauteil.bearingY = top;
            setze(member, holz.map(value => value * 0.82), 0.05);
        }
    }

    const surfaces = [];
    const tread = (from, to, topY, id) => surfaces.push(walkPlate('tread', id,
        section(tabelle, breite, from, topY), section(tabelle, breite, to, topY)));
    for (const { index: stufe, front: vorn, back: hinten, topY } of konstruktionsPlan.treadFields) {
        const stufenObenY = topY + hebung;
        // The next nosing hides the back of this step. Give the overlap to
        // the higher tread, even when the authored path runs downhill.
        const next = konstruktionsPlan.treadFields[stufe + 1];
        const back = next?.front ?? (podestLaenge > 0.01 ? stufenLaenge : gesamt);
        const halbBreit = breite * 0.5;
        const baueTrittbohle = (von, bis, index) => {
            const linksVorn = querPunkt(von, -halbBreit);
            const rechtsVorn = querPunkt(von, halbBreit);
            const rechtsHinten = querPunkt(bis, halbBreit);
            const linksHinten = querPunkt(bis, -halbBreit);
            const tritt = bohle(THREE, {
                ecken: [
                    { x: linksVorn.x, y: stufenObenY, z: linksVorn.z },
                    { x: rechtsVorn.x, y: stufenObenY, z: rechtsVorn.z },
                    { x: rechtsHinten.x, y: stufenObenY, z: rechtsHinten.z },
                    { x: linksHinten.x, y: stufenObenY, z: linksHinten.z }
                ],
                dicke: stufenDicke,
                art: 'trittstufe'
            });
            setze(tritt, holz.map(teil => teil * (0.94 + hash01(seed + stufe * 3.1 + index * 0.73) * 0.11)), 0.05);
        };

        const fuge = Math.min(0.012, (hinten - vorn) * 0.045);
        const mitte = (vorn + hinten) * 0.5;
        tread(vorn, mitte, stufenObenY, 'tread-' + bauteile.length);
        tread(mitte, back, stufenObenY, 'tread-' + (bauteile.length + 1));
        baueTrittbohle(vorn, mitte - fuge * 0.5, 0);
        baueTrittbohle(mitte + fuge * 0.5, next ? hinten + endPlateReveal : hinten, 1);

        // Das Setzbrett endet unter der Trittbohle und laesst unten eine schmale
        // Schatten-/Entwaesserungsfuge. Es sitzt hinter der Nase, nicht davor.
        const vorherObenY = startY + steigung * stufe + hebung;
        const setzObenY = Math.max(stufenObenY, vorherObenY) - stufenDicke - 0.012;
        const setzUntenY = Math.min(stufenObenY, vorherObenY) + 0.018;
        const setzHoehe = setzObenY - setzUntenY;
        if (setzHoehe > 0.035) {
            const setzStation = clamp(stufe * auftritt + Math.min(0.025, nase * 0.55), 0, stufenLaenge);
            const links = querPunkt(setzStation, -breite * 0.5);
            const rechts = querPunkt(setzStation, breite * 0.5);
            const mitteY = (setzObenY + setzUntenY) * 0.5;
            setze(balken(THREE, {
                von: { x: links.x, y: mitteY, z: links.z },
                bis: { x: rechts.x, y: mitteY, z: rechts.z },
                breite: clamp(stufenDicke * 0.62, 0.028, 0.042),
                hoehe: setzHoehe,
                art: 'setzstufe'
            }), holz.map(teil => teil * 0.84), 0.035);
        }
    }

    // --- Podest ---------------------------------------------------------------------
    //
    // Was hinter der letzten Stufe an Strecke uebrig bleibt, wird waagerechter Belag auf
    // denselben Wangen. Die Bohlen liegen quer wie beim Steg - dieselbe Bauweise, damit
    // Treppe und Steg als ein Bauwerk zusammengehen.
    if (podestLaenge > 0.01) {
        const pitch = podestLaenge / konstruktionsPlan.landingBoards.length;
        for (const { index, from: von, to: bis } of konstruktionsPlan.landingBoards) {
            tread(stufenLaenge + index * pitch, stufenLaenge + (index + 1) * pitch, obenY + hebung,
                'board-' + bauteile.length);
            const linksVorn = querPunkt(von, -breite / 2);
            const rechtsVorn = querPunkt(von, breite / 2);
            const rechtsHinten = querPunkt(bis, breite / 2);
            const linksHinten = querPunkt(bis, -breite / 2);
            setze(bohle(THREE, {
                ecken: [
                    { x: linksVorn.x, y: obenY + hebung, z: linksVorn.z },
                    { x: rechtsVorn.x, y: obenY + hebung, z: rechtsVorn.z },
                    { x: rechtsHinten.x, y: obenY + hebung, z: rechtsHinten.z },
                    { x: linksHinten.x, y: obenY + hebung, z: linksHinten.z }
                ],
                dicke: stufenDicke,
                art: 'bohle'
            }), holz.map(teil => teil * (0.93 + hash01(seed + index * 2.3) * 0.12)), 0.05);
        }
    }

    // --- Fachwerk: Stiele und Streben -----------------------------------------------
    //
    // Die Stiele stehen dort, wo die Wange sonst frei traegt - alle paar Stufen, und
    // immer am Fuss und am Kopf. Jeder holt seine Gruendungstiefe an SEINER Stelle: die
    // beiden Stiele eines Jochs sind am Hang verschieden lang, genau wie gebaut.
    //
    // Die Strebe laeuft vom Stielfuss schraeg zur Wange. Sie ist es, die aus zwei
    // Staendern ein Fachwerk macht: ohne sie kippt der Rahmen in Laufrichtung um.
    const fachwerkJoche = [];
    for (const { station } of konstruktionsPlan.frameStations) {
        const kopfY = nasenY(station) - wangenHoehe + 0.008;
        const frame = { station };
        for (const side of [-1, 1]) {
            const p = querPunkt(station, side * wangenVersatz);
            const groundY = grundBei({ ...p, station });
            const fussY = groundY - Math.max(0.12, stielStaerke);
            if (kopfY <= fussY) continue;
            frame[side < 0 ? 'links' : 'rechts'] = {
                x: p.x, z: p.z, fussY, kopfY, groundY, gierung: Math.atan2(p.tangente.x, p.tangente.z)
            };
        }
        fachwerkJoche.push(frame);
    }
    const fachwerkPlan = planeFachwerk({ bauart: 'timberstairs', breite, joche: fachwerkJoche });
    for (const { gebaut, mitglied } of baueFachwerkPlan(THREE, fachwerkPlan)) {
        const ton = mitglied.rolle === 'tragstiel' ? 0.74 : mitglied.rolle === 'querriegel' ? 0.76 : 0.78;
        setze(gebaut, holz.map(teil => teil * ton), mitglied.rolle === 'tragstiel' ? 0.06 : 0.05);
    }

    const geometry = verschmelze(THREE, teile);
    if (!geometry) return null;

    // Both the offset rails and the centreline profile use the same station
    // as the exposed walking tread, including its projecting nose.
    const treadY = (_, i) => {
        const index = Math.min(stufen - 1, Math.floor((tabelle.lengths[i] + nase) / auftritt));
        return startY + steigung * (index + 1) + hebung;
    };

    // --- Gelaender: dasselbe Modul wie Steg, Rampe und Massivtreppe ------------------
    const gelaender = buildRailings(THREE, {
        points: punkte, parts: bauteile,
        // Der Handlauf folgt der Nasenlinie, die Staebe setzen auf den Trittstufen auf.
        topAt: (_, i) => nasenY(tabelle.lengths[i]),
        surfaceAt: treadY,
        width: breite,
        settings: {
            railingMode: plan.settings.railingMode,
            railingHeight: plan.settings.railingHeight,
            postSpacing: plan.settings.postSpacing,
            fenceType: plan.settings.fenceType,
            railCount: plan.settings.railCount,
            picketGap: plan.settings.picketGap,
            picketWidth: plan.settings.picketWidth,
            seed,
            color: plan.settings.color ?? null,
            hueVariationDeg: plan.settings.hueVariationDeg
        }
    });

    return {
        geometry,
        railings: gelaender,
        // Die LAUFFLAECHE: die Trittstufe, auf der man steht - nicht die Nasenlinie
        // darueber. Ohne sie lehnt die Kreuzungsangleichung jede Kreuzung mit der
        // Holztreppe ab, weil sie deren Hoehe nicht kennt.
        laufFlaeche: () => ({
            punkte: punkte.map(punkt => ({ x: punkt.x, z: punkt.z })),
            profil: punkte.map(treadY)
        }),
        compiler: 'timber-stairs',
        surfaces,
        surfaceKind: 'stairs',
        bauteile,
        fachwerkPlan,
        riseCount: stufen,
        stairPlan: { riseCount: stufen, riser: steigung, going: auftritt },
        podestLaengeM: Number(podestLaenge.toFixed(3)),
        topY: obenY + hebung,
        baseY: Math.min(...bauteile.map(teil => teil.untenY)),
        // The build wrapper merges these railing meshes immediately after the
        // stair body, so report the same triangle total as the final wood batch.
        triangles: dreiecke + gelaender.reduce((sum, railing) =>
            sum + (railing.index?.count ?? railing.attributes.position.count) / 3, 0),
        sampleCount: punkte.length
    };
}
