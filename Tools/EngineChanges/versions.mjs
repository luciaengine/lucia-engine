const actions = ['watch', 'stop', 'preview', 'return', 'resume', 'capture', 'discard'];

function available(session, action) {
  if (!session || session.busy) return false;
  const { active, build, preview } = session;
  const web = session.target === 'web';
  switch (action) {
    case 'watch': return !build.running;
    case 'stop': return build.running && build.watch;
    case 'preview': return (web || active === 'original') && !preview && build.state === 'ready' && !!build.version;
    case 'return': return !web && active === 'preview'; // Recovery must survive a lost preview process.
    case 'resume': return !web && active === 'original' && !!preview;
    case 'discard': return (web || active === 'original') && !!preview;
    case 'capture': return !web && (active === 'original' || !!preview);
  }
  return false;
}

// Reject ambiguous hosts, credentials, escaped separators, queries and fragments before URL normalization.
function webPreviewUrl(url) {
  if (typeof url !== 'string') return null;
  const match = /^http:\/\/127\.0\.0\.1:([1-9]\d{0,4})\/[A-Za-z0-9_-]{22,}\/$/.exec(url);
  return match && Number(match[1]) <= 65535 ? url : null;
}

function identity(session) {
  return JSON.stringify([session.target, session.generation, session.build.version,
    session.preview?.version, session.preview?.url]);
}

function gameplayHelp(session) {
  const state = session.transfer;
  if (!state) return session.supportsGameplay ?
    'Try the saved scene at the current simulation tick. Scene transforms, physics motion and participating scripts transfer. The original stays open.' :
    'This editor can preview a saved scene and camera tuning. Gameplay starts over in the new build.';
  const count = (n, singular, plural = singular + 's') => n + ' ' + (n === 1 ? singular : plural);
  const items = [count(state.entities - (state.spawned || 0), 'scene object'), count(state.bodies, 'rigid body', 'rigid bodies'),
    count(state.characters, 'character controller'), count(state.scripts, 'script system')];
  if (state.spawned) items.push(count(state.spawned, 'spawned object'));
  if (state.contacts) items.push(count(state.contacts, 'active contact'));
  if (state.clips) items.push(count(state.clips, 'animation clip'));
  if (state.tagSets) items.push(count(state.tagSets, 'gameplay tag set'));
  if (state.disabledComponents) items.push(count(state.disabledComponents, 'disabled component'));
  const local = [state.managed ? count(state.skipped, 'other system') : 'Managed scripts',
    count(state.untagged, 'untagged object')];
  return 'Started at tick ' + state.tick + ' · ' + items.join(' · ') + '. ' +
    local.join(' and ') + ' use the new session’s own state. Returning keeps the original game intact.';
}

export function mountVersions(doc, view) {
  const el = id => doc.getElementById(id);
  const fragment = new URLSearchParams(view.location.hash.slice(1));
  let key = fragment.get('key')?.trim();
  if (view.location.hash) view.history.replaceState(null, '', view.location.pathname);
  fragment.delete('key');

  let session = null;
  let receivedImages;
  let timer;
  let pending;
  let confirmation;
  let connected = false;
  let actionError = '';

  function message(id, text) {
    if (el(id).textContent !== text) el(id).textContent = text || '';
    el(id).hidden = !text;
  }

  function controls() {
    const locked = !connected || (pending != null && pending.action !== 'status');
    for (const action of actions) {
      el(action).disabled = locked || !available(session, action);
    }
    const site = session?.target === 'web' && session.preview;
    const url = site && webPreviewUrl(site.url);
    const link = el('openWeb');
    link.hidden = !url || !connected || pending?.action === 'discard' || session.busy === 'discard';
    if (link.hidden) link.removeAttribute('href');
    else if (link.getAttribute('href') !== url) link.href = url;
    el('linkIssue').hidden = !site || !!url;
    el('confirm').hidden = !confirmation;
    el('remove').disabled = !confirmation || el('discard').disabled;
    el('connect').disabled = !!pending;
    el('key').disabled = !!pending;
    el('connection').dataset.live = String(connected);
    message('connection', connected ? 'Connected' : pending ? 'Connecting…' : 'Disconnected');
  }

  function card(name, previous) {
    const side = session[name];
    const active = name === session.active;
    const image = el(name + 'Image');
    const capture = side?.image;
    // The host omits unchanged captures. Never retain one across a preview replacement.
    const changed = side?.version !== previous?.version || side?.buildCommit !== previous?.buildCommit;
    if (typeof capture === 'string' && capture.startsWith('data:image/png;base64,')) {
      if (image.getAttribute('src') !== capture) image.src = capture;
      image.hidden = false;
    } else if (changed || !side || capture !== undefined) {
      image.removeAttribute('src');
      image.hidden = true;
    }
    message(name + 'Hint', image.hidden ? (side ? 'No capture yet' : 'No preview yet') : '');
    el(name + 'Card').dataset.active = String(active);
    message(name + 'State', active ? 'Active' : side ? 'Parked' : 'Empty');
    const id = side ? [side.buildCommit, side.version].filter(Boolean) : [];
    el(name + 'Id').title = id.join(' · ');
    message(name + 'Id', id.map(value => value.endsWith('-dirty') ? value.slice(0, -6) + ' (edited)' :
      value.slice(0, 10)).join(' · ') || '—');
  }

  function render(next) {
    const previous = session;
    session = next;
    el('join').hidden = true;
    el('session').hidden = false;
    if (!available(session, 'discard') || confirmation !== identity(session)) confirmation = null;
    const { build, preview, active } = session;
    const watching = build.running && build.watch;
    message('request', session.request || 'Background build');
    const progress = build.progress;
    const measured = progress?.total > 0;
    el('progress').hidden = !measured;
    if (measured) {
      el('progress').max = progress.total;
      el('progress').value = progress.done;
    }
    const label = build.state[0].toUpperCase() + build.state.slice(1);
    message('state', measured ? `${label} · ${progress.done} / ${progress.total}` : label);
    el('version').title = build.version || '';
    message('version', build.version ? 'Build ' + build.version.slice(0, 10) : '');
    el('watch').hidden = watching;
    el('stop').hidden = !watching;
    message('watchHint', watching ? 'Watching for edits and rebuilding automatically.' :
      build.running ? 'A one-time build is in progress.' :
      'Watch changes to build automatically when you edit the engine.');
    const timing = [];
    const buildLabel = build.buildKind === 'ui' ? 'UI update · assets only' : 'Build and packaging';
    if (Number.isFinite(build.buildSeconds)) timing.push(`${buildLabel} ${build.buildSeconds.toFixed(2)} s`);
    else if (build.buildKind === 'ui') timing.push('Updating editor UI without relinking…');
    const sample = build.frameSample;
    if (sample && session.target !== 'web') {
      timing.push(`Original editor · Last ${sample.window} frames sampled during build · median ${sample.median.toFixed(2)} ms` +
        ` · p99 ${sample.p99.toFixed(2)} ms · Peak ${sample.peak.toFixed(2)} ms over ${sample.sampled} sampled frames`);
    }
    message('performance', timing.join(' · '));
    message('buildIssue', build.error);
    const web = session.target === 'web';
    const newer = preview && build.state === 'ready' && preview.version !== build.version;
    const howToSwitch = web ?
      'A different build is ready. Stop serving the current preview to prepare the new one.' :
      'A different build is ready. Return to the original and discard the parked preview to try it.';
    message('activity', session.busy ? 'In progress · ' + session.busy : newer ? howToSwitch : '');
    message('webVersion', web && preview ? 'Serving build ' + preview.version.slice(0, 10) : '');
    el('preview').textContent = web ? 'Prepare WebEditor preview' : 'Try preview';
    el('discard').textContent = web ? 'Stop serving preview' : 'Discard preview…';
    el('remove').textContent = web ? 'Stop serving preview' : 'Discard preview';
    el('preview').hidden = !!preview || (!web && active === 'preview');
    el('return').hidden = web || active !== 'preview';
    el('resume').hidden = web || !preview || active === 'preview';
    el('discard').hidden = !preview || (!web && active === 'preview');
    el('webHelp').hidden = !web;
    for (const id of ['capture', 'nativeHelp', 'captures', 'caption']) el(id).hidden = web;
    if (!web) {
      message('nativeHelp', gameplayHelp(session));
      card('original', previous?.original);
      card('preview', previous?.preview);
    }
    message('issue', actionError || session.error);
  }

  async function send(action) {
    const polling = action === 'status';
    if (!key || (pending && (polling || pending.action !== 'status'))) return;
    if (!polling && (!connected || !available(session, action))) return;
    if (action === 'discard' && confirmation !== identity(session)) return;
    if (!polling) {
      confirmation = null;
      actionError = '';
      message('issue', '');
      message('activity', 'Sending request…');
    }
    view.clearTimeout(timer);
    // A user action can supersede an in-flight poll. Never retry a mutation automatically.
    pending?.controller.abort();
    const controller = new AbortController();
    pending = { action, controller };
    controls();
    const timeout = view.setTimeout(() => controller.abort(), polling ? 12000 : 90000);
    try {
      const body = polling ? { action, images: receivedImages } :
        { action, generation: session.generation, version: session.build.version };
      const response = await view.fetch('/session', {
        method: 'POST', mode: 'same-origin', cache: 'no-store', credentials: 'omit',
        redirect: 'error', referrerPolicy: 'same-origin', signal: controller.signal,
        headers: { 'Content-Type': 'application/json', Authorization: 'Bearer ' + key },
        body: JSON.stringify(body)
      });
      const result = await response.json();
      if (pending?.controller !== controller) return;
      if (!response.ok) {
        const denied = response.status === 401 || response.status === 403;
        if (polling) {
          connected = false;
          confirmation = null;
        }
        if (denied || !session) {
          key = '';
          connected = false;
          confirmation = null;
          el('join').hidden = false;
          el('session').hidden = true;
        }
        const error = denied ? 'Check the session key and try again.' : result.error || 'Request declined.';
        if (!polling) actionError = error;
        message('issue', error);
        message('activity', '');
        if (denied) {
          session = null;
          receivedImages = undefined;
          for (const id of ['originalImage', 'previewImage']) {
            el(id).removeAttribute('src');
            el(id).hidden = true;
          }
        }
        return;
      }
      connected = true;
      render(result);
      // Mutation replies always omit pixels, even if another viewer just captured a new frame.
      if (polling) receivedImages = result.images;
    } catch {
      if (pending?.controller !== controller) return;
      connected = false;
      confirmation = null;
      message('activity', '');
      if (!polling) actionError = 'Request interrupted. Check the active version before trying again.';
      if (!session) key = '';
      message('issue', session ? 'Waiting for the session host. Reconnecting…' :
        'Cannot reach the session host. Check the address and enter the key to reconnect.');
    } finally {
      view.clearTimeout(timeout);
      if (pending?.controller === controller) {
        pending = null;
        controls();
        if (key) timer = view.setTimeout(() => send('status'),
          doc.hidden ? 10000 : !connected ? 5000 : session?.busy ? 1000 : 2500);
      }
    }
  }

  el('connect').onclick = () => {
    key = el('key').value.trim();
    el('key').value = '';
    if (!key) return message('issue', 'Enter a session key.');
    actionError = '';
    message('issue', '');
    return send('status');
  };
  el('key').onkeydown = event => {
    if (event.key === 'Enter' && !event.isComposing) el('connect').click();
  };
  for (const action of actions) el(action).onclick = () => send(action);
  el('discard').onclick = () => {
    if (!connected || !available(session, 'discard')) return;
    confirmation = identity(session);
    const version = session.preview.version.slice(0, 10);
    message('confirmText', session.target === 'web' ?
      'Stop serving preview ' + version + '? The host cannot close your preview tab. It may stop loading assets.' :
      'Discard preview ' + version + '? Unsaved changes in this preview will be lost. The original session stays open.');
    controls();
    el('cancel').focus();
  };
  el('cancel').onclick = () => {
    confirmation = null;
    controls();
    el('discard').focus();
  };
  el('remove').onclick = () => send('discard');
  doc.addEventListener('visibilitychange', () => {
    if (!doc.hidden) send('status');
  });
  controls();
  if (key) return send('status');
}

if (typeof window !== 'undefined') mountVersions(document, window);
