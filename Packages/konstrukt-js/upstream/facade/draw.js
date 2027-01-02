/** Even draws from 0 to 1 for whole numbers. */
export const draw = (a, b = 0) => { let h = Math.imul(a + 374761393, 668265263) ^ Math.imul(b + 982451653, 1274126177); h = Math.imul(h ^ h >>> 13, 1274126177); return ((h ^ h >>> 16) >>> 0) / 4294967296 }
