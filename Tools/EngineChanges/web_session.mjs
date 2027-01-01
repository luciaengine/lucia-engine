// Only the two preselected local builds receive ports. The supervisor never persists a record.
export function mount(config, doc = document, view = window) {
    const el = id => doc.getElementById(id);
    const action = el('switch');
    const discard = el('discard');
    const warm = el('warm');
    const auto = el('auto');
    const status = text => { el('state').textContent = text; };
    const builds = {};
    let active = 'original';
    let busy = true;
    let summary = '';
    let confirmTimer;
    let preloaded = false;
    let primed = false;
    let playing = false;
    let warming = false;
    el('project').textContent = config.project;
    let publication = null;
    let obsolete = false;
    const available = () => config.preview && !obsolete;

    function describePreview() {
        action.title = available() ? 'Preview ' + config.preview.revision : 'Waiting for a verified build';
        action.disabled = !available() && !builds.preview;
        warm.hidden = Boolean(builds.preview) || !available();
    }

    function resetDiscard() {
        view.clearTimeout(confirmTimer);
        delete discard.dataset.confirm;
        discard.textContent = 'Discard preview';
    }

    function setWarming(enabled) {
        if (!builds.original.native || warming === enabled) return;
        warming = enabled;
        builds.original.port.postMessage({ type: 'warming', enabled });
    }

    function show(key, text, focus = true) {
        setWarming(false);
        active = key;
        busy = false;
        resetDiscard();
        for (const [name, build] of Object.entries(builds)) build.frame.inert = key !== name;
        action.textContent = key === 'preview' ? 'Return to original' : builds.preview && !preloaded ? 'Resume preview' : 'Try preview';
        describePreview();
        discard.hidden = key !== 'original' || !builds.preview;
        el('version').textContent = (key === 'original' ? 'Original' : 'Preview') + ' · ' + config[key].revision;
        el('version').title = config[key].bundle;
        status(text);
        el('auto-option').hidden = !builds.original.native || key === 'preview' || (builds.preview && !preloaded);
        if (focus) builds[key].frame.focus();
    }

    function removePreview() {
        const preview = builds.preview;
        if (!preview) return;
        view.clearTimeout(preview.timer);
        preview.port?.close();
        preview.frame.remove();
        delete builds.preview;
        preloaded = primed = false;
        summary = '';
    }

    function recover(message) {
        removePreview();
        builds.original.port?.postMessage({ type: 'resume' });
        show('original', message);
    }

    function event(key, build, data) {
        if (builds[key] !== build || !data) return;
        if (key === 'original' && data.type === 'play') {
            playing = data.playing;
            if (playing) autoLaunch();
            else if (!busy && preloaded && primed) {
                removePreview();
                show('original', 'Play ended. Background preview closed.', false);
            }
            return;
        }
        if (key === 'preview' && data.type === 'restored') {
            summary = summary.replace('Ready to transfer', 'Transferred');
            if (active === key && !busy) status(summary + ' · The original is parked.');
            return;
        }
        if (build.reply) {
            const reply = build.reply;
            build.reply = null;
            reply(data);
            return;
        }
        if (data.type === 'failed') {
            if (key === 'preview') recover('The preview could not restore this game. The original is active.');
            else status('The original editor reported an error. Check its log.');
        }
    }

    view.addEventListener('message', e => {
        if (!['lucia-versions/1', 'lucia-versions/2', 'lucia-versions/3', 'lucia-versions/4'].includes(e.data) || e.ports.length !== 1) return;
        for (const [key, build] of Object.entries(builds)) {
            if (e.source !== build.frame.contentWindow || e.origin !== new URL(config[key].url).origin || build.port)
                continue;
            build.native = e.data !== 'lucia-versions/1';
            build.buffers = e.data === 'lucia-versions/4';
            build.drafts = build.buffers || e.data === 'lucia-versions/3';
            build.port = e.ports[0];
            build.port.onmessage = ({ data }) => event(key, build, data);
            view.clearTimeout(build.timer);
            build.ready();
        }
    });

    function load(key) {
        if (key === 'preview') setWarming(true);
        return new Promise((resolve, reject) => {
            const frame = doc.createElement('iframe');
            const build = { frame, ready: resolve };
            builds[key] = build;
            frame.title = key === 'original' ? 'Original WebEditor' : 'Preview WebEditor';
            frame.allow = 'cross-origin-isolated; fullscreen; gamepad';
            frame.inert = key !== active;
            frame.src = config[key].url;
            build.timer = view.setTimeout(() => reject(new Error('The editor did not start in time.')), 90000);
            el('stage').append(frame);
        });
    }

    function command(key, type, extra = {}) {
        return new Promise((resolve, reject) => {
            const build = builds[key];
            build.reply = data => {
                view.clearTimeout(build.timer);
                if (data.type === 'loading') reject(new Error('Wait for scripts to start, then try again.'));
                else if (data.type === 'failed') reject(new Error('The game rejected the transfer.'));
                else resolve(data);
            };
            build.timer = view.setTimeout(() => {
                build.reply = null;
                reject(new Error('The editor did not respond.'));
            }, type === 'prime' || (type === 'prepare' && (extra.draft || extra.buffers)) ? 90000 : 12000);
            build.port.postMessage({ type, ...extra });
        });
    }

    function autoLaunch() {
        if (available() && auto.checked && playing && builds.original.native && active === 'original' &&
            (!builds.preview || preloaded && !primed)) void preload();
    }

    async function prime() {
        if (!builds.preview.native) throw new Error('Rebuild the preview with scene transfer enabled.');
        setWarming(true);
        status('Starting the preview game in the background…');
        let draft;
        if (builds.original.drafts) {
            if (!builds.preview.drafts) throw new Error('This preview needs the newer scene transfer support.');
            const staged = await command('original', 'draft');
            if (staged.type !== 'draft') throw new Error('Could not read the edited scene.');
            draft = staged.draft;
            if (draft) status('Opening unsaved edits in the preview…');
        }
        const ack = await command('preview', 'prime', { draft });
        if (ack.type !== 'primed') throw new Error('Preview Play did not start.');
        primed = true;
    }

    async function preload() {
        if (busy || !available() || (builds.preview && !preloaded)) return;
        busy = true;
        action.disabled = true;
        warm.hidden = discard.hidden = true;
        resetDiscard();
        status('Loading the preview in the background…');
        try {
            if (!builds.preview) await load('preview');
            if (playing) {
                await prime();
                if (!playing) {
                    removePreview();
                    show('original', 'Play ended. Background preview closed.', false);
                    return;
                }
            } else {
                const ack = await command('preview', 'park');
                if (ack.type !== 'parked') throw new Error('The preview could not pause.');
            }
            preloaded = true;
            show('original', primed ? 'Preview ready. Switch when you’re ready.' :
                'Preview loaded. Try it when you’re ready.', false);
            autoLaunch();
        } catch (error) {
            removePreview();
            show('original', error.message + ' The original editor is still active.', false);
        }
    }

    auto.onchange = autoLaunch;
    warm.onclick = preload;

    function transferSummary(packet) {
        const { gameplay, draft } = JSON.parse(packet.world);
        const { tick, entities } = gameplay;
        const spawns = Object.keys(gameplay.spawns || {}).length;
        const contacts = gameplay.contacts?.length || 0;
        const rows = Object.values(entities);
        const bodies = rows.reduce((sum, row) => sum + Number(Boolean(row.body)), 0);
        const objects = rows.length + (rows.length === 1 ? ' object' : ' objects');
        return 'Tick ' + tick + ' · ' + objects + ' · ' + bodies + (bodies === 1 ? ' body' : ' bodies') +
            (spawns ? ' · ' + spawns + ' spawned' : '') +
            (contacts ? ' · ' + contacts + (contacts === 1 ? ' contact' : ' contacts') : '') +
            (gameplay.untagged ? ' · ' + gameplay.untagged + ' local only' : '') +
            (draft ? ' · Unsaved edits' : '') +
            (packet.buffers ? ' · Script drafts' : '') +
            (packet.count ? ' · ' + packet.count + (packet.count === 1 ? ' script' : ' scripts') : '');
    }

    action.onclick = async () => {
        if (busy || (!available() && !builds.preview)) return;
        busy = true;
        action.disabled = true;
        discard.hidden = true;
        resetDiscard();
        warm.hidden = true;
        const first = !builds.preview || preloaded;
        const next = active === 'original' ? 'preview' : 'original';
        try {
            if (first) {
                if (!builds.preview) {
                    status('Loading the preview. The original stays selected.');
                    await load('preview');
                }
                if (playing && !primed) await prime();
                if (preloaded && !primed) {
                    const ack = await command('preview', 'resume');
                    if (ack.type !== 'active') throw new Error('Could not resume the preview.');
                }
                preloaded = false;
            }
            status('Switching at the end of the frame…');
            const pause = await command(active, 'park', { capture: first, native: primed });
            if (pause.type !== 'parked') throw new Error('The active editor could not pause.');
            if (first) {
                const state = pause.packet;
                if (state?.buffers && !builds.preview.buffers)
                    throw new Error('This preview cannot receive unsaved scripts.');
                if (primed) {
                    if (!state?.world) throw new Error('The live scene was unavailable.');
                    summary = transferSummary(state);
                    const ack = await command(next, 'activate', { packet: state });
                    if (ack.type !== 'active') throw new Error('The preview could not restore this scene.');
                    primed = false;
                    show(next, summary + ' · Original parked');
                    return;
                }
                if (state?.draft || state?.buffers) {
                    if (!builds.preview.drafts) throw new Error('This preview cannot receive unsaved edits.');
                    const ack = await command(next, 'prepare', { draft: state.draft, buffers: state.buffers });
                    if (ack.type !== 'active') throw new Error('The preview could not recover your edits.');
                    show(next, 'Unsaved edits opened in the preview. The original is unchanged.');
                    return;
                }
                const count = state?.count || 0;
                summary = count ? 'Ready to transfer ' + count + ' script system' + (count === 1 ? '' : 's') +
                    (state.skipped ? ' · ' + state.skipped + ' local' : '') :
                    state ? 'No script opted in. Play starts fresh.' : 'The preview has independent project storage.';
                const ack = await command(next, 'prepare', { packet: count ? state : null });
                if (ack.type !== (count ? 'waiting' : 'active')) throw new Error('The preview was not ready.');
                show(next, count ? 'Press Play in the preview to continue your game.' : summary);
            } else {
                const ack = await command(next, 'resume');
                if (ack.type !== 'active') throw new Error('Could not resume the editor.');
                show(next, next === 'original' ? 'Original resumed. The preview is parked.' :
                    summary.startsWith('Ready') ? 'Press Play to continue your game.' : 'Preview resumed. The original is parked.');
            }
        } catch (error) {
            recover(error.message + ' The original editor is selected.');
        }
    };

    discard.onclick = () => {
        if (busy || active !== 'original' || !builds.preview) return;
        if (!discard.dataset.confirm) {
            discard.dataset.confirm = 'true';
            discard.textContent = 'Discard unsaved preview changes?';
            confirmTimer = view.setTimeout(resetDiscard, 7000);
            return;
        }
        removePreview();
        show('original', 'Preview closed. Your original stays open.');
    };

    function followBuilds() {
        const key = view.crypto.randomUUID().replaceAll('-', '');
        let stopped = false;
        const request = async action => {
            const response = await view.fetch('publication', { method: 'POST', cache: 'no-store',
                keepalive: action === 'close', headers: { 'X-Lucia-Window': key, 'X-Lucia-Action': action } });
            if (!response.ok) throw new Error('Build host unavailable.');
            return response.json();
        };
        // A preview visited by the user stays pinned, even when parked, until explicitly discarded.
        const pinned = () => busy || active !== 'original' || (builds.preview && !preloaded);
        async function poll() {
            if (stopped) return;
            let claiming = false;
            try {
                if (pinned()) return;
                const current = await request('check');
                if (stopped || pinned()) return;
                if (current.state !== 'ready' || !current.version) {
                    obsolete = true;
                    if (preloaded) removePreview();
                    describePreview();
                    status(current.state === 'failed' ? 'Build failed. The original stays open.' :
                        'Waiting for the next verified build. You can keep playing.');
                    return;
                }
                if (!obsolete && current.version === publication) return;
                claiming = busy = true;
                obsolete = true;
                if (preloaded) removePreview();
                action.disabled = true;
                discard.hidden = warm.hidden = true;
                status('Checking the published WebEditor…');
                const result = await request('load');
                if (stopped) return;
                if (result.state !== 'ready' || !result.preview) throw new Error('Not ready');
                publication = result.version;
                config.preview = result.preview;
                obsolete = false;
                claiming = false;
                show('original', 'Build ready. Start Play or try the preview.', false);
                autoLaunch();
            } catch {
                if (claiming) busy = false;
                if (!stopped && !pinned()) {
                    obsolete = true;
                    describePreview();
                    status('Waiting for a verified WebEditor. The original stays open.');
                }
            } finally {
                if (!stopped) view.setTimeout(poll, 3000);
            }
        }
        view.addEventListener('pagehide', event => {
            if (!event.persisted) {
                stopped = true;
                void request('close').catch(() => {});
            }
        });
        return poll();
    }

    return load('original').then(() => {
        show('original', builds.original.native ?
            'Press Play to start the preview in the background.' : 'Press Play, then try the second build.');
        if (config.follow) return followBuilds();
    }, error => status(error.message));
}

if (typeof window !== 'undefined') {
    fetch('versions.json', { cache: 'no-store' }).then(response => response.json()).then(config => mount(config))
        .catch(() => { document.getElementById('state').textContent = 'Could not open this local session.'; });
}
