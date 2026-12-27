#include "Assets/Packages/PackageManagementActions.h"
#include "PackageUpstream.h"

#include "Assets/Packages/PackageGitFetcher.h"
#include "Assets/Packages/PackageGitSource.h"
#include "Assets/Packages/PackageManifest.h"
#include "Assets/Packages/PackagesLockFile.h"
#include "Assets/Packages/ProjectPackagesManifest.h"
#include "AssetCore/PathNormalization.h"

#include <system_error>

namespace GameEngine
{

namespace
{

namespace fs = std::filesystem;

constexpr std::string_view kManagementFileSpecPrefix = "file:";
constexpr size_t kShortCommitLen = 12;

std::string ShortCommit(const std::string& commit)
{
    return commit.size() > kShortCommitLen ? commit.substr(0, kShortCommitLen) : commit;
}

fs::path PackagesDir(const fs::path& projectRoot) { return projectRoot / "Packages"; }
fs::path ManifestFile(const fs::path& projectRoot) { return PackagesDir(projectRoot) / "manifest.json"; }
fs::path LockFile(const fs::path& projectRoot)
{
    return PackagesDir(projectRoot) / kPackagesLockFileName;
}

// True when `dir` is <packagesDir>/<name>, the embedded location. Roots keep
// the caller's spelling, so the comparison runs in the identity domain: a
// path typed in another case or drive-letter spelling still names the same
// directory on a case-insensitive filesystem.
bool IsEmbeddedPackageDir(const fs::path& dir, const fs::path& packagesDir, const std::string& name)
{
    return AssetPaths::NormalizeForRegistryKey(dir) ==
           AssetPaths::NormalizeForRegistryKey(packagesDir / name);
}

// The directory must contain a parseable package.json; its manifest comes out.
bool TryLoadPackageDirManifest(const fs::path& dir, PackageManifest& out, std::string& outError)
{
    const fs::path manifestFile = dir / "package.json";
    std::error_code ec;
    if (!fs::exists(manifestFile, ec))
    {
        outError = "no package.json at '" + dir.generic_string() + "'";
        return false;
    }
    return TryLoadPackageManifest(manifestFile, out, outError);
}

bool IsDeclaredInManifest(const fs::path& projectRoot,
                          const std::string& packageName,
                          std::string& outSpec,
                          std::string& outError)
{
    ProjectPackagesManifest manifest;
    if (!TryLoadProjectPackagesManifest(ManifestFile(projectRoot), manifest, outError))
        return false;
    const auto it = manifest.Dependencies.find(packageName);
    if (it == manifest.Dependencies.end())
    {
        outError = "package '" + packageName + "' is not declared in Packages/manifest.json";
        return false;
    }
    outSpec = it->second;
    return true;
}

} // namespace

bool IsGitAddInput(const std::string& input) { return IsGitPackageSpec(input); }

bool AddLocalPackageToProject(const fs::path& projectRoot,
                              const std::string& inputPath,
                              PackageAddResult& out,
                              std::string& outError)
{
    out = PackageAddResult{};
    outError.clear();

    std::string raw = inputPath;
    if (raw.starts_with(kManagementFileSpecPrefix))
        raw = raw.substr(kManagementFileSpecPrefix.size());
    if (raw.empty())
    {
        outError = "empty package path";
        return false;
    }

    const fs::path typed(raw);
    const fs::path packagesDir = PackagesDir(projectRoot);
    const fs::path resolvedDir =
        AssetPaths::NormalizeMountRoot(typed.is_absolute() ? typed : packagesDir / typed);

    PackageManifest pkgManifest;
    if (!TryLoadPackageDirManifest(resolvedDir, pkgManifest, outError))
        return false;

    ProjectPackagesManifest projectManifest;
    if (!TryLoadProjectPackagesManifest(ManifestFile(projectRoot), projectManifest, outError))
        return false;
    if (projectManifest.Dependencies.count(pkgManifest.Name) != 0)
    {
        outError = "package '" + pkgManifest.Name + "' is already declared in Packages/manifest.json";
        return false;
    }

    // <project>/Packages/<name> is the embedded location — canonical spec, no path.
    std::string spec;
    if (IsEmbeddedPackageDir(resolvedDir, packagesDir, pkgManifest.Name))
        spec = "embedded";
    else
        spec = std::string(kManagementFileSpecPrefix) + typed.generic_string();

    if (!AddPackageToProjectManifest(ManifestFile(projectRoot), pkgManifest.Name, spec, outError))
        return false;

    out.Name = pkgManifest.Name;
    out.Spec = spec;
    return true;
}

bool AddGitPackageToProject(const fs::path& projectRoot,
                            const std::string& spec,
                            PackageAddResult& out,
                            std::string& outError)
{
    out = PackageAddResult{};
    outError.clear();

    GitPackageSpec parsed;
    if (!TryParseGitPackageSpec("(new)", spec, parsed, outError))
        return false;

    std::string gitExe;
    if (!TryFindGitExecutable(gitExe, outError))
        return false;

    // Acquire first: the name comes from the fetched package.json, and any
    // URL/ref/manifest failure surfaces here — inline — instead of as a
    // resolver error on the next project open.
    GitPackageAcquisition acquired;
    if (!AcquireGitPackage(gitExe, /*packageName=*/"", parsed, GlobalPackageCacheRoot(), acquired,
                           outError))
        return false;

    ProjectPackagesManifest projectManifest;
    if (!TryLoadProjectPackagesManifest(ManifestFile(projectRoot), projectManifest, outError))
        return false;
    if (projectManifest.Dependencies.count(acquired.Name) != 0)
    {
        outError = "package '" + acquired.Name + "' is already declared in Packages/manifest.json";
        return false;
    }

    if (!AddPackageToProjectManifest(ManifestFile(projectRoot), acquired.Name, spec, outError))
        return false;

    // Pin what was just fetched so the follow-up resolve is offline.
    PackagesLockEntry entry;
    entry.Spec = spec;
    entry.Url = parsed.Url;
    entry.Ref = parsed.Ref;
    entry.Commit = acquired.Commit;
    entry.Version = acquired.Version;
    entry.Integrity = acquired.Integrity;
    if (!UpsertPackagesLockEntry(LockFile(projectRoot), acquired.Name, entry, outError))
    {
        outError += " (dependency was added; the next resolve re-pins)";
        return false;
    }

    out.Name = acquired.Name;
    out.Spec = spec;
    return true;
}

bool RemovePackageFromProject(const fs::path& projectRoot,
                              const std::string& packageName,
                              std::string& outError)
{
    outError.clear();
    if (!RemovePackageFromProjectManifest(ManifestFile(projectRoot), packageName, outError))
        return false;
    // The resolver's lock hygiene only runs when some other git dependency
    // loads the lock — drop the dead pin now, not "eventually".
    if (!RemovePackagesLockEntry(LockFile(projectRoot), packageName, outError))
    {
        outError += " (dependency was removed from the manifest)";
        return false;
    }
    return true;
}

bool RepinGitPackageToRef(const fs::path& projectRoot,
                          const std::string& packageName,
                          const std::string& newRef,
                          std::string& outError)
{
    outError.clear();
    if (newRef.empty() || newRef.find('#') != std::string::npos ||
        newRef.find('&') != std::string::npos || newRef.find(' ') != std::string::npos)
    {
        outError = "package '" + packageName + "': '" + newRef +
                   "' is not a valid ref (tag, branch, or commit sha)";
        return false;
    }

    std::string currentSpec;
    if (!IsDeclaredInManifest(projectRoot, packageName, currentSpec, outError))
        return false;
    if (!IsGitPackageSpec(currentSpec))
    {
        outError = "package '" + packageName + "' is not a git dependency (spec '" + currentSpec + "')";
        return false;
    }
    GitPackageSpec parsed;
    if (!TryParseGitPackageSpec(packageName, currentSpec, parsed, outError))
        return false;

    // Keep the URL exactly as the user wrote it (incl. the git+ prefix style);
    // swap only the fragment.
    const size_t hash = currentSpec.find('#');
    std::string newSpec = currentSpec.substr(0, hash) + "#" + newRef;
    if (!parsed.Subdir.empty())
        newSpec += "&path=" + parsed.Subdir;

    if (!SetPackageSpecInProjectManifest(ManifestFile(projectRoot), packageName, newSpec, outError))
        return false;

    // Drop the pin unconditionally: re-pinning to the SAME ref text must still
    // re-acquire (that is the "update to latest on ref" action — the resolver
    // honors an unchanged spec's pin by design).
    if (!RemovePackagesLockEntry(LockFile(projectRoot), packageName, outError))
    {
        outError += " (manifest ref was updated)";
        return false;
    }
    return true;
}

bool RelocatePackageInProject(const fs::path& projectRoot,
                              const std::string& packageName,
                              const fs::path& newDir,
                              std::string& outError)
{
    outError.clear();

    std::string currentSpec;
    if (!IsDeclaredInManifest(projectRoot, packageName, currentSpec, outError))
        return false;
    if (IsGitPackageSpec(currentSpec))
    {
        outError = "package '" + packageName + "' is a git dependency — re-pin it instead of relocating";
        return false;
    }

    const fs::path resolvedDir = AssetPaths::NormalizeMountRoot(newDir);
    PackageManifest pkgManifest;
    if (!TryLoadPackageDirManifest(resolvedDir, pkgManifest, outError))
        return false;
    if (pkgManifest.Name != packageName)
    {
        outError = "package.json at '" + resolvedDir.generic_string() + "' names '" +
                   pkgManifest.Name + "' — expected '" + packageName + "'; not relocated";
        return false;
    }

    // Inside the project => keep the manifest portable with a relative path
    // (anchored at Packages/, like every relative file: spec). Outside =>
    // absolute.
    std::string spec;
    const fs::path packagesDir = AssetPaths::NormalizeMountRoot(PackagesDir(projectRoot));
    if (IsEmbeddedPackageDir(resolvedDir, packagesDir, packageName))
    {
        spec = "embedded";
    }
    else
    {
        const fs::path relToRoot =
            resolvedDir.lexically_relative(AssetPaths::NormalizeMountRoot(projectRoot));
        const bool insideProject =
            !relToRoot.empty() && relToRoot.begin()->generic_string() != "..";
        const fs::path relToPackages = resolvedDir.lexically_relative(packagesDir);
        spec = std::string(kManagementFileSpecPrefix) +
               (insideProject && !relToPackages.empty() ? relToPackages.generic_string()
                                                        : resolvedDir.generic_string());
    }

    return SetPackageSpecInProjectManifest(ManifestFile(projectRoot), packageName, spec, outError);
}

bool CheckGitRemoteRefForUpdates(const std::string& packageName,
                                 const std::string& url,
                                 const std::string& ref,
                                 const std::string& lockedCommit,
                                 PackageUpstreamCheckResult& outResult,
                                 std::string& outError)
{
    outResult = PackageUpstreamCheckResult{};
    outResult.PackageName = packageName;
    outError.clear();

    std::string gitExe;
    if (!TryFindGitExecutable(gitExe, outError))
    {
        outResult.State = PackageUpstreamState::Error;
        outResult.Error = outError;
        return false;
    }

    PackageUpstreamEntryStatus entry;
    entry.Name = PackageUpstream::DeriveUpstreamLabel(url);
    entry.Url = url;
    entry.Ref = ref;
    entry.Track = "ref";
    entry.PinnedCommit = lockedCommit;

    std::string remoteCommit;
    bool isTag = false;
    if (!QueryGitRemoteRefCommit(gitExe, url, ref, remoteCommit, outError, &isTag))
    {
        entry.State = PackageUpstreamState::Error;
        entry.Error = outError;
        outResult.State = PackageUpstreamState::Error;
        outResult.Error = outError;
        outResult.Upstreams.push_back(std::move(entry));
        return false;
    }
    entry.RemoteCommit = remoteCommit;

    PackageVersion pinnedTagVersion;
    if (isTag && PackageUpstream::TryParseSemverTag(ref, pinnedTagVersion) &&
        pinnedTagVersion.SpecifiedParts == 3)
    {
        entry.PinnedVersion = pinnedTagVersion.ToString();
        GitRemoteTagInfo latestTag;
        std::string tagError;
        if (!QueryGitRemoteLatestSemverTag(gitExe, url, !pinnedTagVersion.PreRelease.empty(),
                                           latestTag, tagError))
        {
            entry.State = outResult.State = PackageUpstreamState::Error;
            entry.Error = outResult.Error = outError = tagError;
            outResult.Upstreams.push_back(std::move(entry));
            return false;
        }
        if (latestTag.Version.Compare(pinnedTagVersion) > 0)
        {
            entry.Track = "tags";
            entry.LatestVersion = latestTag.Version.ToString();
            entry.LatestRef = latestTag.TagName;
            entry.RemoteCommit = latestTag.Commit;
            entry.State = PackageUpstreamState::UpdateAvailable;
            entry.Summary = packageName + ": update available — latest tag '" + latestTag.TagName +
                            "' is newer than pinned '" + ref + "'";
            outResult.State = PackageUpstreamState::UpdateAvailable;
            outResult.Summary = entry.Summary;
            outResult.Upstreams.push_back(std::move(entry));
            return true;
        }
    }

    const std::string remoteShort = ShortCommit(remoteCommit);
    if (lockedCommit.empty())
    {
        entry.State = PackageUpstreamState::Unknown;
        entry.Summary = packageName + ": no lock pin yet — next resolve fetches '" + ref +
                        "' (currently " + remoteShort + ")";
    }
    else if (lockedCommit == remoteCommit)
    {
        entry.State = PackageUpstreamState::UpToDate;
        entry.Summary = packageName + ": up to date — locked " + ShortCommit(lockedCommit) +
                        " is the latest on '" + ref + "'";
    }
    else
    {
        entry.State = PackageUpstreamState::UpdateAvailable;
        entry.LatestRef = ref;
        entry.Summary = packageName + ": update available — '" + ref + "' is now " + remoteShort +
                        " (locked " + ShortCommit(lockedCommit) + "); use Update to take it";
    }

    outResult.State = entry.State;
    outResult.Summary = entry.Summary;
    outResult.Upstreams.push_back(std::move(entry));
    return true;
}

bool CheckGitPackageForUpdatesDetailed(const fs::path& projectRoot,
                                       const std::string& packageName,
                                       PackageUpstreamCheckResult& outResult,
                                       std::string& outError)
{
    outResult = PackageUpstreamCheckResult{};
    outResult.PackageName = packageName;
    outError.clear();

    std::string currentSpec;
    if (!IsDeclaredInManifest(projectRoot, packageName, currentSpec, outError))
    {
        outResult.State = PackageUpstreamState::Error;
        outResult.Error = outError;
        return false;
    }
    if (!IsGitPackageSpec(currentSpec))
    {
        outError = "package '" + packageName + "' is not a git dependency";
        outResult.State = PackageUpstreamState::Error;
        outResult.Error = outError;
        return false;
    }
    GitPackageSpec parsed;
    if (!TryParseGitPackageSpec(packageName, currentSpec, parsed, outError))
    {
        outResult.State = PackageUpstreamState::Error;
        outResult.Error = outError;
        return false;
    }

    PackagesLock lock;
    std::string lockError;
    std::string lockedCommit;
    if (TryLoadPackagesLock(LockFile(projectRoot), lock, lockError))
    {
        const auto it = lock.Packages.find(packageName);
        if (it != lock.Packages.end())
            lockedCommit = it->second.Commit;
    }

    return CheckGitRemoteRefForUpdates(packageName, parsed.Url, parsed.Ref, lockedCommit, outResult,
                                       outError);
}

bool CheckGitPackageForUpdates(const fs::path& projectRoot,
                               const std::string& packageName,
                               std::string& outStatus,
                               std::string& outError)
{
    outStatus.clear();
    outError.clear();
    PackageUpstreamCheckResult result;
    if (!CheckGitPackageForUpdatesDetailed(projectRoot, packageName, result, outError))
        return false;
    outStatus = result.Summary;
    return true;
}

bool CheckManifestUpstreamsForUpdates(const std::string& packageName,
                                      const std::vector<PackageUpstreamSource>& upstreams,
                                      PackageUpstreamCheckResult& outResult,
                                      std::string& outError)
{
    outResult = PackageUpstreamCheckResult{};
    outResult.PackageName = packageName;
    outError.clear();

    if (upstreams.empty())
    {
        outError = "package '" + packageName + "' declares no upstream repositories";
        outResult.State = PackageUpstreamState::Error;
        outResult.Error = outError;
        return false;
    }

    std::string gitExe;
    if (!TryFindGitExecutable(gitExe, outError))
    {
        outResult.State = PackageUpstreamState::Error;
        outResult.Error = outError;
        return false;
    }

    int updateCount = 0;
    int upToDateCount = 0;
    int errorCount = 0;
    std::string firstUpdateSummary;
    std::string firstError;

    for (const PackageUpstreamSource& src : upstreams)
    {
        PackageUpstreamEntryStatus entry;
        entry.Name = src.Name.empty() ? PackageUpstream::DeriveUpstreamLabel(src.Url) : src.Name;
        entry.Url = src.Url;
        entry.Ref = src.Ref.empty() ? "HEAD" : src.Ref;
        entry.Track = src.Track.empty() ? "ref" : src.Track;
        entry.PinnedCommit = src.Commit;
        entry.PinnedVersion = src.Version;

        if (entry.Track == "tags")
        {
            const std::string_view pinnedText =
                entry.PinnedVersion.empty() ? std::string_view(entry.Ref)
                                            : std::string_view(entry.PinnedVersion);
            PackageVersion pinnedVersion;
            if (!PackageUpstream::TryParseSemverTag(pinnedText, pinnedVersion))
            {
                entry.State = PackageUpstreamState::Error;
                entry.Error = "invalid pinned version '" + std::string(pinnedText) + "'";
            }
            else
            {
                GitRemoteTagInfo latestTag;
                std::string queryError;
                if (!QueryGitRemoteLatestSemverTag(gitExe, entry.Url,
                                                   !pinnedVersion.PreRelease.empty(), latestTag,
                                                   queryError))
                {
                    entry.State = PackageUpstreamState::Error;
                    entry.Error = queryError;
                }
                else
                {
                    entry.LatestVersion = latestTag.Version.ToString();
                    entry.LatestRef = latestTag.TagName;
                    entry.RemoteCommit = latestTag.Commit;
                    if (latestTag.Version.Compare(pinnedVersion) > 0)
                    {
                        entry.State = PackageUpstreamState::UpdateAvailable;
                        entry.Summary = entry.Name + ": " + latestTag.TagName +
                                        " available (pinned " + pinnedVersion.ToString() + ")";
                    }
                    else
                    {
                        entry.State = PackageUpstreamState::UpToDate;
                        entry.Summary = entry.Name + ": up to date (" + pinnedVersion.ToString() +
                                        ")";
                    }
                }
            }
        }
        else
        {
            std::string remoteCommit;
            std::string queryError;
            if (!QueryGitRemoteRefCommit(gitExe, entry.Url, entry.Ref, remoteCommit, queryError))
            {
                entry.State = PackageUpstreamState::Error;
                entry.Error = queryError;
            }
            else
            {
                entry.RemoteCommit = remoteCommit;
                if (entry.PinnedCommit == remoteCommit)
                {
                    entry.State = PackageUpstreamState::UpToDate;
                    entry.Summary = entry.Name + ": up to date (" + ShortCommit(remoteCommit) + ")";
                }
                else
                {
                    entry.State = PackageUpstreamState::UpdateAvailable;
                    entry.LatestRef = entry.Ref;
                    entry.Summary = entry.Name + ": " + ShortCommit(remoteCommit) +
                                    " available on '" + entry.Ref + "' (pinned " +
                                    ShortCommit(entry.PinnedCommit) + ")";
                }
            }
        }

        if (entry.State == PackageUpstreamState::UpdateAvailable)
        {
            ++updateCount;
            if (firstUpdateSummary.empty())
                firstUpdateSummary = entry.Summary;
        }
        else if (entry.State == PackageUpstreamState::UpToDate)
        {
            ++upToDateCount;
        }
        else if (entry.State == PackageUpstreamState::Error)
        {
            ++errorCount;
            if (firstError.empty())
                firstError = entry.Name + ": " + entry.Error;
        }

        outResult.Upstreams.push_back(std::move(entry));
    }

    if (updateCount > 0)
    {
        outResult.Error = firstError;
        outResult.State = PackageUpstreamState::UpdateAvailable;
        outResult.Summary = packageName + ": " + std::to_string(updateCount) +
                            " upstream update(s) available — " + firstUpdateSummary;
    }
    else if (errorCount == 0 && upToDateCount == static_cast<int>(outResult.Upstreams.size()))
    {
        outResult.State = PackageUpstreamState::UpToDate;
        outResult.Summary = packageName + ": up to date with upstream";
    }
    else if (errorCount > 0)
    {
        outResult.State = PackageUpstreamState::Error;
        outResult.Error = firstError;
        outResult.Summary = packageName + ": upstream check failed — " + firstError;
    }
    else
    {
        outResult.State = PackageUpstreamState::Unknown;
        outResult.Summary = packageName + ": upstream status unknown";
    }

    return true;
}

} // namespace GameEngine
