#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

// Part of the EditorSDK surface (compiled into EditorSDK.dll) rather than a
// single importer package module: the implementation includes the scripting-host
// headers, whose types are layout-sensitive to NETHOST_AVAILABLE — a define
// the staged-SDK module build shape does not carry. This header is
// deliberately std-only so package modules consume the seam ABI-safely.

namespace GameEngine {

// Result of a hosted converter run.
struct ConverterRunResult {
    bool Spawned = false;   // false if the hosted entry could not be invoked
    int ExitCode = -1;      // converter exit code (valid when Spawned)
    std::string StderrTail; // bounded tail of converter stderr (diagnostics)
};

// Exit code the managed side returns when a run unwinds because the editor
// requested cancellation. Keep in sync with kExitCancelled in the managed
// converter's EditorHost.cs.
inline constexpr int kConverterCancelExitCode = 130;

// Run any C# converter assembly in-process on the engine-hosted CoreCLR:
// resolves `<managedTypeName>.<managedMethodName>` as an [UnmanagedCallersOnly]
// entry point with signature:
//   int32 Run(const char* argvUtf8, int32 argvByteLen, void* writeFn, void* user)
// and executes the conversion on the CALLING thread — run this on a worker
// thread and marshal UI updates back via UIElement::PostAction.
// Converter output streams back through a write callback: stdout is split
// into complete lines for onStdoutLine, stderr accumulates into the bounded
// StderrTail. cancelRequested is checked at every converter output line; once
// set the managed side unwinds and the call returns kConverterCancelExitCode.
// Spawned=false (with a reason in StderrTail) when the DLL is missing or the
// scripting runtime is unavailable.
ConverterRunResult RunHostedManagedConverter(
    const std::filesystem::path& converterDll,
    std::string_view managedTypeName,
    std::string_view managedMethodName,
    const std::vector<std::string>& args,
    const std::function<void(const std::string&)>& onStdoutLine,
    const std::atomic<bool>& cancelRequested);

// Convenience entry for the unity-import package's converter assembly.
ConverterRunResult RunConverterHosted(
    const std::filesystem::path& converterDll,
    const std::vector<std::string>& args,
    const std::function<void(const std::string&)>& onStdoutLine,
    const std::atomic<bool>& cancelRequested);

} // namespace GameEngine
