#include "Engine/Rendering/Web/WorkerShaderCompiles.h"

#include "Logger/Logger.h"
#include "Platform/BrowserFetch.h"
#include "Rendering/Common/Utils.h"
#include "Types/StringUtils.h"

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <ranges>
#include <utility>

// The browser side, in WorkerShaderCompiles.js.
extern "C"
{
// Looks the program up in Cache Storage and posts its stages to the Worker at `workerUrl` on a miss.
int32_t ge_StartWorkerCompile(const char* workerUrl, const char* key, const char* stages);
// A WorkerCompileState. Stored: *count holds the package's byte count. Compiled: the number of stages.
int32_t ge_PollWorkerCompile(int32_t id, int32_t* count);
void ge_CopyStoredProgram(int32_t id, uint8_t* destination);
int32_t ge_CompiledStageWordCount(int32_t id, int32_t stage);
void ge_CopyCompiledStageWords(int32_t id, int32_t stage, uint32_t* destination);
// The caller frees the returned strings.
char* ge_CompiledStageWgsl(int32_t id, int32_t stage);
char* ge_WorkerCompileError(int32_t id);
void ge_DropWorkerCompile(int32_t id);
void ge_StoreShaderProgram(const char* key, const uint8_t* bytes, size_t size);
}

namespace GameEngine::Engine::Renderer
{

namespace
{

std::atomic<WorkerShaderCompiles*> g_Installed{nullptr};

// What ge_PollWorkerCompile reports.
enum class WorkerCompileState : int32_t
{
    Running = 0,
    // Cache Storage held the program: its package bytes wait in JavaScript.
    Stored = 1,
    // The Worker compiled every stage: their SPIR-V and WGSL wait in JavaScript.
    Compiled = 2,
    Failed = 3,
};

// The string the browser side allocated, which this frees.
std::string TakeString(char* text)
{
    const std::unique_ptr<char, decltype(&std::free)> owned(text, &std::free);
    return owned ? std::string(owned.get()) : std::string();
}

// The stage requests of `program` as one JSON array, in stage order.
std::string StageRequestsJson(const Rendering::DeferredProgramCompile& program)
{
    return "[" + Join(program.Stages | std::views::transform(&Rendering::DeferredStageCompile::RequestJson), ",") + "]";
}

} // namespace

WorkerShaderCompiles::WorkerShaderCompiles(std::string compilerFolder)
    : m_CompilerFolder(std::move(compilerFolder))
{
}

WorkerShaderCompiles::~WorkerShaderCompiles()
{
    if (!m_Installed)
        return;
    Rendering::ShaderCompileService::SetDeferredCompiler(nullptr);
    g_Installed.store(nullptr, std::memory_order_release);
    for (const Compile& compile : m_Compiling)
        ge_DropWorkerCompile(compile.CompileId);
}

void WorkerShaderCompiles::Install()
{
    g_Installed.store(this, std::memory_order_release);
    Rendering::ShaderCompileService::SetDeferredCompiler(&WorkerShaderCompiles::Request);
    m_Installed = true;
}

Rendering::DeferredCompileStart WorkerShaderCompiles::Request(const Rendering::DeferredProgramCompile& program,
                                                              std::string& outError)
{
    WorkerShaderCompiles* compiles = g_Installed.load(std::memory_order_acquire);
    if (!compiles)
    {
        outError = "no shader compiler is installed";
        return Rendering::DeferredCompileStart::Failed;
    }
    std::lock_guard lock(compiles->m_Mutex);
    return compiles->RequestLocked(program, outError);
}

Rendering::DeferredCompileStart WorkerShaderCompiles::RequestLocked(const Rendering::DeferredProgramCompile& program,
                                                                    std::string& outError)
{
    if (const std::string* error = m_Failed.Find(program.Key))
    {
        outError = *error;
        return Rendering::DeferredCompileStart::Failed;
    }
    if (m_Pending.Insert(program.Key))
        m_Requested.push_back({program, 0});
    return Rendering::DeferredCompileStart::Pending;
}

void WorkerShaderCompiles::Advance()
{
    std::vector<Compile> requested;
    {
        std::lock_guard lock(m_Mutex);
        requested.swap(m_Requested);
    }
    if (!requested.empty())
    {
        const std::string workerUrl = Platform::Web::LocateBesideModule(m_CompilerFolder + "/worker.mjs");
        for (Compile& compile : requested)
        {
            compile.CompileId = ge_StartWorkerCompile(workerUrl.c_str(), compile.Program.Key.c_str(),
                                                   StageRequestsJson(compile.Program).c_str());
            m_Compiling.push_back(std::move(compile));
        }
    }

    for (size_t index = 0; index < m_Compiling.size();)
    {
        Compile& compile = m_Compiling[index];
        int32_t count = 0;
        const int32_t state = ge_PollWorkerCompile(compile.CompileId, &count);
        if (state == static_cast<int32_t>(WorkerCompileState::Running))
        {
            ++index;
            continue;
        }
        Finish(compile, state, count);
        ge_DropWorkerCompile(compile.CompileId);
        m_Compiling[index] = std::move(m_Compiling.back());
        m_Compiling.pop_back();
    }
}

void WorkerShaderCompiles::Finish(const Compile& compile, int32_t state, int32_t count)
{
    const Rendering::DeferredProgramCompile& program = compile.Program;
    if (state == static_cast<int32_t>(WorkerCompileState::Stored))
    {
        std::vector<uint8_t> bytes(static_cast<size_t>(count));
        ge_CopyStoredProgram(compile.CompileId, bytes.data());
        const bool written = Platform::Web::WriteFileBytes(program.ShaderPkgPath, bytes.data(), bytes.size());
        Settle(compile, written ? std::string() : "the stored program could not be written to the shader cache");
        return;
    }
    if (state != static_cast<int32_t>(WorkerCompileState::Compiled))
    {
        Settle(compile, TakeString(ge_WorkerCompileError(compile.CompileId)));
        return;
    }
    if (static_cast<size_t>(count) != program.Stages.size())
    {
        Settle(compile, "the shader compiler Worker returned another number of stages than it was given");
        return;
    }

    std::vector<Rendering::DeferredStageResult> stages(program.Stages.size());
    for (size_t stage = 0; stage < stages.size(); ++stage)
    {
        const int stageIndex = static_cast<int>(stage);
        stages[stage].Stage = program.Stages[stage].Stage;
        stages[stage].Words.resize(static_cast<size_t>(ge_CompiledStageWordCount(compile.CompileId, stageIndex)));
        ge_CopyCompiledStageWords(compile.CompileId, stageIndex, stages[stage].Words.data());
        stages[stage].Wgsl = TakeString(ge_CompiledStageWgsl(compile.CompileId, stageIndex));
    }
    std::string error;
    if (!Rendering::ShaderCompileService::FinishDeferredCompile(program, std::move(stages), error))
    {
        Settle(compile, error);
        return;
    }
    const std::vector<uint8_t> package = Rendering::Utils::ReadFile(program.ShaderPkgPath.string());
    if (!package.empty())
        ge_StoreShaderProgram(program.Key.c_str(), package.data(), package.size());
    Settle(compile, {});
}

void WorkerShaderCompiles::Settle(const Compile& compile, const std::string& error)
{
    if (!error.empty())
        Logger::Log::Error("The shader program '{}' ({}) failed to compile; nothing that uses it draws:\n{}",
                           compile.Program.DebugName, compile.Program.Key, error);
    {
        std::lock_guard lock(m_Mutex);
        m_Pending.Erase(compile.Program.Key);
        if (!error.empty())
            m_Failed.InsertOrAssign(compile.Program.Key, error);
    }
    Rendering::ShaderCompileService::OnCookedProgramFetchSettled();
}

} // namespace GameEngine::Engine::Renderer
