// All exports are independent of any terrain owner, DOM or input controller.
export {createGroundEffects, materialKinds} from './particles.js';
export {impactWaves, impulseNormals, maxRings} from './rings.js';
export {fillStep, footSound, duration} from './foot-sound.js';
export {createSoles} from './soles.js';
export {footfallStream} from './gait.js';
export {tyreStream, wheelContactPoint} from './tyres.js';
export {imprintFromContact,imprintTile,imprintFilmGLSL,waterLife,mudLife,snowLife} from './imprints.js';
export {createGroundContacts} from './contacts.js';
export {createPickup, pieceState} from './pickup.js';
export { createTerrainTracks } from './terrain/index.js'
export { createSurfaceMarks, surfaceMarksGLSL } from './marks.js'
