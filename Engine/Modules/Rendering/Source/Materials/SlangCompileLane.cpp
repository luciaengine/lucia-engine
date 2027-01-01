#include "SlangCompileLane.h"

#include "Shader/ShaderSourceCache.h"

#include "Logger/Logger.h"
#include "Platform/Environment.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>

#if defined(RENDERING_HAS_SLANG) && RENDERING_HAS_SLANG
#include <slang-com-ptr.h>
#include <slang.h>
#endif

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace GameEngine { namespace Rendering { namespace SlangLane {

namespace
{
namespace fs = std::filesystem;

constexpr uint32_t kSlangcTimeoutMs = 60000u;

std::string GetEnvString(const char* name)
{
#ifdef _WIN32
    char buf[1024];
    const DWORD n = ::GetEnvironmentVariableA(name, buf, sizeof(buf));
    if (n == 0 || n >= sizeof(buf))
        return {};
    return std::string(buf, n);
#else
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string();
#endif
}

std::string SlangcPathFromEnv()
{
    return GetEnvString("GE_SLANGC");
}

std::string Trim(const std::string& s)
{
    size_t b = 0;
    size_t e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n'))
        ++b;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n'))
        --e;
    return s.substr(b, e - b);
}

#ifdef _WIN32

void AppendQuotedArg(std::wstring& cmd, const std::wstring& arg)
{
    if (!cmd.empty())
        cmd += L' ';
    const bool needsQuotes =
        arg.empty() || arg.find_first_of(L" \t\"") != std::wstring::npos;
    if (!needsQuotes)
    {
        cmd += arg;
        return;
    }
    cmd += L'"';
    size_t backslashes = 0;
    for (const wchar_t c : arg)
    {
        if (c == L'\\')
        {
            ++backslashes;
            continue;
        }
        if (c == L'"')
        {
            cmd.append(backslashes * 2 + 1, L'\\');
            backslashes = 0;
            cmd += L'"';
            continue;
        }
        cmd.append(backslashes, L'\\');
        backslashes = 0;
        cmd += c;
    }
    cmd.append(backslashes * 2, L'\\');
    cmd += L'"';
}

std::wstring Widen(const std::string& s)
{
    if (s.empty())
        return {};
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

bool RunToolCaptured(const std::string& exePath, const std::vector<std::string>& args,
                     int& outExitCode, std::string& outOutput, std::string* outError)
{
    std::wstring cmd;
    AppendQuotedArg(cmd, Widen(exePath));
    for (const auto& a : args)
        AppendQuotedArg(cmd, Widen(a));

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE readPipe = nullptr;
    HANDLE writePipe = nullptr;
    if (!::CreatePipe(&readPipe, &writePipe, &sa, 0))
    {
        if (outError)
            *outError = "SlangLane: CreatePipe failed (err=" + std::to_string(::GetLastError()) + ")";
        return false;
    }
    ::SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = writePipe;
    si.hStdError = writePipe;
    si.hStdInput = INVALID_HANDLE_VALUE;
    PROCESS_INFORMATION pi{};

    const BOOL created = ::CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                                          CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    ::CloseHandle(writePipe);
    if (!created)
    {
        ::CloseHandle(readPipe);
        if (outError)
            *outError = "SlangLane: CreateProcess failed for '" + exePath +
                        "' (err=" + std::to_string(::GetLastError()) + ")";
        return false;
    }

    outOutput.clear();
    char buf[4096];
    DWORD n = 0;
    while (::ReadFile(readPipe, buf, sizeof(buf), &n, nullptr) && n > 0)
        outOutput.append(buf, buf + n);
    ::CloseHandle(readPipe);

    const DWORD wait = ::WaitForSingleObject(pi.hProcess, kSlangcTimeoutMs);
    bool ok = true;
    if (wait != WAIT_OBJECT_0)
    {
        ::TerminateProcess(pi.hProcess, 1u);
        if (outError)
            *outError = "SlangLane: '" + exePath + "' timed out after " +
                        std::to_string(kSlangcTimeoutMs) + "ms";
        ok = false;
    }
    else
    {
        DWORD code = 1;
        ::GetExitCodeProcess(pi.hProcess, &code);
        outExitCode = static_cast<int>(code);
    }
    ::CloseHandle(pi.hProcess);
    ::CloseHandle(pi.hThread);
    return ok;
}

#else // !_WIN32

bool RunToolCaptured(const std::string& exePath, const std::vector<std::string>& args,
                     int& outExitCode, std::string& outOutput, std::string* outError)
{
    int pipeFds[2] = {-1, -1};
    if (::pipe(pipeFds) != 0)
    {
        if (outError)
            *outError = "SlangLane: pipe() failed (errno=" + std::to_string(errno) + ")";
        return false;
    }

    const pid_t pid = ::fork();
    if (pid < 0)
    {
        const int err = errno;
        ::close(pipeFds[0]);
        ::close(pipeFds[1]);
        if (outError)
            *outError = "SlangLane: fork() failed (errno=" + std::to_string(err) + ")";
        return false;
    }

    if (pid == 0)
    {
        ::close(pipeFds[0]);
        ::dup2(pipeFds[1], STDOUT_FILENO);
        ::dup2(pipeFds[1], STDERR_FILENO);
        ::close(pipeFds[1]);

        std::vector<char*> argv;
        argv.reserve(args.size() + 2);
        argv.push_back(const_cast<char*>(exePath.c_str()));
        for (const auto& a : args)
            argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);

        ::execvp(exePath.c_str(), argv.data());
        _exit(127);
    }

    ::close(pipeFds[1]);
    const int flags = ::fcntl(pipeFds[0], F_GETFL, 0);
    if (flags >= 0)
        ::fcntl(pipeFds[0], F_SETFL, flags | O_NONBLOCK);

    outOutput.clear();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(kSlangcTimeoutMs);
    bool timedOut = false;
    char buf[4096];
    for (;;)
    {
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline)
        {
            timedOut = true;
            break;
        }
        const int remainingMs = static_cast<int>(
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count());
        struct pollfd pfd{};
        pfd.fd = pipeFds[0];
        pfd.events = POLLIN;
        const int pr = ::poll(&pfd, 1, remainingMs > 0 ? remainingMs : 1);
        if (pr < 0)
        {
            if (errno == EINTR)
                continue;
            break;
        }
        if (pr == 0)
            continue;
        bool eof = false;
        for (;;)
        {
            const ssize_t n = ::read(pipeFds[0], buf, sizeof(buf));
            if (n > 0)
            {
                outOutput.append(buf, static_cast<size_t>(n));
            }
            else if (n == 0)
            {
                eof = true;
                break;
            }
            else if (errno == EAGAIN || errno == EWOULDBLOCK)
            {
                break;
            }
            else if (errno == EINTR)
            {
                continue;
            }
            else
            {
                eof = true;
                break;
            }
        }
        if (eof)
            break;
    }
    ::close(pipeFds[0]);

    int status = 0;
    if (timedOut)
    {
        ::kill(pid, SIGKILL);
        ::waitpid(pid, &status, 0);
        if (outError)
            *outError = "SlangLane: '" + exePath + "' timed out after " +
                        std::to_string(kSlangcTimeoutMs) + "ms";
        return false;
    }

    while (::waitpid(pid, &status, 0) < 0)
    {
        if (errno != EINTR)
        {
            if (outError)
                *outError = "SlangLane: waitpid() failed (errno=" + std::to_string(errno) + ")";
            return false;
        }
    }
    outExitCode = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
    return true;
}

#endif // _WIN32

bool ProbeVersion(const std::string& slangcPath, std::string& outVersion, std::string* outError)
{
    static std::mutex s_Mutex;
    static std::string s_CachedPath;
    static std::string s_CachedVersion;
    std::lock_guard<std::mutex> lock(s_Mutex);
    if (slangcPath == s_CachedPath && !s_CachedVersion.empty())
    {
        outVersion = s_CachedVersion;
        return true;
    }

    int exitCode = 1;
    std::string output;
    if (!RunToolCaptured(slangcPath, {"-v"}, exitCode, output, outError))
        return false;
    const std::string version = Trim(output);
    if (exitCode != 0 || version.empty())
    {
        if (outError)
            *outError = "SlangLane: '" + slangcPath + " -v' failed (exit " +
                        std::to_string(exitCode) + "): " + version;
        return false;
    }
    s_CachedPath = slangcPath;
    s_CachedVersion = version;
    outVersion = version;
    return true;
}

std::vector<std::string> ParseDepfile(const std::string& text)
{
    std::vector<std::string> deps;
    std::string token;
    bool pastTarget = false;
    for (size_t i = 0; i < text.size(); ++i)
    {
        const char c = text[i];
        if (c == '\\' && i + 1 < text.size())
        {
            const char next = text[i + 1];
            if (next == '\\' || next == ':' || next == ' ')
            {
                token += next;
                ++i;
                continue;
            }
            if (next == '\n' || (next == '\r' && i + 2 < text.size() && text[i + 2] == '\n'))
            {
                i += (next == '\r') ? 2 : 1;
                if (!token.empty() && pastTarget)
                    deps.push_back(token);
                token.clear();
                continue;
            }
            token += c;
            continue;
        }
        if (c == ':' && !pastTarget)
        {
            pastTarget = true;
            token.clear();
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
        {
            if (!token.empty() && pastTarget)
                deps.push_back(token);
            token.clear();
            continue;
        }
        token += c;
    }
    if (!token.empty() && pastTarget)
        deps.push_back(token);
    return deps;
}

bool MapStageNameCli(const std::string& stageKey, std::string& outSlangStage)
{
    if (stageKey == "vs") { outSlangStage = "vertex"; return true; }
    if (stageKey == "fs") { outSlangStage = "fragment"; return true; }
    if (stageKey == "cs") { outSlangStage = "compute"; return true; }
    if (stageKey == "gs") { outSlangStage = "geometry"; return true; }
    if (stageKey == "ms") { outSlangStage = "mesh"; return true; }
    if (stageKey == "ts" || stageKey == "as") { outSlangStage = "amplification"; return true; }
    if (stageKey == "tcs" || stageKey == "hs") { outSlangStage = "hull"; return true; }
    if (stageKey == "tes" || stageKey == "ds") { outSlangStage = "domain"; return true; }
    if (stageKey == "rgen") { outSlangStage = "raygeneration"; return true; }
    if (stageKey == "rmiss") { outSlangStage = "miss"; return true; }
    if (stageKey == "rchit") { outSlangStage = "closesthit"; return true; }
    if (stageKey == "rahit") { outSlangStage = "anyhit"; return true; }
    if (stageKey == "rint") { outSlangStage = "intersection"; return true; }
    if (stageKey == "rcall") { outSlangStage = "callable"; return true; }
    return false;
}

#if defined(RENDERING_HAS_SLANG) && RENDERING_HAS_SLANG

bool MapStageEmbedded(const std::string& stageKey, SlangStage& outStage)
{
    if (stageKey == "vs") { outStage = SLANG_STAGE_VERTEX; return true; }
    if (stageKey == "fs") { outStage = SLANG_STAGE_FRAGMENT; return true; }
    if (stageKey == "cs") { outStage = SLANG_STAGE_COMPUTE; return true; }
    if (stageKey == "gs") { outStage = SLANG_STAGE_GEOMETRY; return true; }
    if (stageKey == "ms") { outStage = SLANG_STAGE_MESH; return true; }
    if (stageKey == "ts" || stageKey == "as") { outStage = SLANG_STAGE_AMPLIFICATION; return true; }
    if (stageKey == "tcs" || stageKey == "hs") { outStage = SLANG_STAGE_HULL; return true; }
    if (stageKey == "tes" || stageKey == "ds") { outStage = SLANG_STAGE_DOMAIN; return true; }
    if (stageKey == "rgen") { outStage = SLANG_STAGE_RAY_GENERATION; return true; }
    if (stageKey == "rmiss") { outStage = SLANG_STAGE_MISS; return true; }
    if (stageKey == "rchit") { outStage = SLANG_STAGE_CLOSEST_HIT; return true; }
    if (stageKey == "rahit") { outStage = SLANG_STAGE_ANY_HIT; return true; }
    if (stageKey == "rint") { outStage = SLANG_STAGE_INTERSECTION; return true; }
    if (stageKey == "rcall") { outStage = SLANG_STAGE_CALLABLE; return true; }
    return false;
}

// Slang documents a single IGlobalSession and its child sessions as non-thread-safe.
// Serialize access through this mutex so concurrent compiles share one stdlib load safely.
std::mutex g_EmbeddedMutex;
Slang::ComPtr<slang::IGlobalSession> g_GlobalSession;

slang::IGlobalSession* GetOrCreateGlobalSessionLocked(std::string* outError)
{
    if (g_GlobalSession)
        return g_GlobalSession.get();

    SlangGlobalSessionDesc desc{};
    desc.enableGLSL = true;
    const SlangResult res = slang::createGlobalSession(&desc, g_GlobalSession.writeRef());
    if (SLANG_FAILED(res) || !g_GlobalSession)
    {
        g_GlobalSession = nullptr;
        if (outError)
            *outError = "SlangLane: slang::createGlobalSession failed (hr=" +
                        std::to_string(res) + ")";
        return nullptr;
    }
    return g_GlobalSession.get();
}

std::string BlobToString(slang::IBlob* blob)
{
    if (!blob || !blob->getBufferPointer() || blob->getBufferSize() == 0)
        return {};
    return std::string(static_cast<const char*>(blob->getBufferPointer()), blob->getBufferSize());
}

void AppendDiag(std::string& dst, slang::IBlob* blob)
{
    const std::string text = Trim(BlobToString(blob));
    if (text.empty())
        return;
    if (!dst.empty())
        dst += '\n';
    dst += text;
}

bool CompileStageEmbedded(const StageInput& in,
                          std::vector<uint32_t>& outWords,
                          std::string& outDiagnostics,
                          std::vector<std::string>& outModuleDeps)
{
    SlangStage slangStage = SLANG_STAGE_NONE;
    if (!MapStageEmbedded(in.stageKey, slangStage))
    {
        outDiagnostics = "SlangLane: unsupported stage key '" + in.stageKey + "'";
        return false;
    }

    const std::string entryName = in.entryPoint.empty() ? std::string("main") : in.entryPoint;

    // Resolve the source text before holding the Slang mutex.
    std::string sourceText;
    const std::string sourcePathStr = in.sourcePath.string();
    if (!in.inlineSource.empty())
    {
        sourceText = in.inlineSource;
    }
    else
    {
        const ShaderSourceCache::EntryPtr entry =
            ShaderSourceCache::Get().Read(in.sourcePath, ShaderSourceCache::NormalizedKey(in.sourcePath));
        if (!entry)
        {
            outDiagnostics = "SlangLane: failed to read source file '" + sourcePathStr + "'";
            return false;
        }
        sourceText = entry->Bytes;
    }

    std::vector<std::string> searchPathStrings;
    searchPathStrings.reserve(in.includeDirs.size());
    std::vector<const char*> searchPathPtrs;
    searchPathPtrs.reserve(in.includeDirs.size());
    for (const auto& d : in.includeDirs)
    {
        if (d.empty())
            continue;
        searchPathStrings.push_back(d.string());
        searchPathPtrs.push_back(searchPathStrings.back().c_str());
    }

    std::vector<std::pair<std::string, std::string>> macroStorage;
    macroStorage.reserve(in.defines.size());
    std::vector<slang::PreprocessorMacroDesc> macros;
    macros.reserve(in.defines.size());
    for (const auto& def : in.defines)
    {
        if (def.empty())
            continue;
        const size_t eq = def.find('=');
        if (eq == std::string::npos)
            macroStorage.emplace_back(def, "1");
        else
            macroStorage.emplace_back(def.substr(0, eq), def.substr(eq + 1));
        macros.push_back({macroStorage.back().first.c_str(), macroStorage.back().second.c_str()});
    }

    std::lock_guard<std::mutex> lock(g_EmbeddedMutex);
    slang::IGlobalSession* globalSession = GetOrCreateGlobalSessionLocked(&outDiagnostics);
    if (!globalSession)
        return false;

    const char* profileName = in.targetSpirv16 ? "spirv_1_6" : "spirv_1_5";
    slang::TargetDesc targetDesc{};
    targetDesc.format = SLANG_SPIRV;
    targetDesc.profile = globalSession->findProfile(profileName);

    std::vector<slang::CompilerOptionEntry> options;
    auto pushBool = [&options](slang::CompilerOptionName name, bool val) {
        slang::CompilerOptionEntry entry{};
        entry.name = name;
        entry.value.kind = slang::CompilerOptionValueKind::Int;
        entry.value.intValue0 = val ? 1 : 0;
        options.push_back(entry);
    };
    auto pushInt = [&options](slang::CompilerOptionName name, int32_t val) {
        slang::CompilerOptionEntry entry{};
        entry.name = name;
        entry.value.kind = slang::CompilerOptionValueKind::Int;
        entry.value.intValue0 = val;
        options.push_back(entry);
    };

    pushBool(slang::CompilerOptionName::EmitSpirvDirectly, true);
    pushBool(slang::CompilerOptionName::MatrixLayoutColumn, true);
    pushBool(slang::CompilerOptionName::PreserveParameters, true);
    pushInt(slang::CompilerOptionName::Optimization,
            in.optimize ? SLANG_OPTIMIZATION_LEVEL_DEFAULT : SLANG_OPTIMIZATION_LEVEL_NONE);

    slang::SessionDesc sessionDesc{};
    sessionDesc.targets = &targetDesc;
    sessionDesc.targetCount = 1;
    sessionDesc.defaultMatrixLayoutMode = SLANG_MATRIX_LAYOUT_COLUMN_MAJOR;
    sessionDesc.searchPaths = searchPathPtrs.empty() ? nullptr : searchPathPtrs.data();
    sessionDesc.searchPathCount = static_cast<SlangInt>(searchPathPtrs.size());
    sessionDesc.preprocessorMacros = macros.empty() ? nullptr : macros.data();
    sessionDesc.preprocessorMacroCount = static_cast<SlangInt>(macros.size());
    sessionDesc.compilerOptionEntries = options.data();
    sessionDesc.compilerOptionEntryCount = static_cast<uint32_t>(options.size());

    Slang::ComPtr<slang::ISession> session;
    if (SLANG_FAILED(globalSession->createSession(sessionDesc, session.writeRef())) || !session)
    {
        outDiagnostics = "SlangLane: IGlobalSession::createSession failed";
        return false;
    }

    const std::string moduleStem = in.sourcePath.stem().string();
    const std::string moduleName = moduleStem.empty() ? std::string("ge_slang_module") : moduleStem;

    Slang::ComPtr<slang::IBlob> diagnostics;
    slang::IModule* module = session->loadModuleFromSourceString(
        moduleName.c_str(), sourcePathStr.c_str(), sourceText.c_str(), diagnostics.writeRef());
    AppendDiag(outDiagnostics, diagnostics.get());
    if (!module)
    {
        if (outDiagnostics.empty())
            outDiagnostics = "SlangLane: failed to load module '" + moduleName + "'";
        return false;
    }

    Slang::ComPtr<slang::IEntryPoint> entryPoint;
    diagnostics = nullptr;
    if (SLANG_FAILED(module->findAndCheckEntryPoint(
            entryName.c_str(), slangStage, entryPoint.writeRef(), diagnostics.writeRef())) ||
        !entryPoint)
    {
        AppendDiag(outDiagnostics, diagnostics.get());
        if (outDiagnostics.empty())
            outDiagnostics = "SlangLane: entry point '" + entryName + "' not found for stage '" +
                             in.stageKey + "'";
        return false;
    }

    slang::IComponentType* components[] = {module, entryPoint.get()};
    Slang::ComPtr<slang::IComponentType> composite;
    diagnostics = nullptr;
    if (SLANG_FAILED(session->createCompositeComponentType(
            components, 2, composite.writeRef(), diagnostics.writeRef())) ||
        !composite)
    {
        AppendDiag(outDiagnostics, diagnostics.get());
        return false;
    }

    Slang::ComPtr<slang::IComponentType> linkedProgram;
    diagnostics = nullptr;
    if (SLANG_FAILED(composite->link(linkedProgram.writeRef(), diagnostics.writeRef())) ||
        !linkedProgram)
    {
        AppendDiag(outDiagnostics, diagnostics.get());
        return false;
    }

    Slang::ComPtr<slang::IBlob> spirvBlob;
    diagnostics = nullptr;
    if (SLANG_FAILED(linkedProgram->getEntryPointCode(
            0, 0, spirvBlob.writeRef(), diagnostics.writeRef())) ||
        !spirvBlob)
    {
        AppendDiag(outDiagnostics, diagnostics.get());
        return false;
    }
    AppendDiag(outDiagnostics, diagnostics.get());

    const size_t byteSize = spirvBlob->getBufferSize();
    if (byteSize == 0 || (byteSize % 4) != 0)
    {
        outDiagnostics = "SlangLane: emitted SPIR-V has invalid size " + std::to_string(byteSize);
        return false;
    }
    outWords.resize(byteSize / 4u);
    std::memcpy(outWords.data(), spirvBlob->getBufferPointer(), byteSize);

    // Record imported module dependencies for include-hash revalidation and hot-reload.
    const std::string rootKey = ShaderSourceCache::NormalizedKey(in.sourcePath);
    const SlangInt32 depCount = module->getDependencyFileCount();
    for (SlangInt32 i = 0; i < depCount; ++i)
    {
        const char* depPath = module->getDependencyFilePath(i);
        if (!depPath || !depPath[0])
            continue;
        const std::string canonical = ShaderSourceCache::NormalizedKey(fs::path(depPath));
        if (canonical.empty() || canonical == rootKey)
            continue;
        outModuleDeps.push_back(canonical);
    }

    return true;
}

#endif // RENDERING_HAS_SLANG

bool CompileStageCli(const StageInput& in,
                     std::vector<uint32_t>& outWords,
                     std::string& outDiagnostics,
                     std::vector<std::string>& outModuleDeps)
{
    std::string slangStage;
    if (!MapStageNameCli(in.stageKey, slangStage))
    {
        outDiagnostics = "SlangLane: unsupported stage key '" + in.stageKey + "'";
        return false;
    }

    const std::string entryName = in.entryPoint.empty() ? std::string("main") : in.entryPoint;
    std::error_code ec;
    fs::create_directories(in.scratchDir, ec);

    static std::atomic<uint64_t> s_Counter{0};
    std::ostringstream base;
#ifdef _WIN32
    base << "slang_" << ::GetCurrentProcessId() << "_" << s_Counter.fetch_add(1);
#else
    base << "slang_" << ::getpid() << "_" << s_Counter.fetch_add(1);
#endif
    const fs::path spvPath = in.scratchDir / (base.str() + ".spv");
    const fs::path depPath = in.scratchDir / (base.str() + ".d");
    fs::path srcArg = in.sourcePath;
    fs::path inlineTemp;
    if (!in.inlineSource.empty())
    {
        inlineTemp = in.scratchDir / (base.str() + ".slang");
        std::ofstream f(inlineTemp, std::ios::binary);
        f.write(in.inlineSource.data(),
                static_cast<std::streamsize>(in.inlineSource.size()));
        if (!f.good())
        {
            outDiagnostics = "SlangLane: failed writing inline source to " + inlineTemp.string();
            return false;
        }
        f.close();
        srcArg = inlineTemp;
    }

    std::vector<std::string> args;
    args.push_back(srcArg.string());
    args.push_back("-target");
    args.push_back("spirv");
    args.push_back("-profile");
    args.push_back(in.targetSpirv16 ? "spirv_1_6" : "spirv_1_5");
    args.push_back("-matrix-layout-column-major");
    args.push_back(in.optimize ? "-O2" : "-O0");
    args.push_back("-preserve-params");
    args.push_back("-entry");
    args.push_back(entryName);
    args.push_back("-stage");
    args.push_back(slangStage);
    args.push_back("-o");
    args.push_back(spvPath.string());
    args.push_back("-depfile");
    args.push_back(depPath.string());
    for (const auto& d : in.includeDirs)
    {
        args.push_back("-I");
        args.push_back(d.string());
    }
    for (const auto& d : in.defines)
    {
        if (!d.empty())
            args.push_back("-D" + d);
    }

    auto cleanup = [&]() {
        std::error_code rmEc;
        fs::remove(spvPath, rmEc);
        fs::remove(depPath, rmEc);
        if (!inlineTemp.empty())
            fs::remove(inlineTemp, rmEc);
    };

    int exitCode = 1;
    std::string output;
    std::string runErr;
    if (!RunToolCaptured(SlangcPathFromEnv(), args, exitCode, output, &runErr))
    {
        outDiagnostics = runErr;
        cleanup();
        return false;
    }
    if (exitCode != 0)
    {
        outDiagnostics = "slangc exited with code " + std::to_string(exitCode) + ":\n" + output;
        cleanup();
        return false;
    }

    {
        std::ifstream f(spvPath, std::ios::binary | std::ios::ate);
        if (!f.is_open())
        {
            outDiagnostics = "SlangLane: slangc succeeded but no output at " + spvPath.string();
            cleanup();
            return false;
        }
        const std::streamsize size = f.tellg();
        if (size <= 0 || (size % 4) != 0)
        {
            outDiagnostics = "SlangLane: emitted SPIR-V has invalid size " +
                             std::to_string(size) + " at " + spvPath.string();
            cleanup();
            return false;
        }
        outWords.resize(static_cast<size_t>(size) / 4u);
        f.seekg(0);
        f.read(reinterpret_cast<char*>(outWords.data()), size);
        if (!f.good())
        {
            outDiagnostics = "SlangLane: failed reading emitted SPIR-V at " + spvPath.string();
            outWords.clear();
            cleanup();
            return false;
        }
    }

    {
        std::ifstream f(depPath, std::ios::binary);
        if (f.is_open())
        {
            std::string text((std::istreambuf_iterator<char>(f)),
                             std::istreambuf_iterator<char>());
            const std::string rootA = ShaderSourceCache::NormalizedKey(srcArg);
            const std::string rootB = ShaderSourceCache::NormalizedKey(in.sourcePath);
            for (const auto& dep : ParseDepfile(text))
            {
                const std::string canonical = ShaderSourceCache::NormalizedKey(fs::path(dep));
                if (canonical == rootA || canonical == rootB)
                    continue;
                outModuleDeps.push_back(canonical);
            }
        }
        else
        {
            Logger::Log::Warning(
                "SlangLane: depfile missing at {} — imported-module edits will "
                "not invalidate this cache entry", depPath.string());
        }
    }

    cleanup();
    return true;
}

} // namespace

bool HasEmbeddedCompiler()
{
#if defined(RENDERING_HAS_SLANG) && RENDERING_HAS_SLANG
    return true;
#else
    return false;
#endif
}

bool Enabled()
{
    return Platform::EnvironmentSwitchEnabled("GE_SHADER_SLANG_LANE", HasEmbeddedCompiler());
}

bool EnsureAvailable(std::string* outError)
{
    if (!Enabled())
    {
        if (outError)
            *outError = "Slang compilation is disabled (GE_SHADER_SLANG_LANE=0). "
                        "Unset GE_SHADER_SLANG_LANE or set it to 1 to compile .slang shaders.";
        return false;
    }

    const std::string slangc = SlangcPathFromEnv();
    if (!slangc.empty())
    {
        std::error_code ec;
        if (!fs::exists(fs::path(slangc), ec))
        {
            if (outError)
                *outError = "SlangLane: GE_SLANGC does not exist: " + slangc;
            return false;
        }
        std::string version;
        return ProbeVersion(slangc, version, outError);
    }

#if defined(RENDERING_HAS_SLANG) && RENDERING_HAS_SLANG
    std::lock_guard<std::mutex> lock(g_EmbeddedMutex);
    return GetOrCreateGlobalSessionLocked(outError) != nullptr;
#else
    if (outError)
        *outError = "SlangLane: embedded libslang is not built in and GE_SLANGC is not set.";
    return false;
#endif
}

std::string KeyDiscriminator()
{
    const std::string slangc = SlangcPathFromEnv();
    if (!slangc.empty())
    {
        std::string version;
        std::string err;
        if (!ProbeVersion(slangc, version, &err))
            return "slang:unavailable";
        return "slang-cli:" + version;
    }

#if defined(RENDERING_HAS_SLANG) && RENDERING_HAS_SLANG
    std::lock_guard<std::mutex> lock(g_EmbeddedMutex);
    std::string err;
    slang::IGlobalSession* globalSession = GetOrCreateGlobalSessionLocked(&err);
    if (!globalSession)
        return "slang:unavailable";
    const char* tag = globalSession->getBuildTagString();
    return std::string("slang-embedded:") + (tag && tag[0] ? tag : "unknown");
#else
    return "slang:unavailable";
#endif
}

bool CompileStage(const StageInput& in,
                  std::vector<uint32_t>& outWords,
                  std::string& outDiagnostics,
                  std::vector<std::string>& outModuleDeps)
{
    outWords.clear();
    outModuleDeps.clear();

    std::string laneErr;
    if (!EnsureAvailable(&laneErr))
    {
        outDiagnostics = laneErr;
        return false;
    }

    if (!SlangcPathFromEnv().empty())
        return CompileStageCli(in, outWords, outDiagnostics, outModuleDeps);

#if defined(RENDERING_HAS_SLANG) && RENDERING_HAS_SLANG
    return CompileStageEmbedded(in, outWords, outDiagnostics, outModuleDeps);
#else
    outDiagnostics = "SlangLane: embedded libslang is not built in and GE_SLANGC is not set.";
    return false;
#endif
}

}}} // namespace GameEngine::Rendering::SlangLane
