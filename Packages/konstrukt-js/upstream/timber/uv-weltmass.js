// Weltmetrische UVs fuer prozedurale Bauteile.
//
// WOZU. Zaun, Hecke und Holzweg hatten gar keine UVs - sie bestehen aus Dutzenden kleiner
// Kaesten, und beim Verschmelzen ging die Texturspur verloren. Solange die Farbe aus
// Vertexfarben kommt, faellt das nicht auf. Fuer PBR-Materialien ist es die Sperre: eine
// Textur braucht eine Flaeche, auf die sie gehoert.
//
// WIE. Nicht 0..1 je Bauteil, sondern METER. Eine Latte von 6 cm Breite bekommt 0,06
// Texturbreite, ein Riegel von 1,8 m bekommt 1,8 - dieselbe Maserung liegt damit auf
// jedem Bauteil gleich gross, unabhaengig von seiner Groesse. Genau das macht die
// Anwendung fuer ihr Steinmaterial schon ("weltmetrische Projektion haelt das Korn auf
// Oberseite, Seiten und Fasen gleich gross"); hier gilt dieselbe Regel fuer Holz und Laub.
//
// Projiziert wird nach der dominanten Achse der NORMALE: eine senkrechte Flaeche bekommt
// ihre UVs aus x/y bzw. z/y, eine waagerechte aus x/z. Das ist die uebliche
// Triplanar-Zuordnung ohne den Aufwand einer echten Triplanar-Mischung im Shader - fuer
// kantige Bauteile aus Kaesten genuegt sie, weil jede Flaeche eine klare Hauptrichtung hat.
//
// KEIN Tangentenattribut. three.js baut die TBN-Matrix ohne `tangent` aus den
// Bildschirmableitungen; fuer Normal-Maps auf ebenen Flaechen reicht das. Ein eigenes
// Attribut waere ein Drittel mehr Speicher fuer einen Unterschied, den man an einer
// Zaunlatte nicht sieht.

// Legt weltmetrische UVs auf eine Geometrie, IN PLACE.
//
// `massstab` skaliert die Meter: 1 heisst "eine Texturkachel je Meter". Wer eine feinere
// Maserung will, gibt 2 oder 4.
export function setzeWeltUv(THREE, geometry, massstab = 1) {
    const position = geometry?.attributes?.position;
    if (!position) return geometry;
    // Ohne Normalen laesst sich die Hauptrichtung nicht bestimmen - dann lieber gar keine
    // UVs als falsche.
    if (!geometry.attributes.normal) geometry.computeVertexNormals();
    const normale = geometry.attributes.normal;
    const werte = new Float32Array(position.count * 2);
    for (let index = 0; index < position.count; index += 1) {
        const x = position.getX(index);
        const y = position.getY(index);
        const z = position.getZ(index);
        const nx = Math.abs(normale.getX(index));
        const ny = Math.abs(normale.getY(index));
        const nz = Math.abs(normale.getZ(index));
        let u;
        let v;
        if (ny >= nx && ny >= nz) {
            // Waagerechte Flaeche - Draufsicht.
            u = x; v = z;
        } else if (nx >= nz) {
            // Flaeche zeigt nach Osten oder Westen.
            u = z; v = y;
        } else {
            // Flaeche zeigt nach Norden oder Sueden.
            u = x; v = y;
        }
        werte[index * 2] = u * massstab;
        werte[index * 2 + 1] = v * massstab;
    }
    geometry.setAttribute('uv', new THREE.Float32BufferAttribute(werte, 2));
    return geometry;
}

// Use the member's axis for grain direction, projecting it on each face.
// Oblique end cuts receive their own planar basis instead of collapsed UVs.
export function setzeHolzUv(THREE, geometry, von, bis) {
  const { position, normal } = geometry.attributes;
  const axis = new THREE.Vector3().subVectors(bis, von).normalize();
  const across = new THREE.Vector3(-axis.z, 0, axis.x);
  if (across.lengthSq() < 1e-10) across.set(1, 0, 0);
  else across.normalize();
  const p = new THREE.Vector3(), n = new THREE.Vector3();
  const u = new THREE.Vector3(), v = new THREE.Vector3();
  const uv = new Float32Array(position.count * 2);
  // A fixed offset per member breaks up repeated knots on adjacent boards.
  const du = Math.sin(von.x * 17 + von.z * 41) * 3;
  const dv = Math.sin(von.x * 3 + von.z * 5 + von.y * 19) * 2;
  for (let i = 0; i < position.count; i++) {
    p.fromBufferAttribute(position, i).sub(von);
    n.fromBufferAttribute(normal, i);
    u.copy(Math.abs(n.dot(axis)) > 0.99 ? across : axis).projectOnPlane(n).normalize();
    v.crossVectors(n, u);
    uv[i * 2] = p.dot(u) + du;
    uv[i * 2 + 1] = p.dot(v) + dv;
  }
  geometry.setAttribute('uv', new THREE.BufferAttribute(uv, 2));
  return geometry;
}
