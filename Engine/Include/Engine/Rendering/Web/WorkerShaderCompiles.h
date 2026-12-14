#pragma once

#include "Rendering/Materials/Shader/ShaderCompileService.h"
#include "Types/FlatMap.h"
#include "Types/FlatSet.h"

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{

/// Compiles the shader programs that a web page makes and no cook has, in a module Worker that
/// runs the browser shader compiler from `<compiler folder>/worker.mjs` beside the engine module.
/// The Worker and its compiler load on the first compile. A finished program is saved in the
/// shader cache, where the next probe of its key finds it, and in the browser's Cache Storage,
/// which serves it on a later visit without a compile.
class WorkerShaderCompiles
{
public:
    /// `compilerFolder`: the folder beside the engine module that serves the compiler.
    explicit WorkerShaderCompiles(std::string compilerFolder);
    ~WorkerShaderCompiles();
    WorkerShaderCompiles(const WorkerShaderCompiles&) = delete;
    WorkerShaderCompiles& operator=(const WorkerShaderCompiles&) = delete;

    /// Makes this object the compile service's deferred compiler. One object is installed at a time.
    void Install();

    /// Posts the requested compiles and settles the finished ones. Main thread only.
    void Advance();

private:
    struct Compile
    {
        Rendering::DeferredProgramCompile Program;
        int32_t CompileId = 0;
    };

    static Rendering::DeferredCompileStart Request(const Rendering::DeferredProgramCompile& program,
                                                   std::string& outError);
    Rendering::DeferredCompileStart RequestLocked(const Rendering::DeferredProgramCompile& program,
                                                  std::string& outError);
    // Saves the program of a compile that the browser finished in `state` (ge_PollWorkerCompile, with its
    // `count`), and settles the compile.
    void Finish(const Compile& compile, int32_t state, int32_t count);
    // Ends a compile: an empty `error` means its program is in the shader cache.
    void Settle(const Compile& compile, const std::string& error);

    std::mutex m_Mutex;
    // Requested since the last Advance, not posted yet.
    std::vector<Compile> m_Requested;
    // Requested or compiling: a second request for the key is already pending.
    FlatSet<std::string> m_Pending;
    // Keys whose compile failed, with the compiler's message: a request for one fails at once.
    FlatMap<std::string, std::string> m_Failed;
    // Main thread only.
    std::vector<Compile> m_Compiling;
    std::string m_CompilerFolder;
    bool m_Installed = false;
};

} // namespace GameEngine::Engine::Renderer
