// The web library's shader compiler Worker (WorkerShaderCompiles). A message holds one program:
// {id, requests}, one compiler.mjs request per stage. The reply is {id, stages: [{wgsl, words}]},
// in request order, or {id, error}. The compiler loads on the first message.
import {createBrowserShaderCompiler} from './compiler.mjs';

let compiler;

function compileProgram(compileStage, requests) {
    return requests.map(request => {
        const {wgsl, words} = compileStage(request);
        return {wgsl, words: Uint32Array.from(words)};
    });
}

self.onmessage = async ({data: {id, requests}}) => {
    try {
        compiler ??= createBrowserShaderCompiler(new URL('./', import.meta.url));
        const stages = compileProgram(await compiler, requests);
        self.postMessage({id, stages}, stages.map(stage => stage.words.buffer));
    } catch (error) {
        self.postMessage({id, error: String(error?.message ?? error)});
    }
};
