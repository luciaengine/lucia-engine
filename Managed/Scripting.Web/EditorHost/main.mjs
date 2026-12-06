import { dotnet } from './_framework/dotnet.js';

const pageModule = globalThis.Module;
const { canvas, print, printErr } = pageModule;
try {
    // Reserve loaded workers for Mono, the engine job pool, asset IO, and OPFS at startup.
    const { Module, getAssemblyExports, getConfig, runMain } = await dotnet
        .withConfig({ pthreadPoolInitialSize: 16, pthreadPoolUnusedSize: 4 })
        .withModuleConfig({ canvas, print, printErr }).create();
    await runMain(getConfig().mainAssemblyName, []);
    globalThis.geInstallEditorInput?.();
    delete globalThis.geInstallEditorInput;
    const deliverWebKitInput = globalThis.geDeliverWebKitInput;
    delete globalThis.geDeliverWebKitInput;
    const installEditorAssets = globalThis.geInstallEditorAssets;
    delete globalThis.geInstallEditorAssets;
    await installEditorAssets(Module);
    const prepareEditorShaders = globalThis.gePrepareEditorShaders;
    delete globalThis.gePrepareEditorShaders;
    const prepareShaders = () => prepareEditorShaders(Module);
    const shaders = createShaderDownload(prepareShaders);
    Module.webEditorShaders = shaders;
    if (new URLSearchParams(location.search).get('project'))
        shaders.mount(await prepareShaders());
    const prepareScripts = async () => {
        const assets = getConfig().luciaScriptCompiler;
        const images = await Promise.all(assets.map(downloadCompilerAssembly));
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
    await prepareStorage(Module);
    const status = await Module.ccall('GeStartEditor', 'number', [], [], { async: true });
    if (status !== 0)
        throw new Error('The native editor failed to start.');
    pageModule.onRuntimeInitialized();

    // WebKit forwards WebGPU commands and bind-group destruction to its GPU process.
    // Yield to that process between frames so a costly view cannot fill the IPC buffer.
    const webKitContext = navigator.vendor === 'Apple Computer, Inc.' ? canvas.getContext('webgpu') : null;
    async function frame() {
        try {
            deliverWebKitInput?.();
            const keepRunning = await Module.ccall('GeTickEditor', 'boolean', [], [], { async: true });
            shaders.mountReady();
            await scriptSession.runPending();
            if (keepRunning) {
                const queue = webKitContext?.getConfiguration?.()?.device.queue;
                if (queue)
                    await queue.onSubmittedWorkDone();
                scheduleFrame();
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
    report(error);
}

function createShaderDownload(prepare) {
    let state = 0;
    let downloading = false;
    let ready;

    function mount(install) {
        install();
        state = 1;
    }

    function fail(error) {
        console.error('Could not load the editor shader cache', error);
        downloading = false;
        state = -1;
    }

    return {
        mount,
        mountReady() {
            if (!ready)
                return;
            const install = ready;
            ready = undefined;
            try {
                mount(install);
            } catch (error) {
                fail(error);
            }
        },
        poll() {
            if (state < 0) {
                state = 0;
                return -1;
            }
            if (!state && !downloading) {
                downloading = true;
                void prepare().then(install => {
                    ready = install;
                }, fail);
            }
            return state;
        },
    };
}

async function downloadCompilerAssembly(asset) {
    const url = new URL(`./_framework/${asset.name}`, import.meta.url);
    const response = await fetch(url, { integrity: asset.hash });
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
                const diagnostic = await scripts.Start(world, sources);
                running = !diagnostic;
                if (diagnostic)
                    reportScriptError(diagnostic);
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
                pending = () => scripts.Tick(delta);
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
                await scripts.Stop();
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
                        await scripts.Stop();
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

function report(error) {
    console.error(error);
    const status = document.getElementById('msg');
    if (status)
        status.textContent = String(error);
}
