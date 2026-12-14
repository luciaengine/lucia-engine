// The browser side of WorkerShaderCompiles: the compiler Worker, the compiles it runs and the
// programs that Cache Storage keeps. Linked into every web module with --js-library.
addToLibrary({
    // The compiles by id. An entry is done when its state is 1 (Cache Storage held the program:
    // bytes), 2 (the Worker compiled every stage: stages) or 3 (it failed: error).
    // A string: the library emits it as the variable's initializer.
    $geShaderCompiles: '{next: 1, pending: new Map(), worker: null}',

    // A program is kept under its key, which names the program's content and the engine's compile
    // target, so a key never names two programs. Rejects where the page has no Cache Storage.
    $geShaderProgramUrl: key => 'opengine-shader-programs/' + key + '.shaderpkg',
    $geShaderProgramStore: () => typeof caches === 'undefined' ? Promise.reject(new Error('no Cache Storage'))
                                                               : caches.open('opengine-shader-programs'),

    $geFailShaderCompile: (entry, error) => {
        entry.error = error;
        entry.state = 3;
    },

    $geShaderCompilerWorker__deps: ['$geShaderCompiles', '$geFailShaderCompile'],
    $geShaderCompilerWorker: url => {
        if (geShaderCompiles.worker)
            return geShaderCompiles.worker;
        const worker = new Worker(url, {type: 'module'});
        worker.onmessage = ({data}) => {
            const entry = geShaderCompiles.pending.get(data.id);
            if (!entry)
                return;
            if (data.error) {
                geFailShaderCompile(entry, data.error);
            } else {
                entry.stages = data.stages;
                entry.state = 2;
            }
        };
        worker.onerror = event => {
            const error = `The shader compiler Worker failed (${event.message || 'it did not load'}). ` +
                          `Serve ${url} and the files beside it with the engine module.`;
            for (const entry of geShaderCompiles.pending.values())
                if (entry.state === 0)
                    geFailShaderCompile(entry, error);
            geShaderCompiles.worker = null;
        };
        geShaderCompiles.worker = worker;
        return worker;
    },

    // Looks the program up in Cache Storage and posts its stages to the compiler Worker on a miss.
    // The Worker starts from workerUrl on the first compile. Returns the compile's id.
    ge_StartWorkerCompile__deps: ['$UTF8ToString', '$geShaderCompiles', '$geShaderProgramUrl',
                                  '$geShaderProgramStore', '$geShaderCompilerWorker', '$geFailShaderCompile'],
    ge_StartWorkerCompile: (workerUrl, key, stages) => {
        const id = geShaderCompiles.next++;
        const entry = {state: 0, error: null, stages: null, bytes: null};
        geShaderCompiles.pending.set(id, entry);
        const url = UTF8ToString(workerUrl);
        const programUrl = geShaderProgramUrl(UTF8ToString(key));
        const message = {id, requests: JSON.parse(UTF8ToString(stages))};
        geShaderProgramStore()
            .then(store => store.match(programUrl))
            .then(response => response ? response.arrayBuffer() : null)
            .catch(() => null)
            .then(buffer => {
                if (buffer) {
                    entry.bytes = new Uint8Array(buffer);
                    entry.state = 1;
                    return;
                }
                try {
                    geShaderCompilerWorker(url).postMessage(message);
                } catch (error) {
                    geFailShaderCompile(entry, String(error));
                }
            });
        return id;
    },

    // The state of compile `id`. Stored: *count holds the package's byte count. Compiled: the number of stages.
    ge_PollWorkerCompile__deps: ['$geShaderCompiles'],
    ge_PollWorkerCompile: (id, count) => {
        const entry = geShaderCompiles.pending.get(id);
        if (!entry || entry.state === 0)
            return 0;
        HEAP32[count >> 2] = entry.state === 1 ? entry.bytes.length : entry.state === 2 ? entry.stages.length : 0;
        return entry.state;
    },

    ge_CopyStoredProgram__deps: ['$geShaderCompiles'],
    ge_CopyStoredProgram: (id, destination) => {
        HEAPU8.set(geShaderCompiles.pending.get(id).bytes, destination);
    },

    ge_CompiledStageWordCount__deps: ['$geShaderCompiles'],
    ge_CompiledStageWordCount: (id, stage) => geShaderCompiles.pending.get(id).stages[stage].words.length,

    ge_CopyCompiledStageWords__deps: ['$geShaderCompiles'],
    ge_CopyCompiledStageWords: (id, stage, destination) => {
        HEAPU32.set(geShaderCompiles.pending.get(id).stages[stage].words, destination >> 2);
    },

    // The two strings below are the caller's to free.
    ge_CompiledStageWgsl__deps: ['$geShaderCompiles', '$stringToNewUTF8'],
    ge_CompiledStageWgsl: (id, stage) => stringToNewUTF8(geShaderCompiles.pending.get(id).stages[stage].wgsl),

    ge_WorkerCompileError__deps: ['$geShaderCompiles', '$stringToNewUTF8'],
    ge_WorkerCompileError: id => stringToNewUTF8(String(geShaderCompiles.pending.get(id).error)),

    ge_DropWorkerCompile__deps: ['$geShaderCompiles'],
    ge_DropWorkerCompile: id => {
        geShaderCompiles.pending.delete(id);
    },

    // Keeps a finished program for a later visit. A page without Cache Storage keeps nothing.
    ge_StoreShaderProgram__deps: ['$UTF8ToString', '$geShaderProgramUrl', '$geShaderProgramStore'],
    ge_StoreShaderProgram: (key, bytes, size) => {
        const programUrl = geShaderProgramUrl(UTF8ToString(key));
        const body = HEAPU8.slice(bytes, bytes + size);
        geShaderProgramStore()
            .then(store => store.put(programUrl, new Response(body)))
            .catch(() => {});
    },
});
