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
    showProgress('Loading editor assets…');
    await installEditorAssets(Module);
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
    async function frame() {
        try {
            deliverWebKitInput?.();
            const keepRunning = await Module.ccall('GeTickEditor', 'boolean', [], [], { async: true });
            await scriptSession.runPending();
            if (keepRunning) {
                const queue = webKitContext?.getConfiguration?.()?.device.queue;
                if (queue)
                    await queue.onSubmittedWorkDone();
                scheduleFrame();
            } else {
                await projects.close();
            }
        } catch (error) {
            report(error);
        }
    }

    function scheduleFrame() {
        if (document.hidden)
            setTimeout(frame, 33);
        else
            requestAnimationFrame(frame);
    }
    scheduleFrame();
} catch (error) {
    await globalThis.Module?.webEditorProjects?.close();
    report(error);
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
        start(world, sources) {
            const start = async () => {
                if (!scripts) {
                    const install = await compilerDownload;
                    scripts = await install();
                    compilerDownload = undefined;
                }
                const diagnostic = await dispatch(scripts.Compile, sources);
                if (diagnostic) {
                    reportScriptError(diagnostic);
                    return;
                }
                // The module has registered its types. Bind saved scene values on the
                // native main thread before any game code reads them in OnCreate.
                running = true;
                if (!module.ccall('GeBindBrowserScriptComponents', 'boolean', ['number'], [world]))
                    throw new Error('The active scene changed while scripts were compiling.');
                await dispatch(scripts.Start, world);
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
            if (running && !pending)
                pending = () => dispatch(scripts.Tick, delta);
        },
        requestStop() {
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
