/*
 * Fine ripples, added to the water's normal while shading. The solver's cells are about a centimetre wide, so waves
 * of a few millimetres to centimetres cannot come from it. Needs `view`.
 */

/// Slope of the fine ripples (dz/dx, dz/dy) at a point of the surface seen from above.
///
/// Each octave is a scatter of short wave packets with random heading, length and phase. Summing endless plane waves
/// instead makes their crests interlock into a visible weave.
/// `position` is in metres, `time` in seconds.
fn ripples(position: vec2f, time: f32) -> vec2f {
  // Wind comes in gusts: broad patches of rougher and smoother water that move over the surface.
  let gust = 0.22 + 0.95 * smooth_ramp(-0.30, 0.50, noise(vec3f(position * 5.0 + vec2f(-0.5, 0.7) * time, 3.0)));

  var slope = vec2f(0);
  var wavelength = 0.0040;
  var amplitude = 0.21;

  // Seven octaves, from 4 mm to about 55 mm.
  for (var octave = 0; octave < 7; octave++) {
    // Leave out waves that are too small for a pixel. They would flicker.
    let fade = smooth_ramp(0.35, 0.15, view.pixelSize * 1.3 / wavelength);
    if (fade > 0.0) {
      // The plane is divided into cells with one packet each. Packets are kept short: longer ones hold several
      // parallel crests and read as fingerprints.
      let waveNumber = 6.2832 / wavelength;
      let cellSize = wavelength * 1.5;

      // Waves on deep water, driven by gravity and surface tension: w² = g k + (sigma / rho) k³, with sigma / rho
      // = 7.3e-5 m³/s² for water. A packet as a whole moves at the group speed dw/dk = (g + 3 (sigma / rho) k²) / 2w.
      let frequency = sqrt(9.81 * waveNumber + 7.3e-5 * waveNumber * waveNumber * waveNumber);
      let groupSpeed = 0.5 * (9.81 + 2.19e-4 * waveNumber * waveNumber) / frequency;

      // Turn the cells by another angle for each octave, so that no two octaves share cell axes.
      let angle = f32(octave) * 2.4;
      let rotation = mat2x2f(cos(angle), sin(angle), -sin(angle), cos(angle));

      // Position in cells that drift along with the packets, in the main direction.
      let cellPosition = rotation * (position - vec2f(-0.18, 0.98) * groupSpeed * time) / cellSize;
      let cell = floor(cellPosition);
      let fraction = cellPosition - cell;

      // A packet reaches one cell size, so those of the 3 x 3 cells around can touch this point.
      for (var i = 0; i < 9; i++) {
        let neighbour = vec2f(f32(i % 3), f32(i / 3)) - 1.0;
        let hashA = hash3(i32(cell.x + neighbour.x), i32(cell.y + neighbour.y), octave);
        let hashB = hash3(bitcast<i32>(hashA), octave, 7);

        // Four random numbers from one hash: place (x, y), half of the heading, wavelength.
        let random = vec4f(vec4u(hashA & 255u, (hashA >> 8u) & 255u, (hashA >> 16u) & 255u, hashA >> 24u)) / 255.0;

        // Distance to the packet's centre in metres, and its smooth outline: 1 in the centre, 0 at one cell size.
        let offset = (fraction - neighbour - random.xy) * cellSize;
        let envelope = 1.0 - dot(offset, offset) / (cellSize * cellSize);
        if (envelope <= 0.0) {
          continue;
        }

        // Heading: around 1.75 rad, which is the main direction above. The sum of two random numbers makes headings
        // close to it more likely than ones far off.
        let deviation = random.z + f32(hashB & 255u) / 255.0 - 1.0;
        let heading = 1.75 + 2.1 * deviation;
        let direction = vec2f(cos(heading), sin(heading));

        // Wave number of this packet, 0.6 to 1.5 times that of the octave.
        let packetWaveNumber = waveNumber * (0.6 + 0.9 * random.w);

        // Way along the heading. `offset` is in the turned frame of the cells; multiplying from the left turns it
        // back.
        let along = dot(offset * rotation, direction);

        // The cells already move with the group, so only the rest of the wave's own motion is left for the crests.
        let relativeFrequency =
          sqrt(
            9.81 * packetWaveNumber + 7.3e-5 * packetWaveNumber * packetWaveNumber * packetWaveNumber,
          ) - packetWaveNumber * groupSpeed * dot(direction, vec2f(-0.18, 0.98));

        // The last term is a random phase: 24 random bits scaled to one full turn.
        slope +=
          direction * (amplitude
            * fade
            * envelope
            * envelope
            * envelope
            * cos(along * packetWaveNumber - relativeFrequency * time + f32(hashB >> 8u) * 3.7451e-7));
      }
    }

    // Longer waves get weaker, because the solver already carries the longest ones.
    wavelength *= 1.55;
    amplitude *= 0.80;
  }
  return slope * gust;
}
