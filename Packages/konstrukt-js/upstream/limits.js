export function measures(values, min = -100000, max = 100000) {
  for (const [name, value] of Object.entries(values)) {
    if (!Number.isFinite(value) || value < min || value > max) throw new RangeError(`Choose ${name} between ${min} and ${max}.`)
  }
}

export function counts(values, min = 1, max = 1024) {
  for (const [name, value] of Object.entries(values)) {
    if (!Number.isInteger(value) || value < min || value > max) throw new RangeError(`Choose a whole number for ${name} between ${min} and ${max}.`)
  }
}
