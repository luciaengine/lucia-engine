import { localRecovery } from './recovery.mjs';
const pageModule = globalThis.Module;
const { canvas, print, printErr } = pageModule;
const isWebKit = navigator.vendor === 'Apple Computer, Inc.';
try {
    showProgress('Checking project storage…');
    if (!globalThis.crossOriginIsolated || !globalThis.SharedArrayBuffer)
        throw new Error('Open the editor on a secure site with cross-origin isolation enabled.');
    if (!navigator.gpu)
        throw new Error('The editor needs WebGPU. Open it in a browser with WebGPU enabled.');
    // A private window can expose the storage API but refuse the root.
    // Check first, before WasmFS waits for the storage worker to mount it.
    try {
        await navigator.storage.getDirectory();
    } catch (cause) {
        throw new Error('Project storage is unavailable. Use a regular browser window and allow this site to store data.', { cause });
    }

    showProgress('Starting runtime…');
    const { dotnet } = await import('./_framework/dotnet.js');
    // Reserve loaded workers for Mono, the engine job pool, asset IO, and OPFS at startup.
    const { Module, getAssemblyExports, getConfig, runMain } = await dotnet
        .withConfig({
            pthreadPoolInitialSize: isWebKit ? 10 : 16,
            pthreadPoolUnusedSize: isWebKit ? 2 : 4,
            // The pinned threaded runtime emits traces for a 2 GiB maximum. The
            // editor shares a growable 4 GiB memory with the script compiler.
            runtimeOptions: ['--no-jiterpreter-traces-enabled'],
        })
        .withModuleConfig({ canvas, print, printErr }).create();
    await runMain(getConfig().mainAssemblyName, []);
    globalThis.geInstallEditorInput?.();
    delete globalThis.geInstallEditorInput;
    const deliverWebKitInput = globalThis.geDeliverWebKitInput;
    delete globalThis.geDeliverWebKitInput;
    const installEditorAssets = globalThis.geInstallEditorAssets;
    delete globalThis.geInstallEditorAssets;
    const prepareScripts = async () => {
        const assets = getConfig().luciaScriptCompiler;
        const images = await downloadAssemblies(assets);
        return async () => {
            const exports = await getAssemblyExports('Lucia.Web.Editor.dll');
            const { Program, BrowserPlayMode } = exports.Lucia.Web.Editor;
            // Threaded Mono requires asynchronous JavaScript calls into managed code.
            for (const [index, asset] of assets.entries())
                await Program.LoadCompilerAssembly(asset.virtualPath.replace(/\.wasm$/, ''), images[index]);
            return BrowserPlayMode;
        };
    };
    const scriptSession = createScriptSession(Module, prepareScripts);
    // A background version will enter Play as soon as its project opens.
    // Overlap only network work. Mono installation still happens between ticks.
    if (parent !== window && document.querySelector('meta[name="lucia-versions"]')?.dataset.role === 'preview')
        scriptSession.prefetch();
    showProgress('Loading editor assets…');
    await installEditorAssets(Module);
    Module.webScriptSession = scriptSession;
    globalThis.Module = Module;
    if (!navigator.locks)
        throw new Error('The editor needs Web Locks to protect your projects. Open it in a browser with Web Locks enabled.');
    let startupNotice;
    const projects = createProjectAccess(navigator.locks, message => {
        if (document.getElementById('boot'))
            startupNotice = message;
        else
            showProjectNotice(message);
    });
    Module.webEditorProjects = projects;
    const params = new URLSearchParams(location.search);
    const replant = params.get('replant') === '1' || params.getAll('GE_REPLANT').includes('1');
    const resets = replant && Module.FS.analyzePath('/SeedProject').exists
        ? Module.FS.readdir('/SeedProject').filter(name => name !== '.' && name !== '..').map(name => '/project/' + name)
        : [];
    showProgress('Opening project storage…');
    await projects.start(resets, async () => {
        await prepareStorage(Module);
        showProgress('Starting editor…');
        const status = await Module.ccall('GeStartEditor', 'number', [], [], { async: true });
        if (status !== 0)
            throw new Error('The native editor failed to start.');
    });
    pageModule.onRuntimeInitialized();
    if (startupNotice)
        showProjectNotice(startupNotice);

    // WebKit forwards WebGPU commands and bind-group destruction to its GPU process.
    // Yield to that process between frames so a costly view cannot fill the IPC buffer.
    const webKitContext = isWebKit ? canvas.getContext('webgpu') : null;
    const live = connectVersions(scriptSession, scheduleFrame, Module);
    const recovery = localRecovery(Module);
    const foreground = live && !isWebKit ? previewQueue(canvas) : null;
    // Slow startup draws can take longer than the entire warmup interval.
    // Leave room for the visible game after each draw, even in that case.
    let nextWarmDraw = 0;
    // The web editor queues the startup scene on tick eight. Avoid building
    // pipelines for the empty view in a hidden preview before then.
    let startupTicks = 7;
    async function frame() {
        const started = live?.warming ? performance.now() : undefined;
        try {
            deliverWebKitInput?.();
            const throttle = started !== undefined && foreground;
            let pending = throttle ? foreground.deferDraw(started) : false;
            const preparing = live?.preparing && !isWebKit;
            if (preparing) {
                pending = startupTicks > 0 || performance.now() < nextWarmDraw;
                if (startupTicks > 0) --startupTicks;
            }
            const keepRunning = await Module.ccall('GeTickEditor', 'boolean', ['boolean'], [pending], { async: true });
            if (preparing && !pending) nextWarmDraw = performance.now() + 150;
            if (throttle && !pending) foreground.submitted(performance.now() - started);
            // Reserve the next refresh before crossing to Mono. If the worker
            // misses it, resume as soon as the tick finishes, without waiting
            // another display interval. Never run two engine ticks concurrently.
            const refresh = keepRunning && scriptSession.running && !isWebKit &&
                !preparing && !live?.warming && !document.hidden
                ? new Promise(resolve => requestAnimationFrame(resolve)) : null;
            await scriptSession.runPending();
            if (live?.pending)
                await live.boundary();
            if (keepRunning && recovery && !live?.parked && !live?.pending && !scriptSession.running)
                await recovery.tick();
            if (keepRunning && !live?.parked) {
                const queue = webKitContext?.getConfiguration?.()?.device.queue;
                if (queue)
                    await queue.onSubmittedWorkDone();
                if (refresh && !live?.warming && !document.hidden)
                    void refresh.then(frame);
                else
                    scheduleFrame(started);
            } else if (!keepRunning) {
                await projects.close();
            }
        } catch (error) {
            live?.failed();
            report(error);
        }
    }

    function scheduleFrame(started) {
        if (document.hidden)
            setTimeout(frame, 33);
        // The invisible cross-origin frame may get only one animation callback
        // per second. Advance startup on a timer until the first switch.
        else if (live?.preparing)
            setTimeout(frame, startupTicks > 0 ? 12 : 24);
        else if (live?.warming)
            scheduleDuringPreview(frame, window, started);
        else
            requestAnimationFrame(frame);
    }
    scheduleFrame();
} catch (error) {
    await globalThis.Module?.webEditorProjects?.close();
    report(error);
}

// A promise belongs to this editor's last submission. Do not await it on the
// input path. Clear the gate on loss so the renderer can recover its device.
function previewQueue(canvas) {
    let pending = false, retryAt = 0, interval = 0;
    function done() { pending = false; }
    return {
        deferDraw(now) {
            return pending && now < retryAt;
        },
        submitted(elapsed, now) {
            // Queue callbacks can arrive late during Wasm startup. Retry one
            // draw at a time, backing off if the GPU still hasn't caught up.
            // Keep at most one completion request in flight.
            if (pending) {
                interval = Math.min(96, interval * 2);
                retryAt = (now ?? performance.now()) + interval;
                return;
            }
            // Probe at half the native frame budget during preview startup.
            // Avoid polling cheap frames. A moderate tick gets a shorter
            // first retry in case only the completion callback is delayed.
            if (elapsed < 8) return;
            const queue = canvas.getContext('webgpu')?.getConfiguration?.()?.device.queue;
            if (!queue?.onSubmittedWorkDone) return;
            pending = true;
            interval = elapsed < 16 ? 24 : 48;
            retryAt = (now ?? performance.now()) + interval;
            queue.onSubmittedWorkDone().then(done, done);
        },
    };
}

// Starting a second WebGPU editor can delay animation callbacks in the visible frame.
// Race one timer against the next frame only during preview startup. The next pair is
// scheduled after native and managed work have finished, so ticks never overlap.
function scheduleDuringPreview(frame, view, started) {
    let pending = true;
    function run() {
        if (!pending) return;
        pending = false;
        view.clearTimeout(timer);
        view.cancelAnimationFrame(animation);
        frame();
    }
    const animation = view.requestAnimationFrame(run);
    // Count work already spent on this frame. Retain a yield for input and rendering
    // even when a native or script tick exhausted the fallback interval.
    const elapsed = started === undefined ? 0 : view.performance.now() - started;
    const timer = view.setTimeout(run, Math.max(4, 17 - elapsed));
}

async function downloadAssemblies(assets, concurrency = 6) {
    const images = new Array(assets.length);
    let next = 0;
    const worker = async () => {
        while (next < assets.length) {
            const index = next++;
            images[index] = await downloadCompilerAssembly(assets[index]);
        }
    };
    await Promise.all(Array.from({ length: Math.min(concurrency, assets.length) }, worker));
    return images;
}

async function downloadCompilerAssembly(asset) {
    const url = new URL(`./_framework/${asset.name}`, import.meta.url);
    let response;
    try {
        response = await fetch(url, { integrity: asset.hash });
    } catch {
        response = await fetch(url, { integrity: asset.hash });
    }
    if (!response.ok)
        throw new Error(`Could not download ${asset.virtualPath} (HTTP ${response.status}).`);
    return new Uint8Array(await response.arrayBuffer());
}

function createScriptSession(module, prepareScripts) {
    let scripts;
    let compilerDownload;
    let preparingStart;
    let pending;
    let running = false;
    let activeSource;
    let firstTick = false;
    let startupError = false;
    const reportScriptError = diagnostic =>
        module.ccall('GeReportBrowserScriptError', null, ['string'], [diagnostic]);

    // No native frame advances while this one synchronous system callback runs on Mono's worker.
    async function dispatch(method, ...args) {
        const ticket = module.ccall('GeBeginBrowserScriptDispatch', 'number', [], []);
        if (!ticket)
            throw new Error('The previous script update has not finished.');
        try {
            return await method(...args, ticket);
        } finally {
            module.ccall('GeEndBrowserScriptDispatch', null, ['number'], [ticket]);
        }
    }

    // C++ copies requests into this slot while the native frame is on the
    // stack. All managed calls run after that frame has returned to JavaScript.
    return {
        get loading() { return Boolean(preparingStart); },
        get running() { return running; },
        get failed() { return startupError; },
        holdTicks: false,
        prefetch() {
            if (scripts || compilerDownload) return;
            const download = compilerDownload = prepareScripts();
            void download.catch(() => {
                if (compilerDownload === download) compilerDownload = undefined;
            });
        },
        async capture(includeEmpty = false) {
            if (!running) return null;
            const record = await dispatch(scripts.CapturePreview);
            if (!record) throw new Error('Capture failed');
            const { systems, skipped } = JSON.parse(record);
            if (!includeEmpty && !systems.length) return { count: 0, skipped };
            return { record, count: systems.length, skipped, identity: await scriptIdentity(activeSource) };
        },
        async restore(packet) {
            if (!running || !firstTick || packet.identity !== await scriptIdentity(activeSource))
                return false;
            firstTick = false;
            return await dispatch(scripts.RestorePreview, packet.record);
        },
        start(world, sources) {
            startupError = false;
            const start = async () => {
                if (!scripts) {
                    const install = await compilerDownload;
                    scripts = await install();
                    compilerDownload = undefined;
                }
                const diagnostic = await dispatch(scripts.Compile, sources);
                if (diagnostic) {
                    startupError = true;
                    reportScriptError(diagnostic);
                    return;
                }
                // The module has registered its types. Bind saved scene values on the
                // native main thread before any game code reads them in OnCreate.
                running = true;
                if (!module.ccall('GeBindBrowserScriptComponents', 'boolean', ['number'], [world]))
                    throw new Error('The active scene changed while scripts were compiling.');
                await dispatch(scripts.Start, world);
                firstTick = true;
                activeSource = sources;
            };
            if (scripts) {
                pending = start;
                return;
            }

            // Fetch off the frame loop. Queue managed loading only when the download is ready.
            preparingStart = start;
            const download = compilerDownload ??= prepareScripts();
            void download.then(() => {
                if (preparingStart === start)
                    pending = start;
            }, error => {
                if (compilerDownload === download)
                    compilerDownload = undefined;
                if (preparingStart === start)
                    pending = () => { throw error; };
            });
        },
        tick(delta) {
            if (running && !pending && !this.holdTicks) {
                firstTick = false;
                pending = () => dispatch(scripts.Tick, delta);
            }
        },
        requestStop() {
            activeSource = undefined;
            firstTick = false;
            if (preparingStart) {
                preparingStart = undefined;
                pending = undefined;
            }
            if (!running && !pending)
                return true;
            pending = async () => {
                running = false;
                await dispatch(scripts.Stop);
            };
            return false;
        },
        async runPending() {
            const operation = pending;
            pending = undefined;
            if (!operation)
                return;
            preparingStart = undefined;
            try {
                await operation();
            } catch (error) {
                startupError = true;
                activeSource = undefined;
                reportScriptError(String(error));
                if (running) {
                    running = false;
                    try {
                        await dispatch(scripts.Stop);
                    } catch (stopError) {
                        reportScriptError(String(stopError));
                    }
                }
            }
        },
    };
}

async function prepareStorage(module) {
    module.ccall('GePrepareEditorStorage', null, [], []);
    const deadline = performance.now() + 30_000;
    while (!module.ccall('GeEditorStoragePrepared', 'boolean', [], [])) {
        if (performance.now() >= deadline)
            throw new Error('Project storage did not start.');
        await new Promise(resolve => setTimeout(resolve, 10));
    }
}

// Each tab owns its current project until a switch succeeds. Web Locks are
// scoped to this origin, just like the editor's project storage. The browser
// also releases them when the page closes or its process ends.
function createProjectAccess(locks, notify) {
    let current;
    let pending;
    const resets = new Map();
    const key = path => path.replace(/\/+$/, '');

    async function acquire(path) {
        try {
            const release = await new Promise((resolve, reject) => {
                const done = locks.request('lucia:project:' + path, { ifAvailable: true }, lock => {
                    if (!lock) {
                        resolve(null);
                        return;
                    }
                    return new Promise(unlock => resolve(() => {
                        unlock();
                        return done;
                    }));
                });
                done.catch(reject);
            });
            if (!release)
                notify('This project is open in another tab. Choose a different project or close that tab and try again.');
            return release;
        } catch (error) {
            console.error(error);
            notify('Could not check whether another tab is using this project. Try again.');
            return null;
        }
    }

    return {
        // Two new tabs can both see an empty storage root. Serialize the
        // initial seed copy, then let each editor run independently. Explicit
        // resets must also respect any projects already open in other tabs.
        async start(resetPaths, operation) {
            return locks.request('lucia:editor:startup', async () => {
                try {
                    for (const path of resetPaths) {
                        const release = await acquire(path);
                        if (!release)
                            throw new Error('Close the starter project in the other tab before resetting it.');
                        resets.set(path, release);
                    }
                    await operation();
                    await this.finish(true);
                } finally {
                    for (const release of resets.values())
                        await release();
                    resets.clear();
                }
            });
        },
        async reserve(path, creating = false) {
            path = key(path);
            if (!creating && (current?.path === path || pending?.path === path))
                return true;
            if (pending)
                return false;
            const release = resets.get(path) ?? await acquire(path);
            if (!release)
                return false;
            resets.delete(path);
            pending = {path, release};
            return true;
        },
        finish(opened) {
            if (!pending)
                return;
            const previous = opened ? current : pending;
            if (opened)
                current = pending;
            pending = undefined;
            return previous?.release();
        },
        async write(path, operation) {
            const release = await acquire(key(path));
            if (!release)
                return false;
            try {
                await operation();
                return true;
            } finally {
                await release();
            }
        },
        close() {
            const released = Promise.all([pending?.release(), current?.release()]);
            pending = current = undefined;
            return released;
        },
    };
}

function showProjectNotice(message) {
    document.getElementById('project-notice')?.remove();
    const notice = document.createElement('div');
    notice.id = 'project-notice';
    notice.setAttribute('role', 'alert');
    notice.style.cssText = 'position:fixed;top:24px;left:50%;transform:translateX(-50%);z-index:11;' +
        'width:max-content;max-width:min(28rem,80vw);padding:14px 20px;border-radius:14px;' +
        'background:#102e41;color:#fff4df;box-shadow:0 6px 24px #0006;pointer-events:none;' +
        'font:500 15px/1.45 system-ui;text-align:center';
    notice.textContent = message;
    document.body.appendChild(notice);
    setTimeout(() => notice.remove(), 7500);
}

function showProgress(message) {
    const status = document.getElementById('msg');
    if (status)
        status.textContent = message;
}

function report(error) {
    console.error(error);
    document.getElementById('bar')?.remove();
    const status = document.getElementById('msg');
    if (status) {
        status.style.maxWidth = 'min(32rem, 85vw)';
        status.style.textAlign = 'center';
        status.textContent = error?.message || String(error);
    }
}

// Called only for an explicit handoff. Source text stays in the editor.
async function scriptIdentity(source) {
    const files = Object.entries(JSON.parse(source)).sort(([a], [b]) => a < b ? -1 : a > b ? 1 : 0);
    const query = new URLSearchParams(location.search);
    const data = JSON.stringify([query.get('project'), query.get('scene'), files]);
    const sum = await crypto.subtle.digest('SHA-256', new TextEncoder().encode(data));
    return Array.from(new Uint8Array(sum), value => value.toString(16).padStart(2, '0')).join('');
}

// Only the local session server supplies the parent origin and role, never URL parameters.
// The transferable port is private to this editor instance. Nothing is written to storage.
// Every call runs after GeTickEditor and managed work have returned. Never enter
// the runtime from a message handler while an editor frame is on the stack.
function nativeVersions(module) {
    if (typeof module._GePreviewStatus !== 'function') return null;
    const drafts = typeof module._GePreviewDraft === 'function' && typeof module._GePreviewApplyDraft === 'function';
    const buffers = drafts && typeof module._GePreviewBuffers === 'function' &&
        typeof module._GePreviewApplyBuffers === 'function';
    async function apply(method, record) {
        module.gePreviewRecord = record;
        try {
            return await module.ccall(method, 'boolean', [], [], { async: true });
        } finally {
            delete module.gePreviewRecord;
        }
    }
    return {
        status: () => module._GePreviewStatus(),
        start: () => module.ccall('GePreviewStart', 'boolean', [], [], { async: true }),
        capture: () => module.ccall('GePreviewCapture', 'string', [], [], { async: true }),
        restore: record => apply('GePreviewRestore', record),
        buffers: buffers ? () => module.ccall('GePreviewBuffers', 'string', [], [], { async: true }) : null,
        applyBuffers: buffers ? record => apply('GePreviewApplyBuffers', record) : null,
        draft: drafts ? () => module.ccall('GePreviewDraft', 'string', [], [], { async: true }) : null,
        applyDraft: drafts ? record => apply('GePreviewApplyDraft', record) : null,
    };
}

function connectVersions(session, schedule, module) {
    const config = document.querySelector('meta[name="lucia-versions"]');
    if (!config || parent === window || !/^http:\/\/127\.0\.0\.1:[0-9]{1,5}$/.test(config.content))
        return null;
    const { port1: port, port2: peer } = new MessageChannel();
    const world = nativeVersions(module);
    const bridge = versionBridge(session, schedule, config.dataset.role, data => port.postMessage(data), world);
    port.onmessage = event => bridge.command(event.data);
    parent.postMessage(world?.buffers ? 'lucia-versions/4' : world?.draft ? 'lucia-versions/3' : world ? 'lucia-versions/2' : 'lucia-versions/1', config.content, [peer]);
    return bridge;
}

function versionBridge(session, schedule, role, send, world = null) {
    let parked = false;
    let request = null;
    let incoming = null;
    let used = false;
    let busy = false;
    let primed = false;
    let playing = false;
    let warming = false;
    let poll = 0;
    const maxWorld = 16 * 1024 * 1024;
    function validWorld(record) {
        return typeof record === 'string' && record.length > 0 && record.length <= maxWorld;
    }
    function validBuffers(record) {
        return typeof record === 'string' && record.length > 0 && record.length <= 2 * 1024 * 1024;
    }
    function validScripts(packet) {
        return typeof packet.record === 'string' && packet.record.length <= 1048576 &&
            /^[a-f0-9]{64}$/.test(packet.identity);
    }
    function announce(status) {
        const next = status === 2 || status === 3;
        if ((next || status === 0) && next !== playing) {
            playing = next;
            send({ type: 'play', playing });
        }
    }

    async function activate(packet) {
        // Only a background Play that has returned to the frame boundary can consume this packet.
        used = busy = true;
        try {
            if (!validWorld(packet?.world) || Boolean(packet.record) !== session.running ||
                (session.running && !validScripts(packet)) || !await world.restore(packet.world) ||
                (session.running && !await session.restore(packet)) ||
                (packet.buffers !== undefined && (!validBuffers(packet.buffers) || !world.applyBuffers ||
                    !await world.applyBuffers(packet.buffers)))) {
                failed();
                return;
            }
            session.holdTicks = false;
            parked = primed = false;
            schedule();
            send({ type: 'active' });
        } catch {
            failed();
        } finally {
            busy = false;
        }
    }

    function failed() {
        incoming = request = null;
        send({ type: 'failed' });
    }
    return {
        get pending() {
            if (request || (incoming && (session.running || session.failed))) return true;
            // Do not call into native code on every frame. This monitor exists only in a paired original.
            if (world && role === 'original' && --poll <= 0) {
                poll = 12;
                return true;
            }
            return false;
        },
        get parked() { return parked; },
        get preparing() { return role === 'preview' && !used && !parked; },
        get warming() { return warming && playing && !parked; },
        failed,
        command(message) {
            if (!message) return;
            if (world && role === 'original' && message.type === 'warming') {
                warming = message.enabled === true;
                return;
            }
            if (message.type === 'draft' && role === 'original' && world?.draft && !request && !parked) {
                request = { draftOnly: true };
                return;
            }
            if (world && role === 'preview' && !used && !request && !busy) {
                if (message.type === 'prime' && !primed) {
                    session.holdTicks = true;
                    request = { prime: true, draft: message.draft, started: false, sceneDeadline: performance.now() + 60_000 };
                    if (parked) {
                        parked = false;
                        schedule();
                    }
                    return;
                }
                if (message.type === 'activate' && primed && parked)
                    return activate(message.packet);
            }
            if (message.type === 'resume' && !primed) {
                // A slow capture may still be awaiting the script callback when the host times out.
                request = null;
                if (parked) {
                    parked = false;
                    schedule();
                    send({ type: 'active' });
                }
                return;
            }
            if (request || busy || primed) return;
            if (message.type === 'park' && !parked) {
                request = { capture: role === 'original' && message.capture === true, native: message.native === true };
            } else if (message.type === 'prepare' && role === 'preview' && !busy && !used && !parked) {
                used = true;
                const packet = message.packet;
                if (packet && (session.running || session.loading || !validScripts(packet))) {
                    failed();
                    return;
                }
                if (message.draft !== undefined || message.buffers !== undefined) {
                    if (packet || !world?.applyDraft ||
                        (message.draft !== undefined && !validWorld(message.draft)) ||
                        (message.buffers !== undefined && (!world.applyBuffers || !validBuffers(message.buffers))))
                        return failed();
                    request = { edit: true, draft: message.draft, buffers: message.buffers,
                        sceneDeadline: performance.now() + 60_000 };
                    return;
                }
                incoming = packet || null;
                send({ type: incoming ? 'waiting' : 'active' });
            }
        },
        async boundary() {
            busy = true;
            try {
                if (request) {
                    const pending = request;
                    if (pending.draftOnly) {
                        const draft = await world.draft();
                        if (!validWorld(draft)) throw new Error('Cannot stage scene edits');
                        if (request !== pending) return;
                        request = null;
                        send({ type: 'draft', draft: draft === '{}' ? undefined : draft });
                        return;
                    }
                    if (pending.prime || pending.edit) {
                        const status = world.status();
                        // The frame can connect before the project has installed its scene controller.
                        if (status < 0 && !pending.started && performance.now() < pending.sceneDeadline) return;
                        if (status < 0 || session.failed || status === 3 || (pending.started && status === 0))
                            throw new Error('Preview unavailable');
                        if (!pending.started) {
                            if (status === 1) return;
                            if (status !== 0) throw new Error('Preview left Edit mode');
                            if (pending.draft !== undefined) {
                                if (!validWorld(pending.draft) || !world.applyDraft ||
                                    !await world.applyDraft(pending.draft)) throw new Error('Cannot recover scene edits');
                                pending.draft = undefined;
                                // Finish the recovered scene's first editor frame before starting gameplay.
                                if (!pending.edit) return;
                            }
                            if (pending.edit) {
                                if (pending.buffers !== undefined && !await world.applyBuffers(pending.buffers))
                                    throw new Error('Cannot recover script buffers');
                                request = null;
                                send({ type: 'active' });
                                return;
                            }
                            if (!await world.start()) throw new Error('Could not enter Play');
                            pending.started = true;
                            return;
                        }
                        if (status !== 2 || session.loading) return;
                        request = null;
                        parked = primed = true;
                        send({ type: 'primed' });
                        return;
                    }
                    if (pending.capture && session.loading) {
                        request = null;
                        send({ type: 'loading' });
                        return;
                    }
                    let packet = null;
                    if (pending.capture && world) {
                        const status = world.status();
                        if (status === 2 || status === 3) {
                            if (!pending.native || session.failed) throw new Error('Preview incompatible');
                            const record = await world.capture();
                            if (!validWorld(record)) throw new Error('World unavailable');
                            packet = { ...await session.capture(true), world: record };
                        } else if (status !== 0 || pending.native) {
                            throw new Error('Play changed during switch');
                        } else if (world.draft) {
                            const draft = await world.draft();
                            if (!validWorld(draft)) throw new Error('Cannot stage scene edits');
                            if (draft !== '{}') packet = { draft };
                        }
                        // Capture text at the switch. Users can keep editing after the scene was staged.
                        if (world.buffers) {
                            const buffers = await world.buffers();
                            if (!validBuffers(buffers)) throw new Error('Cannot read script buffers');
                            if (buffers !== '[]') packet = { ...packet, buffers };
                        }
                    } else if (pending.capture) {
                        packet = await session.capture();
                    }
                    if (request !== pending) return;
                    request = null;
                    parked = true;
                    send({ type: 'parked', packet });
                } else if (incoming && (session.running || session.failed)) {
                    const packet = incoming;
                    incoming = null;
                    if (session.failed || !await session.restore(packet)) {
                        parked = true;
                        failed();
                        return;
                    }
                    send({ type: 'restored' });
                } else if (world && role === 'original') {
                    announce(world.status());
                }
            } catch {
                if (role === 'preview') parked = true;
                failed();
            } finally {
                busy = false;
            }
        }
    };
}
