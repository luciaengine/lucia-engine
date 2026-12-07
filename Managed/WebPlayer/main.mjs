import { dotnet } from './_framework/dotnet.js';

const page = globalThis.Module;
try {
    const { Module, runMain, getConfig } = await dotnet
        .withConfig({ pthreadPoolInitialSize: 16, pthreadPoolUnusedSize: 4 })
        .withModuleConfig({ canvas: page.canvas, print: page.print, printErr: page.printErr })
        .create();
    await runMain(getConfig().mainAssemblyName, []);
    if (await Module.ccall('GeStartWebPlayer', 'number', [], [], { async: true }) !== 0)
        throw new Error('Web Player initialization failed.');
    page.onRuntimeInitialized();
    async function frame() {
        if (await Module.ccall('GeTickWebPlayer', 'number', [], [], { async: true }))
            requestAnimationFrame(frame);
    }
    requestAnimationFrame(frame);
} catch (error) {
    document.getElementById('msg').textContent = String(error);
    console.error(error);
}
