import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';

const host = new URL('../../Managed/Scripting.Web/EditorHost/main.mjs', import.meta.url);
const source = await readFile(process.argv[2] ?? host, 'utf8');
assert.ok(!source.includes('gePrepareEditorShaders'), 'main.mjs should not wait on a bulk shader preload');
const begin = source.indexOf('async function downloadAssemblies(');
const end = source.indexOf('async function downloadCompilerAssembly(', begin);
assert.ok(begin >= 0 && end > begin);

let inFlight = 0;
let maxInFlight = 0;
const downloadCompilerAssembly = async asset => {
    inFlight++;
    maxInFlight = Math.max(maxInFlight, inFlight);
    await new Promise(resolve => setTimeout(resolve, (asset.id % 3) + 1));
    inFlight--;
    return asset.id * 10;
};
const downloadAssemblies = new Function(
    'downloadCompilerAssembly',
    source.slice(begin, end) + ';return downloadAssemblies;'
)(downloadCompilerAssembly);

const assets = Array.from({ length: 30 }, (_, id) => ({ id }));
const result = await downloadAssemblies(assets, 6);
assert.deepEqual(result, assets.map(a => a.id * 10));
assert.ok(maxInFlight > 1 && maxInFlight <= 6, `expected bounded concurrency <= 6, got ${maxInFlight}`);
console.log('Bounded assembly download ordering and concurrency passed');

// Exercise the runtime configuration with the boot builder used by the staged host.
const bootBegin = source.indexOf('await dotnet');
const bootEnd = source.indexOf('.create();', bootBegin);
assert.ok(bootBegin >= 0 && bootEnd > bootBegin);
const configure = new Function(
    'dotnet', 'isWebKit', 'canvas', 'print', 'printErr',
    'return ' + source.slice(bootBegin + 'await '.length, bootEnd)
);
for (const webKit of [false, true]) {
    const boot = {
        withConfig(config) { this.config = config; return this; },
        withModuleConfig() { return this; },
    };
    configure(boot, webKit);
    assert.ok(boot.config.pthreadPoolInitialSize > 1, 'Keep native worker threads enabled');
    assert.ok(boot.config.runtimeOptions?.includes('--no-jiterpreter-traces-enabled'),
        'Skip Mono traces with an incompatible shared memory limit');
}
console.log('Threaded WebEditor runtime configuration passed');
