import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import test from 'node:test';
import { mountVersions } from './versions.mjs';

const html = await readFile(new URL('versions.html', import.meta.url), 'utf8');
const png = 'data:image/png;base64,AAAA';
const build = { state: 'ready', version: 'candidate1', watch: true, running: true };
const preview = { buildCommit: '12345', version: build.version, image: png };
const status = {
  generation: 1, active: 'original', images: 4, build, preview: null,
  original: { buildCommit: '12345', image: png }, request: '<script>ignored</script>'
};
const ok = result => ({ ok: true, json: async () => result });

// Bind the actual markup and event handlers to a deterministic clock and synthetic host.
function panel(hash = '#key=abc', initial = status) {
  const elements = {};
  for (const [tag, id] of html.matchAll(/<[^>]*\bid="([^"]+)"[^>]*>/g)) {
    assert.ok(!elements[id], 'duplicate ' + id);
    elements[id] = {
      dataset: {}, hidden: tag.includes(' hidden'), value: '', focus() {},
      getAttribute(name) { return this[name]; },
      removeAttribute(name) { delete this[name]; },
      click() { if (!this.disabled && !this.hidden) return this.onclick(); }
    };
  }
  const doc = { getElementById: id => elements[id], addEventListener() {} };
  const replaced = [];
  const calls = [];
  const tasks = new Set();
  const view = {
    location: { hash, pathname: '/versions.html' },
    history: { replaceState: (...args) => replaced.push(args) },
    setTimeout(fn) { tasks.add(fn); return fn; },
    clearTimeout(fn) { tasks.delete(fn); },
    reply: ok(initial),
    async fetch(url, options) {
      calls.push({ url, options, body: JSON.parse(options.body) });
      return this.reply;
    }
  };
  function tick() {
    assert.equal(tasks.size, 1);
    return [...tasks][0]();
  }
  return { elements, view, calls, tick, replaced, mounted: mountVersions(doc, view) };
}

test('edited builds keep their source ID and the distinct published version', async () => {
  const { elements, mounted } = panel('#key=abc', {
    ...status, preview: { ...preview, buildCommit: 'abcdef123-dirty' }
  });
  await mounted;
  assert.equal(elements.previewId.textContent, 'abcdef123 (edited) · candidate1');
  assert.equal(elements.previewId.title, 'abcdef123-dirty · candidate1');
});

test('removes fragment, authenticates only to the same host and polls without starting a build', async () => {
  const { elements, calls, tick, replaced, mounted } = panel('#key=a%2Bb');
  await mounted;
  assert.deepEqual(replaced, [[null, '', '/versions.html']]);
  assert.equal(calls.length, 1);
  const { url, options, body } = calls[0];
  assert.equal(url, '/session');
  assert.equal(options.method, 'POST');
  assert.equal(options.mode, 'same-origin');
  assert.equal(options.credentials, 'omit');
  assert.equal(options.redirect, 'error');
  assert.equal(options.referrerPolicy, 'same-origin');
  assert.equal(options.headers.Authorization, 'Bearer a+b');
  assert.deepEqual(body, { action: 'status' });
  assert.equal(elements.request.textContent, status.request);
  await tick();
  assert.deepEqual(calls[1].body, { action: 'status', images: 4 });
});

test('manual key entry sends nothing until requested and clears on denial', async () => {
  const { elements, calls, view } = panel('');
  assert.equal(calls.length, 0);
  assert.match(html, /id="key" type="password" autocomplete="off"/);
  elements.key.value = 'bad';
  view.reply = { ok: false, status: 401, json: async () => ({ error: 'bad' }) };
  await elements.connect.click();
  assert.equal(elements.key.value, '');
  assert.equal(elements.join.hidden, false);
  assert.equal(elements.session.hidden, true);
  assert.doesNotMatch(elements.issue.textContent, /bad/);
  view.reply = ok(status);
  elements.key.value = 'new';
  await elements.connect.click();
  assert.equal(calls[1].options.headers.Authorization, 'Bearer new');
  assert.equal(elements.join.hidden, true);
});

test('guarded actions pin the generation and candidate, including resume and recovery after a crash', async () => {
  const { elements, calls, view, mounted } = panel();
  await mounted;
  view.reply = ok({ ...status, generation: 2, active: 'preview', preview });
  await elements.preview.click();
  assert.deepEqual(calls[1].body, { action: 'preview', generation: 1, version: build.version });
  assert.ok(elements.discard.hidden);
  view.reply = ok({ ...status, generation: 3, preview });
  await elements.return.click();
  assert.deepEqual(calls[2].body, { action: 'return', generation: 2, version: build.version });
  assert.ok(elements.preview.hidden);
  view.reply = ok({ ...status, generation: 4, active: 'preview', error: 'Preview stopped' });
  await elements.resume.click();
  assert.equal(calls[3].body.action, 'resume');
  assert.equal(elements.issue.textContent, 'Preview stopped');
  await elements.return.click();
  assert.equal(calls[4].body.action, 'return');
});

test('discard is explicit, cancelable and invalidated by an intervening change', async () => {
  const { elements, calls, tick, view, mounted } = panel('#key=k', { ...status, preview });
  await mounted;
  elements.discard.click();
  elements.cancel.click();
  await elements.remove.click();
  assert.equal(calls.length, 1);
  elements.discard.click();
  view.reply = ok({ ...status, preview, generation: 7 });
  await tick();
  assert.ok(elements.confirm.hidden);
  await elements.remove.click();
  assert.equal(calls.length, 2);
  elements.discard.click();
  assert.match(elements.confirmText.textContent, /candidate1/);
  view.reply = ok(status);
  await elements.remove.click();
  assert.deepEqual(calls[2].body, { action: 'discard', generation: 7, version: build.version });
  assert.equal(elements.previewImage.src, undefined);
});

test('captures survive omitted keys, reset on null and reject remote image sources', async () => {
  const { elements, calls, tick, view, mounted } = panel();
  await mounted;
  view.reply = ok({ ...status, original: { buildCommit: '12345' } });
  await tick();
  assert.equal(elements.originalImage.src, png);
  await elements.capture.click();
  assert.equal(calls[2].body.action, 'capture');
  view.reply = ok({ ...status, images: 5, original: { ...status.original, image: null } });
  await tick();
  assert.equal(elements.originalImage.src, undefined);
  view.reply = ok({ ...status, images: 6, original: { image: 'https://example.invalid' } });
  await tick();
  assert.equal(calls[4].body.images, 5);
  assert.equal(elements.originalImage.src, undefined);
});

test('busy controls, progress, watch and stop follow host state', async () => {
  const idle = { ...build, state: 'idle', running: false, watch: false, version: null };
  const { elements, calls, tick, view, mounted } = panel('#key=k', { ...status, build: idle });
  await mounted;
  assert.ok(elements.preview.disabled);
  const worker = { ...build, state: 'building', progress: { done: 3, total: 5 } };
  view.reply = ok({ ...status, build: worker });
  await elements.watch.click();
  assert.deepEqual(calls[1].body, { action: 'watch', generation: 1, version: null });
  assert.equal(elements.progress.value, 3);
  assert.ok(elements.preview.disabled);
  view.reply = ok({ ...status, busy: 'stopping' });
  await elements.stop.click();
  assert.equal(calls[2].body.action, 'stop');
  assert.ok(elements.capture.disabled);
  view.reply = ok(status);
  await tick();
  assert.ok(!elements.preview.disabled);
});

test('stale status cannot overwrite a switch and mutations never auto-retry', async () => {
  const { elements, calls, tick, view, mounted } = panel();
  await mounted;
  let finish;
  view.reply = new Promise(resolve => { finish = resolve; });
  const slow = tick();
  view.reply = ok({ ...status, active: 'preview', preview });
  const switchRequest = elements.preview.click();
  elements.preview.click();
  await switchRequest;
  finish(ok(status));
  await slow;
  assert.equal(elements.return.hidden, false);
  assert.equal(calls.length, 3);
  view.reply = { ok: false, status: 409, json: async () => ({ error: 'Version changed' }) };
  await elements.return.click();
  assert.equal(elements.issue.textContent, 'Version changed');
  view.reply = ok(status);
  await tick();
  assert.equal(calls[4].body.action, 'status');
});

test('unavailable status freezes controls until a successful poll and revoked keys drop captures', async () => {
  const { elements, tick, view, mounted } = panel();
  await mounted;
  view.reply = { ok: false, status: 503, json: async () => ({ error: 'Unavailable' }) };
  await tick();
  assert.ok(elements.preview.disabled);
  assert.equal(elements.issue.textContent, 'Unavailable');
  view.reply = ok(status);
  await tick();
  assert.ok(!elements.preview.disabled);
  assert.ok(elements.issue.hidden);
  view.reply = { ok: false, status: 403, json: async () => ({ error: 'Forbidden' }) };
  await tick();
  assert.equal(elements.originalImage.src, undefined);
  assert.ok(elements.session.hidden);
  assert.ok(!elements.join.hidden);
});

test('a command reply with a newer image revision cannot acknowledge unseen captures', async () => {
  const { elements, tick, view, mounted, calls } = panel();
  await mounted;
  view.reply = ok({ ...status, images: 5, busy: 'stop', original: { buildCommit: '12345' } });
  await elements.stop.click();
  view.reply = ok({ ...status, images: 5, original: { ...status.original, image: png + 'BBBB' } });
  await tick();
  assert.equal(calls[2].body.images, 4);
  assert.equal(elements.originalImage.src, png + 'BBBB');
  await tick();
  assert.equal(calls[3].body.images, 5);
});

const webUrl = 'http://127.0.0.1:8137/G5iNMdVyjaGcbx_AyDh-7w/';
const web = { ...status, target: 'web', original: null, active: undefined };
const serving = { ...web, preview: { version: build.version, url: webUrl }, generation: 2 };

test('WebEditor preparation is explicit and offers a separate tab without native session actions', async () => {
  const { elements, view, calls, mounted } = panel('#key=k', web);
  await mounted;
  assert.equal(elements.preview.textContent, 'Prepare WebEditor preview');
  assert.equal(elements.preview.disabled, false);
  assert.ok(elements.nativeHelp.hidden && elements.captures.hidden && elements.caption.hidden);
  assert.ok(!elements.webHelp.hidden);
  assert.match(html, /separate storage/i);
  assert.match(html, /unsaved work and game state/i);
  assert.match(html, /<a [^>]*target="_blank" rel="noopener noreferrer"[^>]*>Open WebEditor preview<\/a>/);
  assert.equal(elements.openWeb.href, undefined);
  for (const action of ['return', 'resume', 'capture']) {
    assert.ok(elements[action].hidden && elements[action].disabled);
    await elements[action].onclick();
  }
  assert.equal(calls.length, 1);
  view.reply = ok(serving);
  await elements.preview.click();
  assert.deepEqual(calls[1].body, { action: 'preview', generation: 1, version: build.version });
  assert.equal(calls.length, 2);
  assert.equal(elements.openWeb.href, webUrl);
  assert.equal(elements.openWeb.hidden, false);
  assert.ok(elements.preview.hidden);
  assert.equal(elements.discard.textContent, 'Stop serving preview');
  assert.equal(elements.previewImage.src, undefined);
});

test('WebEditor keeps watch controls and confirms stopping only the selected site', async () => {
  const { elements, view, calls, tick, mounted } = panel('#key=k', serving);
  await mounted;
  view.reply = ok({ ...serving, build: { ...build, running: false, watch: false } });
  await elements.stop.click();
  assert.equal(calls[1].body.action, 'stop');
  view.reply = ok(serving);
  await elements.watch.click();
  assert.equal(calls[2].body.action, 'watch');
  elements.discard.click();
  assert.match(elements.confirmText.textContent, /assets/);
  assert.match(elements.confirmText.textContent, /cannot close/);
  assert.equal(elements.remove.textContent, 'Stop serving preview');
  view.reply = ok({ ...serving, preview: { ...serving.preview, url: webUrl.replace('8137', '8138') } });
  await tick();
  assert.ok(elements.confirm.hidden);
  elements.discard.click();
  view.reply = ok(web);
  await elements.remove.click();
  assert.deepEqual(calls.at(-1).body, { action: 'discard', generation: 2, version: build.version });
  assert.ok(elements.openWeb.hidden);
  assert.equal(elements.openWeb.href, undefined);
});

test('WebEditor removes unsafe or stale links while leaving the site stop action available', async () => {
  const { elements, view, tick, mounted } = panel('#key=k', serving);
  await mounted;
  for (const url of [webUrl + '?', webUrl + '#key=bad', webUrl + 'scene/', webUrl + '../',
    webUrl.replace('127.0.0.1', 'user@127.0.0.1'), webUrl.replace('127.0.0.1', 'localhost'),
    webUrl.replace('127.0.0.1', '127.0.0.1.example.org'), webUrl.replace('8137', '65536'),
    webUrl.replace('8137', '0'), webUrl.replace('8137', '08137'), webUrl.replace('http:', 'https:'),
    webUrl.replace('G5', '%2f'), 'http://127.0.0.1:8137/short/', 'javascript:alert(0)', null]) {
    view.reply = ok({ ...serving, preview: { version: build.version, url } });
    await tick();
    assert.equal(elements.openWeb.href, undefined, url);
    assert.ok(elements.openWeb.hidden && !elements.linkIssue.hidden);
    assert.ok(!elements.discard.disabled);
  }
  view.reply = ok(serving);
  await tick();
  assert.equal(elements.openWeb.href, webUrl);
  view.reply = { ok: false, status: 403, json: async () => ({}) };
  await tick();
  assert.equal(elements.openWeb.href, undefined);
});

test('native mode keeps the original session controls and hides web-only content', async () => {
  const { elements, mounted } = panel();
  await mounted;
  assert.equal(elements.preview.textContent, 'Try preview');
  assert.ok(!elements.capture.hidden && !elements.captures.hidden && !elements.nativeHelp.hidden);
  assert.ok(elements.webHelp.hidden && elements.openWeb.hidden);
  assert.equal(elements.openWeb.href, undefined);
});

test('native transfer reports the starting tick, physics, scripts and exclusions', async () => {
  const transfer = { tick: 932, entities: 11, untagged: 4, bodies: 2, characters: 1, scripts: 2, skipped: 3, managed: true };
  const { elements, mounted } = panel('#key=abc', { ...status, preview, active: 'preview', transfer, supportsGameplay: true });
  await mounted;
  const help = elements.nativeHelp.textContent;
  for (const phrase of ['tick 932', '11 scene', '2 rigid', '1 character', '2 script', '3 other', '4 untagged'])
    assert.ok(help.includes(phrase), phrase);
});

test('identifies resource-only builds and counts optional gameplay state', async () => {
  const transfer = { tick: 932, entities: 11, untagged: 4, bodies: 2, characters: 1, scripts: 2, skipped: 3,
    managed: true, spawned: 2, contacts: 1, clips: 2, tagSets: 1, disabledComponents: 3 };
  const ui = panel('#key=abc', { ...status, preview, active: 'preview', transfer,
    build: { ...build, buildSeconds: 4.12, buildKind: 'ui' } });
  await ui.mounted;
  assert.match(ui.elements.performance.textContent, /UI update .*4.12 s/);
  const help = ui.elements.nativeHelp.textContent;
  for (const phrase of ['9 scene objects', '2 spawned objects', '1 active contact', '2 animation clips', '1 gameplay tag set', '3 disabled components'])
    assert.ok(help.includes(phrase), phrase);
});

test('shows only measured editor windows and keeps browser build time separate', async () => {
  const sample = { window: 120, median: 16.7, p99: 21.16, peak: 26.77, sampled: 360 };
  const ui = panel('#key=abc', { ...status, build: { ...build, buildSeconds: 23.45, frameSample: sample } });
  await ui.mounted;
  const line = ui.elements.performance;
  assert.match(line.textContent, /23.45 s/);
  assert.match(line.textContent, /120 frames/);
  assert.match(line.textContent, /p99 21.16/);
  assert.match(line.textContent, /26.77 ms over 360 sampled frames/);
  ui.view.reply = ok({ ...status, target: 'web', build: { ...build, buildSeconds: 4 } });
  await ui.tick();
  assert.equal(line.textContent, 'Build and packaging 4.00 s');
  ui.view.reply = ok(status);
  await ui.tick();
  assert.ok(line.hidden);
});
