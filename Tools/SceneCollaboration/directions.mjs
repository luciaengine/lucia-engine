import { createLivePen, encodeStrokes, paintStrokes } from './live-pen.mjs';

// References use a downscaled picture or contact sheet. Sending an unmarked copy is optional.
export function frameTimes(durationMs) {
  if (!Number.isFinite(durationMs) || durationMs < 10 || durationMs > 120000)
    throw new Error('Choose a clip up to two minutes long.');
  return Array.from({ length: 6 }, (_, index) => Math.round(durationMs * (5 + 18 * index) / 100));
}

export function movePoint(point, delta) {
  return point.map((axis, i) => Math.min(1, Math.max(0, axis + delta[i] * .04)));
}

export function controllerEdges(previous, held) {
  if (!previous) return [];
  return held.flatMap((down, i) => down && !previous[i] ? [i] : []);
}

function until(element, event) {
  return new Promise((resolve, reject) => {
    const stopped = new AbortController();
    const timer = setTimeout(fail, 12000);
    function done() {
      clearTimeout(timer);
      stopped.abort();
    }
    function fail() {
      done();
      reject(new Error('Cannot read this file. Try a different picture or clip.'));
    }
    element.addEventListener(event, () => { done(); resolve(); }, { signal: stopped.signal });
    element.addEventListener('error', fail, { signal: stopped.signal });
  });
}

function scaledSize(width, height, limit) {
  if (!width || !height || width * height > 36000000)
    throw new Error('Choose a smaller picture or a lower resolution clip.');
  const scale = Math.min(1, limit / Math.max(width, height));
  return [Math.max(1, Math.round(width * scale)), Math.max(1, Math.round(height * scale))];
}

async function makeReference(file) {
  const clip = file.type.startsWith('video/');
  if (!clip && !['image/png', 'image/jpeg', 'image/webp'].includes(file.type))
    throw new Error('Choose a PNG, JPEG, WebP or a playable video.');
  if (file.size > (clip ? 256 : 32) * 1024 * 1024)
    throw new Error('Use an image under 32 MB or a video under 256 MB.');
  const url = URL.createObjectURL(file);
  const source = document.createElement(clip ? 'video' : 'img');
  const sheet = document.createElement('canvas');
  const ctx = sheet.getContext('2d', { alpha: false });
  const result = { kind: clip ? 'video' : 'image' };
  try {
    if (clip) {
      source.muted = true;
      source.preload = 'auto';
      source.playsInline = true;
      const loaded = until(source, 'loadeddata');
      source.src = url;
      await loaded;
      result.timesMs = frameTimes(source.duration * 1000);
      const [width, height] = scaledSize(source.videoWidth, source.videoHeight, 448);
      sheet.width = width * 3;
      sheet.height = height * 2;
      for (const [i, time] of result.timesMs.entries()) {
        const ready = until(source, 'seeked');
        source.currentTime = time / 1000;
        await ready;
        ctx.drawImage(source, i % 3 * width, Math.floor(i / 3) * height, width, height);
      }
    } else {
      const loaded = until(source, 'load');
      source.src = url;
      await loaded;
      [sheet.width, sheet.height] = scaledSize(source.naturalWidth, source.naturalHeight, 1280);
      ctx.drawImage(source, 0, 0, sheet.width, sheet.height);
    }
    result.jpeg = encodeSheet(sheet);
    return { result, sheet };
  } finally {
    source.removeAttribute('src');
    if (clip) source.load();
    URL.revokeObjectURL(url);
  }
}

// The file is immutable. Keep ink on this device until Send, then flatten a
// copy. A captured pointer owns the stroke even when the pen leaves the image.
export function penSample(rect, event) {
  const x = (event.clientX - rect.left) / rect.width;
  const y = (event.clientY - rect.top) / rect.height;
  const clamp = value => Math.max(0, Math.min(1, value));
  const size = event.pointerType === 'pen' && event.pressure > 0 ? .55 + clamp(event.pressure) : 1;
  return [clamp(x), clamp(y), size];
}

function createPen(canvas, redraw, locked) {
  const get = id => document.getElementById(id);
  const pen = get('pen');
  const undo = get('undo-stroke');
  const clear = get('clear-ink');
  const strokes = [];
  let active, frame, ignoreClick = false;
  function paint(ctx) { paintStrokes(ctx, strokes); }
  function update() {
    undo.disabled = clear.disabled = !strokes.length || active !== undefined || locked();
    pen.disabled = get('ink').disabled = active !== undefined || locked();
  }
  function reset() {
    cancelAnimationFrame(frame);
    frame = active = undefined;
    strokes.length = 0;
    ignoreClick = false;
    canvas.classList.remove('drawing');
    pen.setAttribute('aria-pressed', 'false');
    update();
  }
  pen.addEventListener('click', () => {
    pen.setAttribute('aria-pressed', String(canvas.classList.toggle('drawing')));
    ignoreClick = false;
    redraw();
  });
  undo.addEventListener('click', () => { strokes.pop(); redraw(); update(); });
  clear.addEventListener('click', () => { strokes.length = 0; redraw(); update(); });

  function countPoints() {
    return strokes.reduce((total, stroke) => total + stroke.samples.length, 0);
  }
  function sample(event) {
    if (active === undefined || active !== event.pointerId) return;
    const { samples } = strokes.at(-1);
    const rect = canvas.getBoundingClientRect();
    let left = 8192 - countPoints();
    const events = event.getCoalescedEvents?.();
    for (const part of events?.length ? events : [event]) {
      const point = penSample(rect, part);
      const previous = samples.at(-1);
      if (previous && Math.hypot((point[0] - previous[0]) * canvas.width,
        (point[1] - previous[1]) * canvas.height) < 1) continue;
      if (left <= 0) break;
      samples.push(point);
      --left;
    }
    frame ??= requestAnimationFrame(() => { frame = undefined; redraw(); });
  }
  canvas.addEventListener('pointerdown', event => {
    if (active !== undefined || locked()) return;
    ignoreClick = event.pointerType === 'pen' || canvas.classList.contains('drawing');
    if (!ignoreClick || event.button !== 0) return;
    if (strokes.length >= 128 || countPoints() >= 8192) {
      get('direction-notice').textContent = 'Undo a mark or clear the pen to keep drawing.';
      return;
    }
    event.preventDefault();
    canvas.setPointerCapture(event.pointerId);
    active = event.pointerId;
    strokes.push({ ink: get('ink').value, samples: [] });
    sample(event);
    update();
  });
  canvas.addEventListener('pointermove', sample);
  function finish(event) {
    if (active === undefined || event.pointerId !== active) return;
    if (event.type === 'pointerup') sample(event);
    else strokes.pop();
    active = undefined;
    cancelAnimationFrame(frame);
    frame = undefined;
    redraw();
    update();
  }
  for (const name of ['pointerup', 'pointercancel', 'lostpointercapture']) canvas.addEventListener(name, finish);
  return { paint, strokes, reset, update, marked: () => strokes.length > 0,
    drawing: () => active !== undefined, consumesClick: () => ignoreClick };
}

function encodeSheet(sheet) {
  for (const quality of [.84, .68, .5, .35]) {
    const image = sheet.toDataURL('image/jpeg', quality);
    if (image.startsWith('data:image/jpeg;base64,') && image.length <= 256 * 1024)
      return image.split(',')[1];
  }
  throw new Error('The preview is too large. Crop the image or choose another clip.');
}

export function createDirections(post) {
  const get = id => document.getElementById(id);
  const form = get('direction-form');
  const text = get('direction-text');
  const send = get('send-direction');
  const notice = get('direction-notice');
  const input = get('reference');
  const canvas = get('reference-canvas');
  const original = get('share-original');
  const inputs = new Set();
  original.checked = false;
  original.addEventListener('change', () => { id = null; });
  get('pen-mode').addEventListener('change', () => { id = null; });
  const speech = globalThis.speechSynthesis;
  const hear = get('hear-replies');
  const read = get('read-reply');
  const dictate = get('dictate');
  const pad = get('pad');
  const Recognition = globalThis.SpeechRecognition ?? globalThis.webkitSpeechRecognition;
  let state, file, recording, speaking, lastReply = '';
  let loading = false, sending = false, waiting = false, loadId = 0;
  let id, history = '', received = new Set();
  let padFrame, previous = [], preset = 0;
  const live = createLivePen();
  const pen = createPen(canvas, () => {
    live.changed();
    showPoint(file?.result.point);
  }, () => !file || sending);
  const presets = ['Make movement more responsive.', 'Slow this part down.',
    'Use these colors and shapes.', 'Adjust the sound here.', 'Run this playtest again.'];
  dictate.hidden = get('mic-help').hidden = !Recognition;
  get('hear-option').hidden = !speech;
  pad.hidden = !navigator.getGamepads;

  function update() {
    send.disabled = !state || loading || sending || waiting || !!recording || !text.value.trim();
    send.textContent = waiting ? 'Awaiting reply' : sending ? 'Sending…' : 'Send to host';
    input.disabled = sending;
    original.disabled = sending;
    pen.update();
    get("pen-mode").disabled = sending;
    text.readOnly = sending;
    read.hidden = !speech || !lastReply;
    read.textContent = speaking ? 'Stop speech' : 'Read last';
    dictate.disabled = sending;
    dictate.textContent = recording ? 'Finish dictation' : 'Dictate';
    dictate.setAttribute('aria-pressed', String(!!recording));
  }

  function cancelSpeech() {
    if (speaking) speech?.cancel();
    speaking = null;
    update();
  }

  function speak() {
    if (!speech || !lastReply || recording) return;
    cancelSpeech();
    const line = new SpeechSynthesisUtterance(lastReply);
    speaking = line;
    line.onend = line.onerror = () => {
      if (line === speaking) { speaking = null; update(); }
    };
    speech.speak(line);
    update();
  }

  function append(value, source) {
    if (sending) return;
    const next = [text.value.trimEnd(), value.trim()].filter(Boolean).join(' ');
    if (next.length > text.maxLength) {
      notice.textContent = 'Shorten the direction before adding more text.';
      return;
    }
    id = null;
    inputs.add(source);
    text.value = next;
    update();
  }

  dictate.addEventListener('click', () => {
    if (recording) return recording.stop();
    if (!state || !Recognition) return;
    cancelSpeech();
    const mic = new Recognition();
    mic.lang = navigator.language;
    recording = mic;
    mic.onresult = event => {
      if (recording === mic) append(event.results[event.resultIndex][0].transcript, 'Voice');
    };
    mic.onerror = () => {
      if (recording === mic) notice.textContent = 'Dictation unavailable. You can still type a direction.';
    };
    mic.onend = () => {
      if (recording === mic) { recording = null; update(); }
    };
    try { mic.start(); }
    catch {
      recording = null;
      notice.textContent = 'Allow the browser to use the microphone for dictation.';
    }
    update();
  });
  hear.addEventListener('change', () => { if (!hear.checked) cancelSpeech(); });
  read.addEventListener('click', () => speaking ? cancelSpeech() : speak());
  text.addEventListener('input', () => {
    id = null;
    if (text.value.trim()) inputs.add('Keyboard');
    else inputs.clear();
    update();
  });

  function showPoint(point) {
    if (!file || sending) return;
    id = null;
    const { result, sheet } = file;
    if (point) result.point = point;
    else delete result.point;
    canvas.width = sheet.width;
    canvas.height = sheet.height;
    const ctx = canvas.getContext('2d');
    ctx.drawImage(sheet, 0, 0);
    pen.paint(ctx);
    if (point) {
      const unit = Math.max(1, Math.max(sheet.width, sheet.height) / 520);
      ctx.beginPath();
      ctx.arc(point[0] * sheet.width, point[1] * sheet.height, unit * 8, 0, Math.PI * 2);
      ctx.strokeStyle = '#14191f';
      ctx.lineWidth = unit * 5;
      ctx.stroke();
      ctx.strokeStyle = '#ffcb74';
      ctx.lineWidth = unit * 3;
      ctx.stroke();
    }
    get('clear-point').hidden = !point;
    get('include-original').hidden = !pen.marked();
    if (!pen.marked()) original.checked = false;
    const caption = file.frame ? 'Game frame ' + file.frame.tick : result.timesMs ? 'Six frames in order' : 'Picture';
    get('preview-info').textContent = caption + (point
      ? ' · Focus at ' + point.map(v => Math.round(v * 100) + '%').join(', ')
      : canvas.classList.contains('drawing') ? ' · Draw on this copy.' : ' · Select a point or draw with the pen.');
  }

  function clearFile() {
    ++loadId;
    loading = false;
    id = null;
    input.value = '';
    original.checked = false;
    get('include-original').hidden = true;
    file = null;
    pen.reset();
    live.reset();
    canvas.width = 0;
    canvas.height = 0;
    get('preview').hidden = true;
    update();
  }

  async function displayFile(picked) {
    if (!picked || !state || sending) return;
    clearFile();
    const current = loadId;
    loading = true;
    notice.textContent = 'Preparing the preview on this device…';
    update();
    try {
      const reference = await makeReference(picked);
      if (loadId !== current) return;
      file = reference;
      showPoint();
      get('preview').hidden = false;
      notice.textContent = '';
    } catch (error) {
      if (loadId === current) notice.textContent = error.message;
    } finally {
      if (loadId === current) { loading = false; update(); }
    }
  }

  input.addEventListener('change', () => void displayFile(input.files[0]));
  form.addEventListener('paste', event => {
    const pasted = event.clipboardData?.files[0];
    if (pasted) {
      event.preventDefault();
      void displayFile(pasted);
    }
  });
  form.addEventListener('dragover', event => {
    if (event.dataTransfer.types.includes('Files')) {
      event.preventDefault();
      form.classList.add('dragging');
    }
  });
  form.addEventListener('dragleave', event => {
    if (!form.contains(event.relatedTarget)) form.classList.remove('dragging');
  });
  form.addEventListener('drop', event => {
    form.classList.remove('dragging');
    if (event.dataTransfer.files.length) {
      event.preventDefault();
      void displayFile(event.dataTransfer.files[0]);
    }
  });

  get('remove-reference').addEventListener('click', () => { if (!sending) clearFile(); });
  get('clear-point').addEventListener('click', () => showPoint());
  canvas.addEventListener('click', event => {
    const rect = canvas.getBoundingClientRect();
    if (!pen.consumesClick() && rect.width && rect.height && event.detail)
      showPoint([(event.clientX - rect.left) / rect.width, (event.clientY - rect.top) / rect.height]);
  });
  canvas.addEventListener('keydown', event => {
    const delta = { ArrowUp: [0, -1], ArrowRight: [1, 0], ArrowDown: [0, 1], ArrowLeft: [-1, 0] }[event.key];
    if (file && delta) {
      event.preventDefault();
      showPoint(movePoint(file.result.point ?? [.5, .5], delta));
    }
  });

  function padAction(index) {
    if (index === 0) append(presets[preset], 'Controller');
    if (index === 1) showPoint();
    if (index === 2) speaking ? cancelSpeech() : speak();
    if (index === 4 || index === 5 || (!file && index >= 12 && index <= 15))
      preset = (preset + presets.length + ([4, 12, 14].includes(index) ? -1 : 1)) % presets.length;
    if (file && index >= 12 && index <= 15)
      showPoint(movePoint(file.result.point ?? [.5, .5], [[0, -1], [0, 1], [-1, 0], [1, 0]][index - 12]));
  }

  function pollPads() {
    if (!state || pad.getAttribute('aria-pressed') !== 'true') return;
    let active = 0;
    const fresh = [];
    if (!document.hidden && document.hasFocus()) {
      for (const device of navigator.getGamepads()) {
        if (!device || !device.connected || device.mapping !== 'standard') continue;
        ++active;
        const held = device.buttons.map(button => button.pressed);
        for (const index of controllerEdges(previous[device.index], held)) padAction(index);
        fresh[device.index] = held;
      }
    }
    previous = fresh;
    const help = active ? 'Bumpers select · A adds “' + presets[preset] +
      '” · D-pad moves the point · B clears it · X reads a reply' : 'Press a button on a standard controller to connect.';
    if (get('pad-help').textContent !== help) get('pad-help').textContent = help;
    padFrame = requestAnimationFrame(pollPads);
  }

  function togglePad(enabled) {
    cancelAnimationFrame(padFrame);
    previous = [];
    pad.setAttribute('aria-pressed', String(enabled));
    pad.textContent = enabled ? 'Stop controller' : 'Use controller';
    get('pad-help').hidden = !enabled;
    if (enabled) pollPads();
  }
  pad.addEventListener('click', () => togglePad(pad.getAttribute('aria-pressed') !== 'true'));

  form.addEventListener('submit', async event => {
    event.preventDefault();
    if (!state || send.disabled || pen.drawing()) return;
    const current = state;
    sending = true;
    id ??= crypto.randomUUID();
    update();
    try {
      let reference = file?.result;
      if (file?.frame) reference = { ...reference, frame: file.frame.tick };
      if (pen.marked()) {
        const copy = document.createElement('canvas');
        copy.width = file.sheet.width;
        copy.height = file.sheet.height;
        const ctx = copy.getContext('2d');
        ctx.drawImage(file.sheet, 0, 0);
        pen.paint(ctx);
        reference = { ...reference, jpeg: encodeSheet(copy), strokes: encodeStrokes(pen.strokes),
          penMode: get('pen-mode').value === 'live' ? 'live' : 'send' };
        if (original.checked) {
          reference.shareOriginal = true;
          reference.originalJpeg = file.result.jpeg;
        }
      }
      const prefix = (file?.frame ? '[Game frame ' + file.frame.tick + '] ' : '') +
        (pen.marked() ? '[Pen marks] ' : '');
      if (prefix.length + text.value.trim().length > text.maxLength)
        throw new Error('Shorten the direction to leave room for the preview label.');
      const delivered = await post(current, 'direction', {
        session: current.session, requestId: id, text: prefix + text.value.trim(), reference,
        input: inputs.size > 1 ? 'Mixed' : inputs.values().next().value ?? 'Keyboard',
      });
      if (current !== state) return;
      waiting = !received.has(delivered.id);
      text.value = '';
      inputs.clear();
      clearFile();
      notice.textContent = waiting ? 'Sent privately to the host.' : 'The host replied.';
    } catch (error) {
      if (current === state) notice.textContent = error.message;
    } finally {
      if (current === state) { sending = false; update(); }
    }
  });

  function sync(lines) {
    if (!state || !Array.isArray(lines) || JSON.stringify(lines) === history) return;
    history = JSON.stringify(lines);
    const list = get('exchanges');
    list.replaceChildren();
    waiting = false;
    for (const line of lines) {
      const item = document.createElement('li');
      const name = document.createElement('strong');
      name.textContent = 'You';
      const request = document.createElement('span');
      request.textContent = line.text;
      item.append(name, request);
      if (line.reply) {
        const label = document.createElement('strong');
        label.className = 'reply';
        label.textContent = 'Host';
        const reply = document.createElement('span');
        reply.textContent = line.reply;
        item.append(label, reply);
        if (!received.has(line.id)) {
          lastReply = line.reply;
          notice.textContent = 'The host replied.';
          if (hear.checked) speak();
        }
      } else {
        waiting = true;
      }
      list.append(item);
    }
    received = new Set(lines.filter(line => line.reply).map(line => line.id));
    list.scrollTop = list.scrollHeight;
    update();
  }

  function leave() {
    state = null;
    const mic = recording;
    recording = null;
    mic?.abort();
    togglePad(false);
    cancelSpeech();
    clearFile();
    history = lastReply = notice.textContent = '';
    received.clear();
    inputs.clear();
    sending = waiting = false;
    preset = 0;
    form.reset();
    form.classList.remove('dragging');
    get('exchanges').replaceChildren();
    get('directions').hidden = true;
    update();
  }

  function join(connection) {
    leave();
    state = connection;
    get('directions').hidden = false;
    update();
  }

  function mark(source, frame, point) {
    if (!state || sending) return;
    if (file || loading) {
      notice.textContent = 'Remove the current reference before choosing a game frame.';
      get('preview').scrollIntoView({ block: 'nearest' });
      return;
    }
    const sheet = document.createElement('canvas');
    sheet.width = source.width;
    sheet.height = source.height;
    sheet.getContext('2d').drawImage(source, 0, 0);
    file = { frame, sheet, result: { kind: 'image', jpeg: frame.jpeg } };
    showPoint(point);
    get('preview').hidden = false;
    notice.textContent = '';
    update();
    if (!point) get('pen').click();
    canvas.focus();
  }

  return { join, sync, leave, mark, live, inkRequest: () => live.request(file, pen.strokes) };
}

// Game View is a low-rate sample of the game render target. It never uses a
// screen capture or the microphone/camera connection.
export function createGamePanel(directions) {
  const get = id => document.getElementById(id);
  const panel = get('game-panel');
  const toggle = get('watch-game');
  const canvas = get('game-frame');
  const caption = get('game-info');
  const pin = get('mark-game');
  const settings = get('game-pointers');
  const sharing = get('send-pointer');
  const visible = get('see-pointers');
  const layer = get('game-cursors');
  let watching = false, canMark = false, current, generation = 0, timeout;
  let allowed = false, point, pointerTimeout;
  const markers = new Map();

  function pointers(others = []) {
    clearTimeout(pointerTimeout);
    if (!current || !allowed || !visible.checked) others = [];
    for (const [id, label] of markers) {
      if (others.some(marker => marker.id === id)) continue;
      label.remove();
      markers.delete(id);
    }
    for (const { id, name, x, y } of others) {
      let label = markers.get(id);
      if (!label) {
        label = document.createElement('span');
        label.textContent = name;
        label.className = 'game-cursor';
        layer.append(label);
        markers.set(id, label);
      }
      label.style.left = x * 100 + '%';
      label.style.top = y * 100 + '%';
      label.classList.toggle('left', x > .62);
      label.classList.toggle('above', y > .7);
    }
    if (others.length) pointerTimeout = setTimeout(pointers, 2000);
  }

  function move(event) {
    if (!current || !allowed || !sharing.checked) return;
    const rect = canvas.getBoundingClientRect();
    if (rect.width && rect.height) {
      const [x, y] = penSample(rect, event);
      point = { x, y };
    }
  }
  canvas.addEventListener('pointermove', move);
  canvas.addEventListener('pointerdown', move);
  canvas.addEventListener('pointerleave', () => { point = undefined; });
  canvas.addEventListener('pointercancel', () => { point = undefined; });
  sharing.addEventListener('change', () => { point = undefined; });
  visible.addEventListener('change', () => pointers());
  addEventListener('blur', () => { point = undefined; });

  function clear() {
    ++generation;
    clearTimeout(timeout);
    current = point = undefined;
    pointers();
    pin.hidden = canvas.hidden = true;
    settings.hidden = true;
    canvas.width = canvas.height = 0;
    caption.textContent = watching ? 'Waiting for the host to play…' : 'Watch occasional frames from the game.';
  }
  function setWatching(enabled) {
    watching = enabled;
    if (!watching) sharing.checked = false;
    toggle.textContent = enabled ? 'Stop watching' : 'Watch game';
    toggle.setAttribute('aria-pressed', String(watching));
    clear();
  }
  toggle.addEventListener('click', () => setWatching(!watching));
  document.addEventListener('visibilitychange', () => { if (document.hidden) clear(); });
  pin.addEventListener('click', () => { if (canMark && current) directions.mark(canvas, current); });
  canvas.addEventListener('click', event => {
    if (canMark && current) directions.mark(canvas, current, penSample(canvas.getBoundingClientRect(), event).slice(0, 2));
  });

  async function sync(sample, others) {
    if (!watching || document.hidden) return;
    if (!sample) return clear();
    clearTimeout(timeout);
    timeout = setTimeout(clear, 3500);
    if (current?.id === sample.id) return pointers(others);
    const serial = ++generation;
    try {
      if (!sample.jpeg || sample.jpeg.length > 256 * 1024) return clear();
      const bytes = Uint8Array.from(atob(sample.jpeg), c => c.charCodeAt(0));
      const bitmap = await createImageBitmap(new Blob([bytes], { type: 'image/jpeg' }));
      try {
        if (serial !== generation) return;
        canvas.width = bitmap.width;
        canvas.height = bitmap.height;
        canvas.getContext('2d').drawImage(bitmap, 0, 0);
        canvas.hidden = false;
        current = sample;
        settings.hidden = !allowed;
        pointers(others);
        caption.textContent = 'Game frame ' + sample.tick;
        pin.hidden = !canMark;
      } finally { bitmap.close(); }
    } catch { if (serial === generation) clear(); }
  }

  return {
    join(state) {
      panel.hidden = !state.permissions.includes('gameView') || state.role === 'host';
      canMark = state.permissions.includes('directions');
      allowed = state.permissions.includes('cursors');
      visible.checked = true;
      canvas.classList.toggle('can-mark', canMark);
      setWatching(false);
    },
    leave() { setWatching(false); panel.hidden = true; },
    request() {
      if (!watching || document.hidden) return {};
      return { watchGame: true, lastFrame: current?.id, seePointers: allowed && visible.checked,
        gameCursor: allowed && sharing.checked ? point : undefined };
    },
    delay: () => current && allowed && (sharing.checked || visible.checked) ? 70 : Infinity,
    sync,
  };
}
