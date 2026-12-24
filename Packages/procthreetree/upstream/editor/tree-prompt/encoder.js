// Fixed architecture exported by scripts/tree-prompt/train.py. No ONNX/WASM
// download or WebGPU requirement. Only materialise weights on first use.
const width = 128
const vector = (n) => new Float32Array(n)

function linear({ w, b }, x, activation = false) {
  const y = vector(b.length)
  let k = 0
  for (let i = 0; i < y.length; i++) {
    let s = b[i]
    for (let j = 0; j < x.length; j++) s += x[j] * w[k++]
    // tanh GELU approximation
    y[i] = activation ? 0.5 * s * (1 + Math.tanh(0.79788456 * s * (1 + 0.044715 * s * s))) : s
  }
  return y
}

function normalize({ w, b }, x, residual, offset = 0) {
  let mean = 0
  const y = vector(width)
  for (let j = 0; j < width; j++) mean += y[j] = x[j] + residual[offset + j]
  mean /= width
  let variance = 0
  for (const v of y) variance += (v - mean) ** 2
  const inv = 1 / Math.sqrt(variance / width + 1e-12)
  for (let j = 0; j < width; j++) y[j] = (y[j] - mean) * inv * w[j] + b[j]
  return y
}

function attend(q, qkv) {
  const out = vector(width)
  const scores = vector(qkv.length)
  for (let start = 0; start < width; start += 64) {
    let max = -Infinity
    for (let i = 0; i < qkv.length; i++) {
      let dot = 0
      const k = qkv[i]
      for (let j = start; j < start + 64; j++) dot += q[j] * k[width + j]
      scores[i] = dot / 8
      max = Math.max(max, scores[i])
    }
    let sum = 0
    for (let i = 0; i < qkv.length; i++) sum += scores[i] = Math.exp(scores[i] - max)
    for (let i = 0; i < qkv.length; i++) {
      const scale = scores[i] / sum
      const v = qkv[i]
      for (let j = start; j < start + 64; j++) out[j] += v[2 * width + j] * scale
    }
  }
  return out
}

function pieces(word, vocab) {
  const ids = []
  while (word) {
    let n = word.length
    const prefix = ids.length ? '##' : ''
    while (n && !vocab.has(prefix + word.slice(0, n))) n--
    if (!n) return [vocab.get('[UNK]')]
    ids.push(vocab.get(prefix + word.slice(0, n)))
    word = word.slice(n)
  }
  return ids
}

export function loadEncoder(bytes) {
  const data = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength)
  if (data.getUint32(0) !== 0x54474232) throw Error('Invalid tree model')
  let offset = 8 + data.getUint32(4, true)
  const {
    length,
    vocab: tokens,
    labels,
    design,
  } = JSON.parse(new TextDecoder().decode(bytes.subarray(8, offset)))
  const vocab = new Map(tokens.map((token, i) => [token, i]))
  function floats(n) {
    const v = vector(n)
    for (let i = 0; i < n; i++, offset += 4) v[i] = data.getFloat32(offset, true)
    return v
  }
  function matrix(rows, cols = width) {
    const scale = floats(rows)
    const w = vector(rows * cols)
    let k = 0
    for (let i = 0; i < rows; i++) {
      for (let j = 0; j < cols; j++) w[k++] = data.getInt8(offset++) * scale[i]
    }
    return w
  }
  const dense = (rows, cols) => ({ w: matrix(rows, cols), b: floats(rows) })
  const norm = () => ({ w: floats(width), b: floats(width) })
  const word = matrix(tokens.length)
  const pos = matrix(length)
  const embeddingNorm = norm()
  const layers = Array.from({ length: 2 }, () => ({
    qkv: dense(384),
    out: dense(width),
    norm1: norm(),
    fc1: dense(512),
    fc2: dense(width, 512),
    norm2: norm(),
  }))
  const head = dense(labels.length)
  const donors = Object.entries(design.choices)
  const fields = Object.entries(design.fields)
  const designHead = dense(
    donors.reduce((n, [, choices]) => n + choices.length, 0) + fields.length + design.colours.length * 3,
  )
  if (offset !== bytes.byteLength) throw Error('Unexpected tree model length')

  // Three categorical predictions followed by continuous shape, surface
  // and sRGB values. Only run this head for a recognised creative cue.
  function predictDesign(state) {
    const logits = linear(designHead, state)
    let start = 0
    const sources = {}
    const controls = {}
    let baseScores
    for (const [role, choices] of donors) {
      const scores = logits.subarray(start, start + choices.length)
      if (role === 'base') baseScores = { choices, scores }
      sources[role] = choices[scores.indexOf(Math.max(...scores))]
      start += choices.length
    }
    const unit = () => 1 / (1 + Math.exp(-logits[start++]))
    for (const [key, [min, max]] of fields) controls[key] = min + (max - min) * unit()
    for (const key of design.colours) controls[key] = [unit(), unit(), unit()]
    return { sources, controls, baseScores }
  }

  return function predict(words) {
    const ids = [vocab.get('[CLS]')]
    const owners = [-1]
    for (const [i, token] of words.entries()) {
      const parts = pieces(token, vocab)
      if (ids.length + parts.length >= length) return null
      for (const part of parts) {
        ids.push(part)
        owners.push(i)
      }
    }
    ids.push(vocab.get('[SEP]'))
    let states = ids.map((id, i) =>
      normalize(embeddingNorm, word.subarray(id * width, (id + 1) * width), pos, i * width),
    )
    for (const layer of layers) {
      const qkv = states.map((x) => linear(layer.qkv, x))
      states = states.map((x, i) => {
        const a = normalize(layer.norm1, linear(layer.out, attend(qkv[i], qkv)), x)
        return normalize(layer.norm2, linear(layer.fc2, linear(layer.fc1, a, true)), a)
      })
    }
    return owners.map((index, i) => {
      const logits = linear(head, states[i])
      const max = Math.max(...logits)
      const score = 1 / logits.reduce((sum, v) => sum + Math.exp(v - max), 0)
      const tag = labels[logits.indexOf(max)]
      const concept = tag.startsWith('design/') ? predictDesign(states[i]) : undefined
      return { index, tag, score, unknown: ids[i] === vocab.get('[UNK]'), concept }
    })
  }
}
