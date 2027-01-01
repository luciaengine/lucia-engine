// A live page consists of one immutable JPEG and a replaceable list of
// normalized strokes. The companion never sends text through this channel.
export function encodeStrokes(strokes) {
  return strokes.map(({ samples, ink, width = 62 }) => {
    const bytes = new Uint8Array(samples.length * 5);
    const view = new DataView(bytes.buffer);
    for (const [i, [x, y, size]] of samples.entries()) {
      view.setUint16(i * 5, Math.round(x * 65535));
      view.setUint16(i * 5 + 2, Math.round(y * 65535));
      bytes[i * 5 + 4] = Math.round(size * 128);
    }
    return { points: btoa(String.fromCharCode(...bytes)), color: ink.slice(1), width };
  });
}

export function decodeStrokes(strokes) {
  return strokes.map(({ points, color, width }) => {
    const bytes = Uint8Array.from(atob(points), ch => ch.charCodeAt(0));
    const view = new DataView(bytes.buffer);
    const samples = [];
    for (let i = 0; i + 5 <= bytes.length; i += 5)
      samples.push([view.getUint16(i) / 65535, view.getUint16(i + 2) / 65535, bytes[i + 4] / 128]);
    return { samples, ink: '#' + color, width };
  });
}

export function paintStrokes(ctx, strokes) {
  const { width, height } = ctx.canvas;
  const edge = Math.max(width, height);
  ctx.lineCap = 'round';
  for (const stroke of strokes) {
    // Draw the dark rim as one layer so the joins stay filled.
    for (const outline of [true, false]) {
      ctx.strokeStyle = outline ? '#152031' : stroke.ink;
      let [x, y] = stroke.samples[0];
      for (const [nextX, nextY, size] of stroke.samples) {
        ctx.beginPath();
        ctx.moveTo(x * width, y * height);
        ctx.lineTo(nextX * width, nextY * height);
        ctx.lineWidth = Math.max(1.7, (stroke.width ?? 62) * size * edge / 10000) +
          (outline ? Math.max(1, .0034 * edge) : 0);
        ctx.stroke();
        x = nextX;
        y = nextY;
      }
    }
  }
}

export function createLivePen() {
  const panel = document.getElementById('live-pens');
  const list = document.getElementById('pen-pages');
  const options = document.getElementById('pen-sharing');
  const mode = document.getElementById('pen-mode');
  const hint = document.getElementById('pen-scope');
  const seen = new Map();
  let active, ack, revision, allowed = false, timeout;
  function reset() {
    active = ack = undefined;
    mode.value = 'private';
    options.classList.remove('sharing');
    hint.textContent = 'Only your host gets this reference when you send.';
  }
  mode.addEventListener('change', () => {
    if (!allowed || mode.value !== 'live') return reset();
    active = crypto.randomUUID();
    revision = 1;
    options.classList.add('sharing');
    hint.textContent = 'Live with the pen group. Your text stays private until you send.';
  });

  function remove(peer) {
    const card = seen.get(peer);
    card.image?.close();
    card.canvas.width = card.canvas.height = 0;
    card.node.remove();
    seen.delete(peer);
    panel.hidden = !seen.size;
  }
  function clearOthers() {
    clearTimeout(timeout);
    for (const peer of seen.keys()) remove(peer);
  }
  function leave() {
    reset();
    clearOthers();
    allowed = false;
    options.hidden = true;
  }
  function join(state) {
    leave();
    allowed = state.permissions.includes('livePen');
    options.hidden = !allowed;
  }

  function request(file, strokes) {
    if (!allowed || document.hidden) return {};
    const knownInk = Array.from(seen, ([peer, { page, revision }]) => ({ peer, page, revision }));
    const result = { receiveInk: true, knownInk };
    if (active && file) {
      result.drawing = active;
      if (ack !== revision)
        result.ink = { page: active, revision, jpeg: ack ? undefined : file.result.jpeg, strokes: encodeStrokes(strokes) };
    }
    return result;
  }

  async function display(entry) {
    const { peer, page, revision, jpeg, author, strokes } = entry;
    let card = seen.get(peer);
    if (card && card.page !== page) { remove(peer); card = undefined; }
    if (!strokes || card?.revision === revision) return;
    if (!card) {
      if (!jpeg) return;
      const canvas = document.createElement('canvas');
      const node = document.createElement('figure');
      const name = document.createElement('figcaption');
      name.textContent = author;
      node.append(name, canvas);
      card = { node, canvas, page, revision: 0 };
      seen.set(peer, card);
      try {
        const bytes = Uint8Array.from(atob(jpeg), c => c.charCodeAt(0));
        const image = await createImageBitmap(new Blob([bytes], { type: 'image/jpeg' }));
        if (seen.get(peer) !== card) { image.close(); return; }
        card.image = image;
        canvas.width = image.width;
        canvas.height = image.height;
        list.append(node);
        panel.hidden = false;
      } catch {
        if (seen.get(peer) === card) remove(peer);
        return;
      }
    }
    if (!card.image) return;
    const ctx = card.canvas.getContext('2d');
    ctx.drawImage(card.image, 0, 0);
    paintStrokes(ctx, decodeStrokes(strokes));
    card.revision = revision;
  }

  function sync(answer) {
    if (!allowed || document.hidden) return;
    if (!Array.isArray(answer.ink)) {
      if (active) {
        reset();
        hint.textContent = 'Live pen unavailable. Your drawing is private.';
      }
      clearOthers();
      return;
    }
    ack = answer.inkAck?.page === active ? answer.inkAck?.revision : undefined;
    clearTimeout(timeout);
    timeout = setTimeout(clearOthers, 3500);
    for (const peer of seen.keys())
      if (!answer.ink.some(entry => entry.peer === peer)) remove(peer);
    for (const entry of answer.ink) void display(entry);
  }

  document.addEventListener('visibilitychange', () => {
    if (document.hidden) { clearOthers(); reset(); }
  });
  return { join, leave, request, reset, sync, changed() { if (active) ++revision; },
    delay: () => !document.hidden && allowed ? (active || seen.size ? 75 : 150) : 250 };
}
