#pragma once

#include <filesystem>
#include <vector>

namespace GameEngine
{
namespace NativeScripting
{

// True when at least one watched native source lives under `sourceRoot` — the
// gate that lets a package-only project skip the empty user-module build. The
// build pipeline's Player template sources (Assets/Source/{main,PlayerApplication}.cpp,
// copied in by every packaged build and compiled into the Player EXE, never the
// user module) are not user code and do not open that gate.
bool HasWatchedNativeSource(const std::filesystem::path& sourceRoot);

/// Sorted watched sources for a module, excluding ignored paths and Player template sources.
std::vector<std::filesystem::path> CollectWatchedNativeSources(const std::filesystem::path& sourceRoot,
                                                              const std::filesystem::path& packageRoot);

// The folder that holds a project's native sources: <project>/Assets, the tree the AssetManager
// watches. The editor builds the project's module from it, and the loader looks in it for sources.
std::filesystem::path ProjectNativeSourceRoot(const std::filesystem::path& projectRoot);

} // namespace NativeScripting
} // namespace GameEngine
