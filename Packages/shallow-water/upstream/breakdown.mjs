// Reading order follows the film. Each diagram is drawn in a 24 × 24 box.
const layers = [
  ['bed', 'Transparency', 'Light passes through the surface to reveal the pond bed.',
    'M2 7q2.5-2 5 0t5 0t5 0t5 0M2 20h20M3 20a6 6 0 0 1 12 0m0-2q4-7 6 2'],
  ['depth', 'Absorption', 'Red fades faster than blue as light travels through water.',
    'M2 4h20M5 8v4m7-4v8m7-8v12M5 15v.4m7 3.6v.4m7 3v.1'],
  ['reflection', 'Reflections', 'A mirrored camera captures the ball and the forest.',
    'M2 12h20M4 9l5-6 4 5 3-3 4 4M4 15l5 6 4-5 3 3 4-4'],
  ['fresnel', 'Fresnel effect', 'Reflections strengthen as you look across the water.',
    'M2 19h20M2 11l10 5 10-5M12 3v2m0 3v2m0 3v2M17 10l5 1-2 4'],
  ['waves', 'Waves', 'The simulation lifts the surface and bends the reflection.',
    'M2 12q4 0 6-6t6 0 8 6M2 18q3 1 6-2t6 0 8 2'],
  ['refraction', 'Refraction', 'The moving surface bends your view of the stones below.',
    'M2 10q5-2 10 0t10 0M4 2l8 8 3 12M12 10l2 2m3 3 1 1m3 3 .5.5'],
  ['caustics', 'Caustics', 'Cell edges draw sunlight on the rocks. Splashes add rings.',
    'M2 5l6 6-5 7m5-7 7-3 5-6m-5 6 3 7 4 2m-4-2-6 7m-4-11 4 11m3-14-5-6'],
  ['micro', 'Fine ripples', 'Small changes in surface angle break up the reflections.',
    'M2 6q2-2 5 0t5 0t5 0t5 0M5 12q2-2 5 0t5 0t5 0M2 18q2-2 5 0t5 0t5 0t5 0'],
  ['glints', 'Sunlight', 'Ripples catch the sun and light filters through the trees.',
    'M10 3q0 8-8 8 8 0 8 9 0-9 8-9-8 0-8-8zM19 2v5m-2.5-2.5h5M19 16v5m-2.5-2.5h5'],
  ['foam', 'Foam', 'Breaking waves leave short-lived patches of trapped air.',
    'M2 17q3-2 5 0t5 0t5 0t5 0M3 16a4 4 0 0 1 6-5 5 5 0 0 1 10 0 3 3 0 0 1 2 5M7 5a1.5 1.5 0 1 1-3 0 1.5 1.5 0 0 1 3 0'],
  ['spray', 'Spray', 'Sheets of water rise, stretch and break into droplets.',
    'M2 19h5Q7 10 3 9q6 0 9 6 3-6 9-6-4 1-4 10h5M7 5v.7M13 2v1M18 5v.7'],
];
const startingView = ['Realistic water', 'Drag to orbit · Tap to splash · Drag the ball'];
const flat = ['Flat color', 'Start with a blue surface and no water effects.'];
const introSeconds = 1.7;
const stepSeconds = 2.55;
const blendSeconds = .24;
const impacts = {waves:.45, refraction:1.22, caustics:.6, foam:1.24, spray:.44};

// A tour changes only the visible contributions. The pond keeps simulating
// while the user pauses, interrupts or changes the camera.
export function breakdown(uniforms, onStep, disturb) {
  const panel = document.querySelector('aside');
  const expand = document.querySelector('#expand');
  const list = document.querySelector('#layers');
  const rows = document.querySelector('#rows');
  const all = document.querySelector('#all');
  const play = document.querySelector('#play');
  const title = document.querySelector('h1');
  const description = document.querySelector('#description');
  const compact = matchMedia('(max-width: 940px), (max-height: 620px)');
  const drawer = matchMedia('(max-width: 665px) and (min-height: 481px)');
  const panelHead = document.querySelector('#panel-head');
  const reduced = matchMedia('(prefers-reduced-motion: reduce)');
  const controls = new Map();
  let stage = null, running = false, elapsed = 0, replay = false;
  let blending = false;

  function disclose(open) {
    if (!open && panel.contains(document.activeElement)) expand.focus({preventScroll:true});
    expand.setAttribute('aria-expanded', String(open));
    panel.classList.toggle('open',open);
    list.inert = !open;
  }
  function positionMaster() {
    (drawer.matches ? rows : panelHead).append(all);
  }
  drawer.onchange = positionMaster;
  disclose(!compact.matches);
  expand.onclick = () => disclose(list.inert);
  compact.onchange = () => disclose(!compact.matches);
  document.addEventListener('pointerdown', event => {
    if (compact.matches && !panel.contains(event.target) && !list.inert) disclose(false);
  });
  document.addEventListener('keydown', event => {
    if (event.key !== 'Escape') return;
    if (stage !== null) finish();
    else disclose(false);
  });

  for (const [key, name, detail, path] of layers) {
    const row = document.createElement('label');
    const icon = document.createElementNS('http://www.w3.org/2000/svg','svg');
    icon.setAttribute('viewBox','0 0 24 24');
    icon.setAttribute('aria-hidden','true');
    const diagram = document.createElementNS(icon.namespaceURI,'path');
    diagram.setAttribute('d',path);
    icon.append(diagram);
    const input = document.createElement('input');
    input.type = 'checkbox';
    input.role = 'switch';
    input.id = key;
    input.checked = true;
    input.setAttribute('aria-description',detail);
    row.title = detail;
    row.append(icon, name, input);
    rows.append(row);
    controls.set(key,input);
    input.onchange = () => {
      if (stage !== null) finish();
      sync();
      if (input.checked && key in impacts) disturb(key);
    };
  }
  positionMaster();
  // These effects have no visible surface to act on without their parent.
  // Keep the reader's selections when hiding and restoring a parent.
  function sync() {
    for (const [key, input] of controls) {
      const parent = key === 'fresnel' ? 'reflection'
        : ['depth','caustics','refraction'].includes(key) ? 'bed' : null;
      input.disabled = !!parent && !controls.get(parent).checked;
      input.parentElement.title = input.disabled
        ? 'Enable ' + controls.get(parent).parentElement.textContent + ' first.'
        : input.getAttribute('aria-description');
      input.parentElement.classList.toggle('current', stage !== null && stage >= 0 && key === layers[stage][0]);
    }
    all.textContent = [...controls.values()].every(input => input.checked) ? 'Hide all' : 'Show all';
    blending = true;
  }
  function selectThrough(index) {
    layers.forEach(([key], i) => { controls.get(key).checked = i <= index; });
    sync();
  }
  all.onclick = () => {
    const hide = [...controls.values()].every(input => input.checked);
    finish();
    selectThrough(hide ? -1 : layers.length - 1);
  };

  function caption(name, detail) {
    title.textContent = name;
    description.textContent = detail;
  }
  function showStage(index) {
    elapsed = 0;
    stage = index;
    selectThrough(index);
    if (stage < 0) {
      caption(...flat);
      onStep('flat');
    } else {
      const [key,name,detail] = layers[stage];
      caption(name,detail);
      onStep(key);
      const row = controls.get(key).parentElement;
      if (!list.inert) row.scrollIntoView({block:'nearest'});
    }
  }
  function setPlaying(active) {
    running = active;
    play.querySelector('span').textContent = running ? 'Pause breakdown'
      : stage !== null ? 'Resume breakdown' : replay ? 'Replay breakdown' : 'Play breakdown';
    document.querySelector('#play-icon').setAttribute('d',running
      ? 'M4 2h4v16H4z M12 2h4v16h-4z'
      : 'M5 2.8Q5 1 7 2L18 9Q19 10 18 11L7 18Q5 19 5 17Z');
  }
  function finish() {
    stage = null;
    caption(...startingView);
    setPlaying(false);
    sync();
  }
  play.onclick = () => {
    if (compact.matches) disclose(false);
    if (stage === null) showStage(-1);
    setPlaying(!running);
  };
  sync();

  // Advance on the same clock as the visible scene, never on background timers.
  return function update(seconds) {
    if (running) {
      const previous = elapsed;
      elapsed += seconds;
      // Let the layer and camera settle before the short-lived spray appears.
      if (stage >= 0) {
        const key = layers[stage][0];
        const hitAt = impacts[key];
        if (previous < hitAt && elapsed >= hitAt) disturb(key);
      }
      if (elapsed >= (stage < 0 ? introSeconds : stepSeconds)) {
        if (stage === layers.length - 1) {
          replay = true;
          finish();
        } else showStage(stage + 1);
      }
    }
    if (!blending) return false;
    blending = false;
    const delta = reduced.matches ? 1 : seconds / blendSeconds;
    for (const [key,input] of controls) {
      // Retain a slight tint in the film's clear-water step, before absorption.
      const strength = key === 'bed' && !controls.get('depth').checked ? .77 : 1;
      const target = input.checked && !input.disabled ? strength : 0;
      const value = uniforms[key].value;
      if (value === target) continue;
      uniforms[key].value = value < target ? Math.min(target,value + delta) : Math.max(target,value - delta);
      if (uniforms[key].value !== target) blending = true;
    }
    return true;
  };
}
