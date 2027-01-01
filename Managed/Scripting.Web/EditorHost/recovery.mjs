// Device-local recovery only. No project data is sent to a server. An entry
// contains unsaved editor sources, never the transient gameplay world.
const maxSnapshots = 12;
const maxBytes = 32 * 1024 * 1024;
const empty = record => record.draft === '{}' && record.buffers === '[]';
const same = (a, b) => a && a.draft === b.draft && a.buffers === b.buffers;

export function openHistory(storage) {
    return new Promise((resolve, reject) => {
        const open = storage.open('lucia-editor-recovery', 1);
        open.onupgradeneeded = () => {
            open.result.createObjectStore('heads');
            open.result.createObjectStore('snapshots');
        };
        open.onerror = () => reject(open.error);
        open.onblocked = () => reject(new Error('Close older Lucia tabs to update storage.'));
        open.onsuccess = () => {
            const db = open.result;
            db.onversionchange = () => db.close();
            resolve(db);
        };
    });
}

export function readEntry(db, table, key) {
    return new Promise((resolve, reject) => {
        const req = db.transaction(table).objectStore(table).get(key);
        req.onsuccess = () => resolve(req.result);
        req.onerror = () => reject(req.error);
    });
}

// One transaction compares the previous head, appends the changed data and
// trims old versions. A failed quota check or interrupted commit leaves the
// last good head and all of its referenced entries intact.
export function commitEntry(db, expected, entry) {
    return new Promise((resolve, reject) => {
        const tx = db.transaction(['heads', 'snapshots'], 'readwrite', {durability: 'strict'});
        let next, conflict = false;
        tx.oncomplete = () => resolve(next);
        tx.onabort = () => reject(conflict ? new Error('Another tab changed this draft. Export your edits.') :
            tx.error || new Error('Local write interrupted.'));
        const heads = tx.objectStore('heads'), snapshots = tx.objectStore('snapshots');
        const read = heads.get(entry.scope);
        read.onsuccess = () => {
            if (read.result?.id !== expected?.id) {
                conflict = true;
                tx.abort();
                return;
            }
            const bytes = new Blob([entry.draft, entry.buffers]).size;
            const history = [...(read.result?.history || [])];
            if (!empty(entry)) {
                snapshots.add(entry, entry.id);
                history.unshift({id: entry.id, at: entry.at, bytes});
            }
            let total = history.reduce((n, item) => n + item.bytes, 0);
            while (history.length > maxSnapshots || (history.length > 1 && total > maxBytes)) {
                const oldest = history.pop();
                snapshots.delete(oldest.id);
                total -= oldest.bytes;
            }
            next = {id: entry.id, clean: empty(entry), history};
            heads.put(next, entry.scope);
        };
    });
}

function validate(record, scope) {
    if (record?.version !== 1 || record.scope !== scope || typeof record.draft !== 'string' ||
        typeof record.buffers !== 'string' || record.draft.length > 16777216 || record.buffers.length > 2097152 ||
        !Array.isArray(JSON.parse(record.buffers)) ||
        (record.draft !== '{}' && JSON.parse(record.draft)?.scene !== JSON.parse(scope)[1]))
        throw new Error('This snapshot belongs to a different project or scene, or is damaged.');
    return record;
}

function makeControls() {
    const box = document.createElement('div');
    box.id = 'lucia-local';
    box.style.cssText = 'position:fixed;bottom:1px;right:6px;z-index:9;color:#eee;font:12px system-ui';
    const root = box.attachShadow({mode:'open'});
    root.innerHTML = `
        <style>
        button { color:inherit;background:#303234;border:1px solid #494b4e;border-radius:4px;padding:5px 8px;cursor:pointer;font:inherit }
        button:hover,button:focus-visible { background:#44484a }
        #state { background:#222425;color:#c5d0d5;border:0;padding:2px 7px;font-size:11px }
        #state[data-error] { color:#ffb598 }
        section { background:#212326;border:1px solid #454749;padding:14px;width:min(330px,80vw);border-radius:8px;
          position:absolute;bottom:24px;right:0;box-shadow:0 6px 25px #0008;max-height:70vh;overflow:auto }
        p { color:#c8ccce;overflow-wrap:anywhere;line-height:1.45 }
        div {display:flex;flex-wrap:wrap;gap:6px;margin-top:8px}
        select {width:100%;background:#151718;color:#eee;border:1px solid #454749;padding:6px}
        </style>
        <section hidden aria-label="Local recovery">
          <strong>Local recovery</strong><p id="details"></p>
          <select aria-label="Recent versions"></select>
          <div><button id="restore">Restore</button><button id="download">Export draft</button>
          <button id="import">Import draft</button><input type="file" accept=".json" hidden></div>
          <div><button id="folder">Mirror to folder</button><button id="offline">Keep editor offline</button>
          <button id="retry">Retry</button><button id="close">Close</button></div>
          <p id="info" role="status"></p><p id="scope"></p>
        </section>
        <button id="state" aria-expanded="false" title="Local recovery and history">Opening local history…</button>`;
    document.body.append(box);
    const get = id => root.getElementById(id);
    const state = get('state'), panel = root.querySelector('section');
    get('scope').textContent = 'Only this browser profile at ' + location.origin +
        ' can see this history. Other ports and sites have separate storage. Export before moving or clearing site data. Drafts require the same saved project files.';
    const toggle = open => {
        panel.hidden = !open;
        state.setAttribute('aria-expanded', String(open));
    };
    state.onclick = () => toggle(panel.hidden);
    get('close').onclick = () => toggle(false);
    const select = root.querySelector('select');
    return {get, select, file: root.querySelector('input'),
        show(label, error = false) {
            state.textContent = label;
            state.toggleAttribute('data-error', error);
            get('details').textContent = label;
        },
        history(rows) {
            const selected = select.value;
            select.replaceChildren(...rows.map(item => new Option(new Date(item.at).toLocaleString(), item.id)));
            if (rows.some(item => item.id === selected)) select.value = selected;
            get('restore').disabled = rows.length === 0;
        },
        info(text) { get('info').textContent = text; },
    };
}

export function localRecovery(module) {
    if (!module._GeLocalDocument || document.querySelector('meta[name="lucia-versions"]')?.dataset.role === 'preview')
        return null;
    const ui = makeControls();
    let database, current, next = 0, lastCheck = 0;
    const call = (name, type = 'string') => module.ccall(name, type, [], [], {async:true});
    const apply = async (name, bytes) => {
        module.gePreviewRecord = bytes;
        try { return await call(name, 'boolean'); }
        finally { delete module.gePreviewRecord; }
    };
    const errorText = error => error?.name === 'QuotaExceededError' ? 'Storage full. Export your draft.' :
        error?.message || 'Storage unavailable. Export your draft.';
    const fail = (session, error) => {
        if (current !== session) return;
        session.blocked = true;
        ui.show('Local save failed', true);
        ui.info(errorText(error));
    };
    async function load(session) {
        try {
            database ??= await openHistory(indexedDB);
            const head = await readEntry(database, 'heads', session.scope);
            const record = head && !head.clean ? validate(await readEntry(database, 'snapshots', head.id), session.scope) : null;
            if (session !== current) return;
            session.head = head;
            ui.history(head?.history || []);
            if (record) {
                session.restore = record;
                ui.show('Recovering draft…');
            } else ui.show('Local history');
        } catch (error) { fail(session, error); }
        finally { session.loaded = true; }
    }
    function open(scope) {
        const session = current = {scope, loaded:false, last:null, revision:-1};
        ui.history([]);
        ui.info('');
        ui.get('folder').textContent = 'Mirror to folder';
        ui.show('Opening local history…');
        void load(session);
    }
    async function mirror(session, record) {
        if (!session.directory || empty(record)) return;
        try {
            // New files never replace an existing user's project or its sources.
            const file = await session.directory.getFileHandle('Lucia-draft-' + record.id + '.json', {create:true});
            const writer = await file.createWritable();
            try { await writer.write(JSON.stringify(record)); await writer.close(); }
            catch (error) { await writer.abort().catch(() => {}); throw error; }
            if (session === current) ui.info('Mirrored at ' + new Date().toLocaleTimeString());
        } catch {
            session.directory = null;
            if (current === session) {
                ui.get('folder').textContent = 'Mirror to folder';
                ui.info('Folder permission or write failed. The local history is separate. Export is available.');
            }
        }
    }
    function save(session, record) {
        session.writing = true;
        ui.show('Saving locally…');
        commitEntry(database, session.head, record).then(head => {
            session.head = head;
            session.last = record;
            if (session !== current) return;
            ui.history(head.history);
            ui.show(head.clean ? 'Local history' : 'Saved locally');
            return mirror(session, record);
        }).catch(error => fail(session, error)).finally(() => { session.writing = false; });
    }
    async function recover(session, doc, buffers) {
        const record = session.restore;
        session.restore = null;
        if (doc.dirty || buffers !== '[]') throw new Error('Save or discard current changes before restoring. History was preserved.');
        if (record.draft !== '{}' && !await apply('GeLocalApplyDraft', record.draft))
            throw new Error('The saved scene changed or could not load. The snapshot is still available.');
        if (record.buffers !== '[]' && !await apply('GeLocalApplyBuffers', record.buffers))
            throw new Error('Script files changed. Check the scene and export the original snapshot.');
        session.last = record.id === session.head?.id ? record : null;
        session.revision = -1;
        session.blocked = false;
        ui.show('Draft recovered');
        ui.info('Restored as unsaved edits. Your saved files are unchanged.');
    }
    async function boundary() {
        const now = performance.now();
        if (now < next) return;
        next = now + 250;
        const raw = await call('GeLocalDocument');
        if (!raw) return;
        const doc = JSON.parse(raw);
        const scope = JSON.stringify([doc.root,doc.scene]);
        if (scope !== current?.scope) { open(scope); lastCheck = 0; return; }
        const session = current;
        if (!session.loaded || session.writing || (!session.restore && now - lastCheck < 1100)) return;
        lastCheck = now;
        const buffers = await call('GeLocalBuffers');
        if (!buffers) throw new Error('Unsaved scripts could not be captured. Check file conflicts and size.');
        if (session.restore) return recover(session, doc, buffers);
        if (doc.revision !== session.revision || !session.draft) {
            session.draft = doc.dirty ? await call('GeLocalDraft') : '{}';
            if (!session.draft) throw new Error('Scene has unsupported or unresolved changes. Save it manually.');
            session.revision = doc.revision;
        }
        const record = {version:1, scope, draft:session.draft, buffers};
        if (same(session.last, record)) return;
        if ((!session.head || session.head.clean) && empty(record)) { session.last = record; return; }
        if (!session.head?.clean && !session.last && !session.blocked && empty(record)) return;
        record.at = Date.now();
        record.id = crypto.randomUUID();
        session.latest = record;
        if (!session.blocked) save(session, record);
    }
    const action = (id, task) => {
        ui.get(id).onclick = async () => {
            const session = current;
            try {
                if (!session?.loaded || session.writing) throw new Error('Wait for the current local operation.');
                await task(session);
            } catch (error) { ui.info(errorText(error)); }
        };
    };
    action('retry', session => {
        if (!database || !session.head && !session.last) { open(session.scope); return; }
        session.blocked = false;
        session.revision = -1;
        lastCheck = 0;
        ui.info('');
    });
    action('restore', async session => {
        const record = await readEntry(database, 'snapshots', ui.select.value);
        session.restore = validate(record, session.scope);
        ui.info('Waiting for Edit mode…');
    });
    action('download', async session => {
        const selected = ui.select.value;
        const record = session.blocked && session.latest && !empty(session.latest) ? session.latest :
            (selected ? await readEntry(database, 'snapshots', selected) : session.last);
        if (!record || empty(record)) throw new Error('No unsaved draft to export.');
        const url = URL.createObjectURL(new Blob([JSON.stringify(record)], {type:'application/json'}));
        const link = document.createElement('a');
        link.href = url;
        link.download = 'Lucia-draft-' + record.at + '.json';
        link.click();
        setTimeout(() => URL.revokeObjectURL(url), 30000);
    });
    action('import', () => ui.file.click());
    ui.file.onchange = async () => {
        const file = ui.file.files[0], session = current;
        ui.file.value = '';
        try {
            if (!file || file.size > maxBytes) throw new Error('Choose a Lucia draft under 32 MiB.');
            session.restore = validate(JSON.parse(await file.text()),session.scope);
            ui.info('Waiting for Edit mode…');
        } catch (error) { ui.info(errorText(error)); }
    };
    ui.get('folder').hidden = typeof window.showDirectoryPicker !== 'function';
    action('folder', async session => {
        if (session.directory) {
            session.directory = null;
            ui.get('folder').textContent = 'Mirror to folder';
            ui.info('Folder mirroring stopped.');
            return;
        }
        session.directory = await window.showDirectoryPicker({mode:'readwrite'});
        ui.get('folder').textContent = 'Stop mirroring';
        ui.info('New drafts will be copied here for this session.');
        if (session.last) await mirror(session,session.last);
    });
    ui.get('offline').hidden = !document.querySelector('meta[name="lucia-offline"]') ||
        parent !== window || !navigator.serviceWorker;
    action('offline', async () => {
        ui.info('Preparing the editor and previously used resources for offline use…');
        await installOffline();
        ui.info('Offline copy ready. Reopen this same address. New assets may need a connection.');
    });
    return {tick() { return boundary().catch(error => fail(current, error)); }};
}

// An explicit install, never on a tokenized live-version URL. Cache only the
// static engine and resources already used here. Publish the page last so a
// failed install cannot replace a previously working offline page.
async function installOffline() {
    const base = new URL('./', location.href);
    const bundle = new URL('./', import.meta.url);
    const page = new URL('index.html', base);
    if (!/^managed-[a-f0-9]{12}\/$/.test(bundle.href.slice(base.href.length)) ||
        !bundle.href.startsWith(base.href)) throw new Error('Use a standalone staged editor.');
    const registration = await navigator.serviceWorker.register(new URL('lucia-offline.js', base));
    const active = await navigator.serviceWorker.ready;
    if (active.scope !== registration.scope || active.scope !== base.href) throw new Error('Check offline scope.');
    const cache = await caches.open('lucia-static-v1:' + base.href);
    const html = await fetch(page, {cache:'no-store'});
    if (!html.ok || !(await html.clone().text()).includes(bundle.href.slice(base.href.length) + 'WebEditorManaged.mjs'))
        throw new Error('The editor changed. Reopen this version before installing.');
    const urls = new Set([new URL('lucia-editor-logo.webp', base).href]);
    for (const resource of performance.getEntriesByType('resource')) {
        const path = new URL(resource.name);
        if (path.href.startsWith(bundle.href) && !path.search && !path.hash) urls.add(path.href);
    }
    const queue = [...urls];
    if (!queue.some(url => url.endsWith('.data')) || !queue.some(url => url.includes('/dotnet.native.') && url.endsWith('.wasm')))
        throw new Error('Wait for the game to finish opening before installing.');
    await Promise.all(Array.from({length:3}, async () => {
        while (queue.length) {
            const url = queue.pop();
            if (!(await cache.match(url))) await cache.add(url);
        }
    }));
    await cache.put(page, html);
    for (const request of await cache.keys()) {
        if (request.url.startsWith(base.href + 'managed-') && !request.url.startsWith(bundle.href))
            await cache.delete(request);
    }
}
