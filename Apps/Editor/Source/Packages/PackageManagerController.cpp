#include "Packages/PackageManagerController.h"

#include "Packages/OpenPencilPackageOptions.h"
#include "Editor/Settings/SettingsStore.h"
#include "Editor/Registries/EditorMenuRegistry.h"

#include "Assets/Packages/PackageGitSource.h"
#include "Assets/Packages/PackageManagementActions.h"
#include "Assets/Packages/PackageMounts.h"
#include "Assets/Packages/PackageNativeCache.h"
#include "Assets/Packages/ProjectPackagesManifest.h"
#include "Core/ApplicationPaths.h"
#include "Core/Engine.h"
#include "Engine/Build/CancellableShellProcess.h"
#include "Types/StringUtils.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Logger/Logger.h"
#include "Panels/PackageManagerPanel.h"
#include "Platform/Shell.h"
#include "Scripting/ScriptManager.h"
#include "Types/PathUtils.h"

#include <algorithm>
#include <atomic>
#include <format>
#include <set>
#include <string_view>
#include <system_error>
#include <utility>

namespace GameEngine
{
namespace Editor
{
namespace
{

std::string ResolvePackagePreviewPath(const std::filesystem::path& packageRoot,
                                      const std::string& relativePath)
{
    if (relativePath.empty())
        return {};
    std::error_code error;
    const auto root = std::filesystem::canonical(packageRoot, error);
    if (error)
        return {};
    const auto path = std::filesystem::canonical(root / PathFromUtf8(relativePath), error);
    if (error || RelativePathUnderRoot(path, root).empty() ||
        !std::filesystem::is_regular_file(path, error) || error)
        return {};
    const std::string extension = LowerCaseExtension(path);
    if (extension != ".png" && extension != ".jpg" && extension != ".jpeg" && extension != ".svg")
        return {};
    return PathToUtf8(path);
}

void FinishThreeExampleImport(const std::filesystem::path& root, const ShellProcessResult& result,
                              const PackageManagerActions::ImportCompleted& completed)
{
    const auto output = TrimWhitespace(result.output);
    if (result.exitCode != 0)
    {
        completed({}, output.empty() ? "Could not start the Three.js importer." : output);
        return;
    }
    PackageAddResult added;
    std::string error;
    if (!AddLocalPackageToProject(root, output, added, error))
        error += " The generated package is in Packages/" + output + ". Use Browse to add it.";
    completed(added.Name, error);
}

void StartThreeExampleImport(const std::filesystem::path& root, const std::string& input,
                             PackageImportMode mode, PackageManagerActions::ImportCompleted completed)
{
    const auto python = FindPythonExecutable();
    if (python.Executable.empty())
    {
        completed({}, python.Error);
        return;
    }
    ProjectPackagesManifest manifest;
    std::string error;
    if (!TryLoadProjectPackagesManifest(root / "Packages/manifest.json", manifest, error))
    {
        completed({}, error);
        return;
    }
    const auto script = ApplicationPaths::GetInstallAssetsRoot() / "Tools/ThreeJs/import_example.py";
    std::vector<std::string> arguments{"-I", PathToUtf8(script), PathToUtf8(root),
                                      mode == PackageImportMode::NativeLucia ? "native" : "source", input};
    for (const auto& dependency : manifest.Dependencies)
        arguments.push_back(dependency.first);
    EngineCore::GetInstance().GetJobSystem().EnqueueWork(
        [root, executable = PathToUtf8(python.Executable), arguments = std::move(arguments), completed] {
            auto result = RunProcessCaptured(executable, arguments);
            EngineCore::GetInstance().PostMainThreadTask([root, result = std::move(result), completed] {
                FinishThreeExampleImport(root, result, completed);
            });
        });
}

void RegisterPackageFeatureMenus(const ResolvedPackage& package,
                                 const std::function<void(const std::filesystem::path&)>& place,
                                 std::vector<ScopedSubscription>& menus)
{
    if (!place || package.AssetsDir.empty())
        return;
    std::error_code error;
    const auto folder = package.AssetsDir / "Package Features";
    for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
    {
        const auto file = it->path();
        if (LowerCaseExtension(file) != ".prefab" || !it->is_regular_file(error))
            continue;
        EditorMenuItemDescriptor menu;
        menu.Path = std::format("Scene/Add Package Feature/{}/{}", package.Manifest.Name, PathToUtf8(file.stem()));
        menu.Action = [place, file] { place(file); };
        menus.push_back(EditorMenuRegistry::Get().RegisterMenuItem(std::move(menu)));
    }
}

} // namespace

void PackageManagerController::Initialize(Dependencies deps)
{
    m_Deps = std::move(deps);
}

void PackageManagerController::NotifyPanelsRefresh(const std::string& statusMessage, bool isError)
{
    if (!m_Deps.GetPackageManagerPanels)
        return;
    for (PackageManagerPanel* panel : m_Deps.GetPackageManagerPanels())
    {
        if (!panel)
            continue;
        if (!statusMessage.empty())
            panel->SetActionStatusAndRefresh(statusMessage, isError);
        else
            panel->RefreshList();
    }
}

void PackageManagerController::StartUpstreamChecks(const std::string& packageName)
{
    if (m_ManifestFile.empty() || m_UpstreamChecksInFlight > 0)
        return;

    const std::filesystem::path projectRoot = m_ManifestFile.parent_path().parent_path();
    struct CheckTarget
    {
        std::string Name;
        bool IsGit;
        std::vector<PackageUpstreamSource> Upstreams;
    };

    std::vector<CheckTarget> targets;
    auto maybeAdd = [&targets, &packageName](const ResolvedPackage& pkg) {
        if (!packageName.empty() && packageName != pkg.Manifest.Name)
            return;
        const bool isGit = pkg.SourceKind == PackageSourceKind::Git;
        if (isGit || !pkg.Manifest.Upstreams.empty())
            targets.push_back({pkg.Manifest.Name, isGit, pkg.Manifest.Upstreams});
    };

    for (const ResolvedPackage& pkg : m_Resolution.MountOrder)
        maybeAdd(pkg);
    for (const ResolvedPackage& pkg : m_Resolution.Disabled)
        maybeAdd(pkg);

    if (targets.empty())
    {
        NotifyPanelsRefresh("No packages declare an upstream repository to check.");
        return;
    }

    if (packageName.empty())
        m_UpstreamResults.Clear();
    for (const CheckTarget& target : targets)
    {
        auto& entry = m_UpstreamResults.GetOrInsert(target.Name);
        entry = {};
        entry.State = PackageUpstreamState::Checking;
    }

    m_UpstreamChecksInFlight += static_cast<int>(targets.size());
    NotifyPanelsRefresh("Checking upstream repositories...");

    m_CheckRequest = std::make_shared<CheckRequest>();
    std::weak_ptr<CheckRequest> request = m_CheckRequest;
    const bool single = !packageName.empty();
    auto sharedTargets = std::make_shared<std::vector<CheckTarget>>(std::move(targets));
    auto nextIndex = std::make_shared<std::atomic<size_t>>(0);
    const size_t workerCount = std::min<size_t>(sharedTargets->size(), 4);

    for (size_t w = 0; w < workerCount; ++w)
    {
        EngineCore::GetInstance().GetJobSystem().EnqueueWork(
            [this, request, single, sharedTargets, nextIndex, projectRoot] {
                while (!request.expired())
                {
                    const size_t index = nextIndex->fetch_add(1, std::memory_order_relaxed);
                    if (index >= sharedTargets->size())
                        break;
                    const CheckTarget& target = (*sharedTargets)[index];
                    PackageUpstreamCheckResult result;
                    std::string error;
                    if (target.IsGit)
                    {
                        (void)CheckGitPackageForUpdatesDetailed(projectRoot, target.Name, result, error);
                    }
                    else
                    {
                        (void)CheckManifestUpstreamsForUpdates(target.Name, target.Upstreams,
                                                               result, error);
                    }
                    if (result.PackageName.empty())
                        result.PackageName = target.Name;
                    if (result.State == PackageUpstreamState::Error && result.Summary.empty() &&
                        !error.empty())
                        result.Summary = target.Name + ": upstream check failed — " + error;

                    EngineCore::GetInstance().PostMainThreadTask(
                        [this, request, single, result = std::move(result)]() mutable {
                            if (!request.expired())
                                FinishUpstreamCheck(std::move(result), single);
                        });
                }
            });
    }
}

void PackageManagerController::FinishUpstreamCheck(PackageUpstreamCheckResult result, bool single)
{
    const std::string name = result.PackageName;
    if (auto* entry = m_UpstreamResults.Find(name))
        *entry = std::move(result);
    if (--m_UpstreamChecksInFlight > 0)
    {
        NotifyPanelsRefresh();
        return;
    }

    m_CheckRequest.reset();
    if (single)
    {
        if (const auto* checked = m_UpstreamResults.Find(name))
            NotifyPanelsRefresh(checked->Summary, !checked->Error.empty());
        else
            NotifyPanelsRefresh("Package changed during check.");
        return;
    }

    int updates = 0;
    int errors = 0;
    int unknown = 0;
    for (const auto& [packageName, checked] : m_UpstreamResults)
    {
        if (checked.State == PackageUpstreamState::Unknown)
            ++unknown;
        if (checked.State == PackageUpstreamState::UpdateAvailable)
            ++updates;
        if (checked.State == PackageUpstreamState::Error || !checked.Error.empty())
            ++errors;
    }
    std::string summary = "Packages with updates: " + std::to_string(updates);
    if (errors)
        summary += " · Checks failed: " + std::to_string(errors);
    if (unknown)
        summary += " · Unknown: " + std::to_string(unknown);
    NotifyPanelsRefresh(summary, errors > 0);
}

void PackageManagerController::MountForProject(const std::filesystem::path& projectRoot)
{
    if (projectRoot.empty())
        return;
    auto& am = EngineCore::GetInstance().GetAssetManager();
    const PackageResolution resolution = PackageResolver::Resolve(projectRoot);
    m_MountedAliases = MountResolvedPackages(am, resolution, EngineCore::GetInstance().GetAssetDbCacheRoot());
    m_Resolution = resolution;
    m_UnmountingAliases.Clear();
    m_ReapplyAfterUnmount = false;
    m_LoadedRuntimePendingUnload.Clear();
    m_OpenPencilEnabledAtMount = std::any_of(resolution.MountOrder.begin(), resolution.MountOrder.end(),
        [](const ResolvedPackage& pkg) {
            return pkg.SourceKind == PackageSourceKind::Engine && pkg.Manifest.Name == kOpenPencilPackageId;
        });
    m_ManifestFile = projectRoot / "Packages" / "manifest.json";
    m_NativeModuleErrors.clear();
    m_CheckRequest.reset();
    m_UpstreamChecksInFlight = 0;
    m_UpstreamResults.Clear();

    // What each mounted package pointed at when it mounted: the panel compares
    // this against the CURRENT resolution to show re-pin/relocate drift.
    m_FeatureMenus.Clear();
    m_MountedRoots.clear();
    for (const ResolvedPackage& pkg : resolution.MountOrder)
    {
        if (std::find(m_MountedAliases.begin(), m_MountedAliases.end(), pkg.Alias) !=
            m_MountedAliases.end())
        {
            m_MountedRoots.emplace(pkg.Manifest.Name, pkg.RootDir);
            RegisterPackageFeatureMenus(pkg, m_Deps.PlacePrefab, m_FeatureMenus.GetOrInsert(pkg.Manifest.Name));
        }
    }

    // Module set each enabled package carried at open (the module analogue of
    // the asset-root record above). MountOrder is the enabled, resolved set
    // whose code modules CollectPackageCodeModules applies below, so this is
    // exactly the module state a reopen reproduces for unchanged package
    // sources. The panel compares the CURRENT discovery against it so a
    // code-only package with no asset mount reads as mounted-equivalent when
    // unchanged.
    DiscoverResolvedModules();
    m_OpenTimeModules.clear();
    for (const ResolvedPackage& pkg : resolution.MountOrder)
    {
        const auto it = m_ResolvedModules.find(pkg.Manifest.Name);
        if (it != m_ResolvedModules.end() && !it->second.empty())
            m_OpenTimeModules.emplace(pkg.Manifest.Name, it->second);
    }

    // P1 code modules: flatten the resolution for the compile graphs. C# modules
    // go straight to the ScriptManager (the next compile pass — hot-reload or
    // initial build — picks them up); Cpp modules are stashed for the native
    // wiring, which runs when the workspace root binds.
    m_CodeModules = CollectPackageCodeModules(resolution, /*editorContext=*/true);
    m_Defines = CollectAllPackageDefines(resolution);
    auto& scriptManager = EngineCore::GetInstance().GetScriptManager();
    scriptManager.SetPackageCodeModules(m_CodeModules, m_Defines);

    // Package C# modules must be compiled + loaded without waiting for a script
    // edit: kick a whole-graph reload (the same pass every hot-reload uses —
    // packages compile in topo order, then project scripts, then one ALC swap).
    const bool hasCSharpModules =
        std::any_of(m_CodeModules.begin(), m_CodeModules.end(),
                    [](const PackageCodeModule& m) {
                        return m.Lang == PackageModuleRecord::ModuleLang::CSharp;
                    });
    if (hasCSharpModules && scriptManager.IsInitialized())
        scriptManager.ReloadScriptAssemblies();

    WirePanels();
}

void PackageManagerController::UnmountAll(Function<void()> onUnmounted)
{
    m_FeatureMenus.Clear();
    m_NativeModuleErrors.clear();
    m_CheckRequest.reset();
    m_UpstreamChecksInFlight = 0;
    m_UpstreamResults.Clear();
    if (m_MountedAliases.empty())
    {
        if (onUnmounted)
            onUnmounted();
        return;
    }
    auto& am = EngineCore::GetInstance().GetAssetManager();
    // The local state is cleared now, not in the completion: these aliases are
    // no longer this controller's to mount, and a project switch starts its
    // rebind from the completion below.
    std::vector<std::string> aliases;
    aliases.swap(m_MountedAliases);
    m_UnmountingAliases.Clear();
    m_ReapplyAfterUnmount = false;
    m_LoadedRuntimePendingUnload.Clear();
    m_MountedRoots.clear();
    m_ResolvedModules.clear();
    m_OpenTimeModules.clear();
    m_CodeModules.clear();
    m_Defines.clear();
    m_Resolution = PackageResolution{};
    EngineCore::GetInstance().GetScriptManager().SetPackageCodeModules({}, {});
    UnmountPackageSources(am, aliases, std::move(onUnmounted));
}

std::vector<const PackageCodeModule*> PackageManagerController::PrepareNativeModules(bool hasEditorSdk)
{
    const bool hadErrors = !m_NativeModuleErrors.empty();
    m_NativeModuleErrors.clear();
    std::vector<const PackageCodeModule*> modules;
    for (const PackageCodeModule& module : m_CodeModules)
    {
        if (module.Lang != PackageModuleRecord::ModuleLang::Cpp)
            continue;
        if (module.Kind == PackageModuleRecord::ModuleKind::Editor && !hasEditorSdk)
        {
            Logger::Log::Error("Editor: package '{}' requires the Editor SDK; native module '{}' skipped",
                               module.PackageName, module.AssemblyName);
            m_NativeModuleErrors.push_back(std::format(
                "Could not load the editor module for '{}'. Use an editor installation that includes the Editor SDK.",
                module.PackageName));
            continue;
        }
        if (module.UsesManagedNativeCache &&
            !RetainPackageNativeCache(module.CacheDir, EngineCore::GetInstance().GetStartupChannel()))
        {
            Logger::Log::Error("Editor: cannot lease native cache '{}' for package '{}'; "
                               "module '{}' skipped",
                               PathToUtf8(module.CacheDir), module.PackageName, module.AssemblyName);
            m_NativeModuleErrors.push_back(std::format(
                "Skipped '{}' from '{}'. Its native code cache could not be opened. Check the cache path "
                "shown in the Log and make sure it is writable, then reopen the project.",
                module.AssemblyName, module.PackageName));
            continue;
        }
        modules.push_back(&module);
    }

    if ((hadErrors || !m_NativeModuleErrors.empty()) && m_Deps.GetPackageManagerPanels)
        for (PackageManagerPanel* panel : m_Deps.GetPackageManagerPanels())
            if (panel)
                panel->RefreshList();
    return modules;
}

bool PackageManagerController::IsModuleActive(std::string_view moduleId) const
{
    if (moduleId.empty())
        return true;
    return std::any_of(m_CodeModules.begin(), m_CodeModules.end(),
                       [moduleId](const PackageCodeModule& module) {
                           return module.AssemblyName == moduleId;
                       });
}

void PackageManagerController::ApplyLivePackageChanges(bool forceOpenPencilRefresh)
{
    if (m_ManifestFile.empty())
        return;

    LivePackageChange change;
    auto& engine = EngineCore::GetInstance();
    auto& am = engine.GetAssetManager();
    const std::filesystem::path cacheRoot = engine.GetAssetDbCacheRoot();

    // 1. Identify mounted aliases whose package is disabled.
    FlatSet<std::string> enabledAliases;
    for (const ResolvedPackage& pkg : m_Resolution.MountOrder)
        enabledAliases.Insert(pkg.Alias);

    std::vector<std::string> removedAliases;
    for (auto it = m_MountedAliases.begin(); it != m_MountedAliases.end();)
    {
        if (enabledAliases.Contains(*it))
        {
            ++it;
            continue;
        }
        removedAliases.push_back(*it);
        m_UnmountingAliases.Insert(*it);
        it = m_MountedAliases.erase(it);
        change.AssetsChanged = true;
    }
    if (!removedAliases.empty())
    {
        for (auto it = m_MountedRoots.begin(); it != m_MountedRoots.end();)
        {
            const std::string& name = it->first;
            const bool stillMounted = std::any_of(
                m_Resolution.MountOrder.begin(), m_Resolution.MountOrder.end(),
                [&](const ResolvedPackage& pkg) {
                    return pkg.Manifest.Name == name &&
                           std::find(m_MountedAliases.begin(), m_MountedAliases.end(), pkg.Alias) !=
                               m_MountedAliases.end();
                });
            if (stillMounted)
            {
                ++it;
            }
            else
            {
                m_FeatureMenus.Erase(name);
                it = m_MountedRoots.erase(it);
            }
        }
    }

    // 2. Mount newly enabled packages that have an assets directory.
    for (const ResolvedPackage& pkg : m_Resolution.MountOrder)
    {
        if (pkg.AssetsDir.empty())
            continue;
        std::error_code ec;
        if (!std::filesystem::is_directory(pkg.AssetsDir, ec))
            continue;
        if (std::find(m_MountedAliases.begin(), m_MountedAliases.end(), pkg.Alias) !=
            m_MountedAliases.end())
            continue;
        if (m_UnmountingAliases.Contains(pkg.Alias))
        {
            // Rapid OFF -> ON while the old eject is still draining.
            m_ReapplyAfterUnmount = true;
            continue;
        }
        std::string mountedAlias;
        if (MountResolvedPackage(am, pkg, cacheRoot, mountedAlias))
        {
            m_MountedAliases.push_back(std::move(mountedAlias));
            m_MountedRoots.insert_or_assign(pkg.Manifest.Name, pkg.RootDir);
            auto& menus = m_FeatureMenus.GetOrInsert(pkg.Manifest.Name);
            menus.clear();
            RegisterPackageFeatureMenus(pkg, m_Deps.PlacePrefab, menus);
            change.AssetsChanged = true;
        }
    }

    // 3. OpenPencil panel state.
    const bool newOpenPencilEnabled = std::any_of(
        m_Resolution.MountOrder.begin(), m_Resolution.MountOrder.end(),
        [](const ResolvedPackage& pkg) {
            return pkg.SourceKind == PackageSourceKind::Engine &&
                   pkg.Manifest.Name == kOpenPencilPackageId;
        });
    if (newOpenPencilEnabled != m_OpenPencilEnabledAtMount || forceOpenPencilRefresh)
    {
        m_OpenPencilEnabledAtMount = newOpenPencilEnabled;
        change.OpenPencilChanged = true;
    }

    // 4. Diff code modules & defines.
    std::vector<PackageCodeModule> newCodeModules =
        CollectPackageCodeModules(m_Resolution, /*editorContext=*/true);
    std::vector<std::string> newDefines = CollectAllPackageDefines(m_Resolution);

    std::vector<std::string> oldCSharp;
    std::vector<std::string> newCSharp;
    for (const PackageCodeModule& oldMod : m_CodeModules)
    {
        if (oldMod.Lang == PackageModuleRecord::ModuleLang::CSharp)
            oldCSharp.push_back(oldMod.AssemblyName);
        const bool kept = std::any_of(newCodeModules.begin(), newCodeModules.end(),
                                      [&](const PackageCodeModule& n) {
                                          return n.AssemblyName == oldMod.AssemblyName &&
                                                 n.Kind == oldMod.Kind && n.Lang == oldMod.Lang;
                                      });
        if (!kept && oldMod.Lang == PackageModuleRecord::ModuleLang::Cpp)
        {
            if (oldMod.Kind == PackageModuleRecord::ModuleKind::Editor)
                change.DeactivatedEditorModules.push_back(oldMod.AssemblyName);
            else
                change.DeactivatedRuntimeCppModules.push_back(oldMod.AssemblyName);
        }
    }
    for (const PackageCodeModule& newMod : newCodeModules)
    {
        if (newMod.Lang == PackageModuleRecord::ModuleLang::CSharp)
            newCSharp.push_back(newMod.AssemblyName);
        const bool existed = std::any_of(m_CodeModules.begin(), m_CodeModules.end(),
                                         [&](const PackageCodeModule& o) {
                                             return o.AssemblyName == newMod.AssemblyName &&
                                                    o.Kind == newMod.Kind && o.Lang == newMod.Lang;
                                         });
        if (!existed && newMod.Lang == PackageModuleRecord::ModuleLang::Cpp)
        {
            if (newMod.Kind == PackageModuleRecord::ModuleKind::Editor)
                change.ActivatedEditorModules.push_back(newMod.AssemblyName);
            else
                change.ActivatedRuntimeCppModules.push_back(newMod.AssemblyName);
        }
    }

    const bool definesChanged = (newDefines != m_Defines);
    const std::vector<PackageCodeModule> previousCodeModules = std::move(m_CodeModules);
    m_CodeModules = std::move(newCodeModules);
    m_Defines = std::move(newDefines);

    // Keep open-time module record aligned with live state, except when a disabled
    // package owns a runtime C++ module that is already mapped in this process.
    for (const ResolvedPackage& pkg : m_Resolution.MountOrder)
    {
        const auto& mods = ModulesOf(pkg.Manifest.Name);
        if (!mods.empty())
            m_OpenTimeModules.insert_or_assign(pkg.Manifest.Name, mods);
        else
            m_OpenTimeModules.erase(pkg.Manifest.Name);
        m_LoadedRuntimePendingUnload.Erase(pkg.Manifest.Name);
    }
    for (const ResolvedPackage& pkg : m_Resolution.Disabled)
    {
        bool hasLoadedRuntimeCpp = false;
        if (m_Deps.IsNativeModuleLoaded)
        {
            for (const PackageCodeModule& mod : previousCodeModules)
            {
                if (mod.PackageName == pkg.Manifest.Name &&
                    mod.Lang == PackageModuleRecord::ModuleLang::Cpp &&
                    mod.Kind == PackageModuleRecord::ModuleKind::Runtime &&
                    m_Deps.IsNativeModuleLoaded(mod.AssemblyName))
                {
                    hasLoadedRuntimeCpp = true;
                    break;
                }
            }
            if (!hasLoadedRuntimeCpp && m_LoadedRuntimePendingUnload.Contains(pkg.Manifest.Name))
                hasLoadedRuntimeCpp = true;
        }
        if (hasLoadedRuntimeCpp)
        {
            m_LoadedRuntimePendingUnload.Insert(pkg.Manifest.Name);
        }
        else
        {
            m_LoadedRuntimePendingUnload.Erase(pkg.Manifest.Name);
            m_OpenTimeModules.erase(pkg.Manifest.Name);
        }
    }

    auto& scriptManager = engine.GetScriptManager();
    scriptManager.SetPackageCodeModules(m_CodeModules, m_Defines);
    std::sort(oldCSharp.begin(), oldCSharp.end());
    std::sort(newCSharp.begin(), newCSharp.end());
    const bool csharpChanged = (oldCSharp != newCSharp) || (definesChanged && !newCSharp.empty());
    if (csharpChanged && scriptManager.IsInitialized())
        scriptManager.ReloadScriptAssemblies();

    // 5. Notify EditorApplication synchronously for registries, panels, toolbars, VCS, native configs.
    if (change.HasAny() && m_Deps.OnLivePackagesChanged)
        m_Deps.OnLivePackagesChanged(change);

    // 6. Drain unmounted asset sources asynchronously (re-apply if re-enabled mid-drain).
    if (!removedAliases.empty())
    {
        UnmountPackageSources(am, removedAliases, [this, removedAliases]() {
            for (const std::string& alias : removedAliases)
                m_UnmountingAliases.Erase(alias);
            if (m_ReapplyAfterUnmount)
            {
                m_ReapplyAfterUnmount = false;
                ApplyLivePackageChanges();
                return;
            }
            if (m_Deps.GetPackageManagerPanels)
                for (PackageManagerPanel* panel : m_Deps.GetPackageManagerPanels())
                    if (panel)
                        panel->RefreshList();
        });
    }
}

void PackageManagerController::RefreshResolution()
{
    if (m_ManifestFile.empty())
        return;
    const std::filesystem::path projectRoot = m_ManifestFile.parent_path().parent_path();
    m_Resolution = PackageResolver::Resolve(projectRoot);
    DiscoverResolvedModules();
}

void PackageManagerController::DiscoverResolvedModules()
{
    m_ResolvedModules.clear();
    for (const std::vector<ResolvedPackage>* packages : {&m_Resolution.MountOrder, &m_Resolution.Disabled})
        for (const ResolvedPackage& pkg : *packages)
            m_ResolvedModules.emplace(pkg.Manifest.Name, ModulesDeliveredBy(pkg));
}

const std::vector<DiscoveredPackageModule>& PackageManagerController::ModulesOf(
    const std::string& packageName) const
{
    static const std::vector<DiscoveredPackageModule> kNone;
    const auto it = m_ResolvedModules.find(packageName);
    return it == m_ResolvedModules.end() ? kNone : it->second;
}

void PackageManagerController::WirePanels()
{
    // Snapshot provider: the CURRENT resolution (kept fresh by
    // RefreshResolution after every panel action) merged with the
    // CURRENT manifest — pending edits show immediately, with per-row drift
    // flags exposing "applies on reopen" against the live mounts.
    auto provider = [this]() {
        PackageManagerSnapshot snapshot;
        ProjectPackagesManifest manifest;
        std::string manifestError;
        (void)TryLoadProjectPackagesManifest(m_ManifestFile, manifest, manifestError);

        std::vector<std::string> unclaimedErrors = m_Resolution.Errors;
        std::set<std::string> resolvedNames;

        const auto specRef = [](const std::string& spec) {
            GitPackageSpec parsed;
            std::string error;
            return TryParseGitPackageSpec("", spec, parsed, error) ? parsed.Ref : std::string();
        };

        // True when a package's current module set is identical to the set
        // applied when the project was opened (recorded in m_OpenTimeModules).
        // Element-wise: both come from the same discovery over the same root,
        // so unchanged sources yield an identical order.
        const auto modulesUnchangedSinceOpen = [this](const ResolvedPackage& pkg) {
            const auto it = m_OpenTimeModules.find(pkg.Manifest.Name);
            if (it == m_OpenTimeModules.end())
                return false;
            const std::vector<DiscoveredPackageModule>& openModules = it->second;
            const std::vector<DiscoveredPackageModule>& nowModules = ModulesOf(pkg.Manifest.Name);
            if (openModules.size() != nowModules.size())
                return false;
            for (size_t i = 0; i < nowModules.size(); ++i)
            {
                const DiscoveredPackageModule& a = openModules[i];
                const DiscoveredPackageModule& b = nowModules[i];
                if (a.Kind != b.Kind || a.Lang != b.Lang || a.RootDir != b.RootDir)
                    return false;
            }
            return true;
        };

        const auto appendEntries = [&](const std::vector<ResolvedPackage>& packages, bool enabled) {
            for (const ResolvedPackage& pkg : packages)
            {
                PackageManagerEntry entry;
                entry.Name = pkg.Manifest.Name;
                entry.DisplayName = pkg.Manifest.DisplayName;
                entry.Description = pkg.Manifest.Description;
                entry.Version = pkg.Manifest.Version.ToString();
                entry.IconPath = ResolvePackagePreviewPath(pkg.RootDir, pkg.Manifest.Icon);
                entry.ScreenshotPath = ResolvePackagePreviewPath(pkg.RootDir, pkg.Manifest.Screenshot);
                switch (pkg.SourceKind)
                {
                    case PackageSourceKind::Embedded: entry.SourceKind = "embedded"; break;
                    case PackageSourceKind::File:     entry.SourceKind = "file"; break;
                    case PackageSourceKind::Git:      entry.SourceKind = "git"; break;
                    case PackageSourceKind::Engine:   entry.SourceKind = "engine"; break;
                }
                if (const auto specIt = manifest.Dependencies.find(pkg.Manifest.Name);
                    specIt != manifest.Dependencies.end())
                    entry.Spec = specIt->second;
                entry.GitCommit = pkg.GitCommit;
                if (pkg.SourceKind == PackageSourceKind::Git)
                    entry.GitRef = specRef(entry.Spec);
                entry.Enabled = enabled;
                entry.Mounted = std::find(m_MountedAliases.begin(), m_MountedAliases.end(),
                                          pkg.Alias) != m_MountedAliases.end();
                // The Mounted flag above only tracks asset mounts. A package
                // with no assets dir (MountResolvedPackages skips those) mounts
                // nothing asset-side at open, so it reads as mounted-equivalent
                // — a reopen applies nothing new — when EITHER it has no code
                // modules (#634) OR its modules were applied at open and are
                // unchanged. Without the module check, a modules-only package
                // wore a permanent REOPEN badge because Enabled != Mounted.
                if (!entry.Mounted && entry.Enabled)
                {
                    std::error_code contentEc;
                    const bool hasAssetsDir = std::filesystem::is_directory(pkg.AssetsDir, contentEc);
                    if (!hasAssetsDir &&
                        (ModulesOf(pkg.Manifest.Name).empty() || modulesUnchangedSinceOpen(pkg)))
                        entry.Mounted = true;
                }
                else if (!entry.Enabled && m_LoadedRuntimePendingUnload.Contains(pkg.Manifest.Name))
                {
                    entry.Mounted = true;
                }
                if (const auto rootIt = m_MountedRoots.find(pkg.Manifest.Name);
                    rootIt != m_MountedRoots.end())
                    entry.MountDrift = rootIt->second != pkg.RootDir;
                entry.Priority = pkg.Priority;
                entry.ModuleCount = static_cast<int>(ModulesOf(pkg.Manifest.Name).size());

                entry.HasUpstream =
                    pkg.SourceKind == PackageSourceKind::Git || !pkg.Manifest.Upstreams.empty();
                if (entry.HasUpstream)
                {
                    if (const auto* cached = m_UpstreamResults.Find(entry.Name))
                    {
                        entry.UpstreamState = cached->State;
                        entry.UpstreamSummary = cached->Summary;
                        entry.UpstreamError = cached->Error;
                        entry.Upstreams = cached->Upstreams;
                        for (const PackageUpstreamEntryStatus& u : entry.Upstreams)
                        {
                            if (u.State == PackageUpstreamState::UpdateAvailable &&
                                !u.LatestRef.empty())
                            {
                                entry.UpstreamLatestRef = u.LatestRef;
                                break;
                            }
                        }
                    }
                    if (entry.Upstreams.empty() && pkg.SourceKind == PackageSourceKind::Git)
                    {
                        GitPackageSpec parsed;
                        std::string specErr;
                        if (TryParseGitPackageSpec(pkg.Manifest.Name, entry.Spec, parsed, specErr))
                        {
                            PackageUpstreamEntryStatus status;
                            status.Name = pkg.Manifest.Name;
                            status.Url = parsed.Url;
                            status.Ref = parsed.Ref;
                            status.Track = "ref";
                            status.PinnedCommit = pkg.GitCommit;
                            entry.Upstreams.push_back(std::move(status));
                        }
                    }
                    else if (entry.Upstreams.empty())
                    {
                        for (const PackageUpstreamSource& src : pkg.Manifest.Upstreams)
                        {
                            PackageUpstreamEntryStatus status;
                            status.Name = src.Name;
                            status.Url = src.Url;
                            status.Ref = src.Ref;
                            status.Track = src.Track;
                            status.PinnedCommit = src.Commit;
                            status.PinnedVersion = src.Version;
                            entry.Upstreams.push_back(std::move(status));
                        }
                    }
                }
                if (entry.UpstreamState == PackageUpstreamState::UpdateAvailable)
                    ++snapshot.UpstreamUpdateCount;

                resolvedNames.insert(entry.Name);
                snapshot.Entries.push_back(std::move(entry));
            }
        };
        appendEntries(m_Resolution.MountOrder, true);
        appendEntries(m_Resolution.Disabled, false);

        // Declared dependencies that failed to resolve (dead file: path, bad
        // spec, cold git cache offline): synthesize MISSING rows so the panel
        // offers Locate / re-pin / Remove instead of hiding them. Each row
        // claims its own resolver error out of the general issue list.
        for (const auto& [name, spec] : manifest.Dependencies)
        {
            if (resolvedNames.count(name) != 0)
                continue;
            PackageManagerEntry entry;
            entry.Name = name;
            entry.Version = "?";
            entry.Spec = spec;
            if (IsGitPackageSpec(spec))
            {
                entry.SourceKind = "git";
                entry.GitRef = specRef(spec);
            }
            else
            {
                entry.SourceKind = spec == "embedded" ? "embedded" : "file";
            }
            entry.Enabled = manifest.Disabled.count(name) == 0;
            entry.Mounted = m_MountedRoots.count(name) != 0;
            entry.Missing = true;
            const std::string needle = "'" + name + "'";
            const auto errIt = std::find_if(
                unclaimedErrors.begin(), unclaimedErrors.end(),
                [&](const std::string& e) { return e.find(needle) != std::string::npos; });
            if (errIt != unclaimedErrors.end())
            {
                entry.Error = *errIt;
                unclaimedErrors.erase(errIt);
            }
            snapshot.Entries.push_back(std::move(entry));
        }

        // Mounted packages that left the manifest entirely: still mounted
        // until reopen — the status line says so.
        for (const auto& [name, rootDir] : m_MountedRoots)
        {
            if (resolvedNames.count(name) == 0 && manifest.Dependencies.count(name) == 0)
                ++snapshot.StaleMountCount;
        }

        snapshot.Errors = std::move(unclaimedErrors);
        snapshot.Errors.insert(snapshot.Errors.end(), m_NativeModuleErrors.begin(), m_NativeModuleErrors.end());
        snapshot.Warnings = m_Resolution.Warnings;
        snapshot.UpstreamCheckInProgress = m_UpstreamChecksInFlight > 0;
        return snapshot;
    };

    const auto projectRootOf = [this]() {
        return m_ManifestFile.parent_path().parent_path();
    };

    // Every action edits the manifest/lock, then re-resolves for display.
    // Mounts stay untouched until the next project open — live remount would
    // eject loaded assets under the open scene and swap script ALCs, which is
    // exactly the churn the project-switch path exists to contain.
    PackageManagerActions actions;
    actions.GetOpenPencilOption = [projectRootOf](const char* key) {
        auto settings = OpenProjectSettings(projectRootOf());
        std::string error;
        settings.Load(&error);
        bool enabled = true;
        settings.TryGetBool(key, enabled);
        return enabled;
    };
    actions.SetOpenPencilOption = [this, projectRootOf](const char* key, bool enabled, std::string& error) {
        auto settings = OpenProjectSettings(projectRootOf());
        if (!settings.Load(&error))
            return false;
        settings.SetBool(key, enabled);
        if (!settings.Save(&error))
            return false;
        ApplyLivePackageChanges(/*forceOpenPencilRefresh=*/true);
        return true;
    };
    actions.Toggle = [this](const std::vector<std::string>& packageNames, bool disable, std::string& outError) {
        if (!SetPackageDisabledInProjectManifest(m_ManifestFile, packageNames, disable, outError))
            return false;
        RefreshResolution();
        ApplyLivePackageChanges();
        return true;
    };
    actions.ImportThreeExample = [projectRootOf](const std::string& input, PackageImportMode mode,
                                                 PackageManagerActions::ImportCompleted completed) {
        StartThreeExampleImport(projectRootOf(), input, mode, std::move(completed));
    };
    actions.Add = [this, projectRootOf](const std::string& input, std::string& outName,
                                        std::string& outError) {
        PackageAddResult result;
        const bool ok = IsGitAddInput(input)
                            ? AddGitPackageToProject(projectRootOf(), input, result, outError)
                            : AddLocalPackageToProject(projectRootOf(), input, result, outError);
        if (!ok)
            return false;
        outName = result.Name;
        RefreshResolution();
        return true;
    };
    actions.AddBrowse = [this, projectRootOf](std::string& outName, std::string& outError,
                                              bool& outCancelled) {
        outCancelled = false;
        const std::filesystem::path picked = Platform::SelectFolder(projectRootOf());
        if (picked.empty())
        {
            outCancelled = true;
            return true;
        }
        PackageAddResult result;
        if (!AddLocalPackageToProject(projectRootOf(), picked.string(), result, outError))
            return false;
        outName = result.Name;
        RefreshResolution();
        return true;
    };
    actions.Remove = [this, projectRootOf](const std::string& packageName, std::string& outError) {
        if (!RemovePackageFromProject(projectRootOf(), packageName, outError))
            return false;
        m_UpstreamResults.Erase(packageName);
        RefreshResolution();
        return true;
    };
    actions.Refresh = [this](std::string& outError) {
        (void)outError;
        m_CheckRequest.reset();
        m_UpstreamChecksInFlight = 0;
        m_UpstreamResults.Clear();
        RefreshResolution();
        return true;
    };
    actions.CheckPackageUpdates = [this](const std::string& packageName) {
        StartUpstreamChecks(packageName);
    };
    actions.CheckAllUpdates = [this]() {
        StartUpstreamChecks({});
    };
    actions.Repin = [this, projectRootOf](const std::string& packageName, const std::string& ref,
                                          std::string& outError) {
        if (!RepinGitPackageToRef(projectRootOf(), packageName, ref, outError))
            return false;
        m_UpstreamResults.Erase(packageName);
        RefreshResolution();
        return true;
    };
    actions.Relocate = [this, projectRootOf](const std::string& packageName,
                                             const std::string& path, std::string& outError) {
        if (path.empty())
        {
            outError = "package '" + packageName + "': type the package's new folder path";
            return false;
        }
        if (!RelocatePackageInProject(projectRootOf(), packageName, std::filesystem::path(path),
                                      outError))
            return false;
        RefreshResolution();
        return true;
    };
    actions.RelocateBrowse = [this, projectRootOf](const std::string& packageName,
                                                   std::string& outError, bool& outCancelled) {
        outCancelled = false;
        const std::filesystem::path picked = Platform::SelectFolder(projectRootOf());
        if (picked.empty())
        {
            outCancelled = true;
            return true;
        }
        if (!RelocatePackageInProject(projectRootOf(), packageName, picked, outError))
            return false;
        RefreshResolution();
        return true;
    };

    if (m_Deps.GetPackageManagerPanels)
    {
        for (PackageManagerPanel* panel : m_Deps.GetPackageManagerPanels())
        {
            if (panel)
                panel->SetDataSource(provider, actions);
        }
    }
}

} // namespace Editor
} // namespace GameEngine
