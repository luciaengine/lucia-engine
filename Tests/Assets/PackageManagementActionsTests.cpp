// Package Manager panel actions (Add / Remove / Re-pin / Relocate) against
// real temp manifests + lock files: exact JSON out for the mutation helpers,
// flow-level validation (name matching, duplicate guards, git-vs-file
// classification), and one env-gated LIVE git end-to-end against the real
// GameEngine-Packages repo.

#include "Assets/Packages/PackageGitFetcher.h"
#include "Assets/Packages/PackageManagementActions.h"
#include "Assets/Packages/PackageManifest.h"
#include "AssetCore/PathNormalization.h"
#include "Assets/Packages/PackageResolver.h"
#include "Assets/Packages/PackagesLockFile.h"
#include "Assets/Packages/ProjectPackagesManifest.h"
#include "Core/ApplicationPaths.h"
#include "Engine/Build/CancellableShellProcess.h"
#include "TestTempDir.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>

using namespace GameEngine;

namespace
{

namespace fs = std::filesystem;

void WriteTextFile(const fs::path& p, const std::string& contents)
{
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out << contents;
}

std::string ReadTextFile(const fs::path& p)
{
    std::ifstream in(p, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return text;
}

void WritePackageJson(const fs::path& dir, const std::string& name, const std::string& version)
{
    WriteTextFile(dir / "package.json",
                  "{ \"name\": \"" + name + "\", \"version\": \"" + version + "\" }");
}

fs::path ManifestOf(const fs::path& projectRoot) { return projectRoot / "Packages" / "manifest.json"; }
fs::path LockOf(const fs::path& projectRoot)
{
    return projectRoot / "Packages" / kPackagesLockFileName;
}

void SetEnvVar(const char* name, const char* value)
{
#if defined(_WIN32)
    _putenv_s(name, value ? value : "");
#else
    if (value)
        setenv(name, value, 1);
    else
        unsetenv(name);
#endif
}

class ScopedPackageCacheDir
{
  public:
    explicit ScopedPackageCacheDir(const fs::path& dir)
    {
        std::error_code ec;
        fs::create_directories(dir, ec);
        SetEnvVar("GE_PACKAGE_CACHE_DIR", dir.string().c_str());
    }
    ~ScopedPackageCacheDir() { SetEnvVar("GE_PACKAGE_CACHE_DIR", nullptr); }
};

} // namespace

// ---------------------------------------------------------------------------
// Add / Remove input classification
// ---------------------------------------------------------------------------

TEST(PackageAddInput, ClassifiesGitVsLocal)
{
    EXPECT_TRUE(IsGitAddInput("git+https://github.com/a/b.git#v1"));
    EXPECT_TRUE(IsGitAddInput("https://github.com/a/b.git#v1"));
    EXPECT_FALSE(IsGitAddInput("C:/Packages/MyPack"));
    EXPECT_FALSE(IsGitAddInput("../SharedPackages/OceanPack"));
    EXPECT_FALSE(IsGitAddInput("file:../SharedPackages/OceanPack"));
}

// ---------------------------------------------------------------------------
// Add local
// ---------------------------------------------------------------------------

TEST(PackageAddLocal, CreatesManifestWithExactJsonForEmbeddedDir)
{
    const fs::path root = TestUtils::MakeUniqueTempDirectory("pkgadd_embedded");
    const fs::path project = root / "project";
    WritePackageJson(project / "Packages" / "pkg-a", "pkg-a", "1.0.0");

    PackageAddResult result;
    std::string error;
    // Absolute path to <project>/Packages/<name> canonicalizes to "embedded".
    ASSERT_TRUE(AddLocalPackageToProject(project, (project / "Packages" / "pkg-a").string(),
                                         result, error))
        << error;
    EXPECT_EQ(result.Name, "pkg-a");
    EXPECT_EQ(result.Spec, "embedded");

    EXPECT_EQ(ReadTextFile(ManifestOf(project)),
              "{\n  \"dependencies\": {\n    \"pkg-a\": \"embedded\"\n  }\n}\n");

    // Duplicate add fails loudly.
    EXPECT_FALSE(AddLocalPackageToProject(project, (project / "Packages" / "pkg-a").string(),
                                          result, error));
    EXPECT_NE(error.find("already declared"), std::string::npos) << error;

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(PackageAddLocal, RelativePathResolvesAgainstPackagesDirAndStaysRelative)
{
    const fs::path root = TestUtils::MakeUniqueTempDirectory("pkgadd_rel");
    const fs::path project = root / "project";
    WritePackageJson(root / "SharedPackages" / "OceanPack", "ocean-pack", "2.0.0");
    fs::create_directories(project / "Packages");

    PackageAddResult result;
    std::string error;
    ASSERT_TRUE(AddLocalPackageToProject(project, "../../SharedPackages/OceanPack", result, error))
        << error;
    EXPECT_EQ(result.Name, "ocean-pack");
    EXPECT_EQ(result.Spec, "file:../../SharedPackages/OceanPack");

    ProjectPackagesManifest manifest;
    ASSERT_TRUE(TryLoadProjectPackagesManifest(ManifestOf(project), manifest, error)) << error;
    EXPECT_EQ(manifest.Dependencies.at("ocean-pack"), "file:../../SharedPackages/OceanPack");

    // The written spec must round-trip through the resolver.
    const PackageResolution res = PackageResolver::Resolve(project, root / "no-engine-packages");
    ASSERT_TRUE(res.Errors.empty()) << (res.Errors.empty() ? "" : res.Errors.front());
    ASSERT_EQ(res.MountOrder.size(), 1u);
    EXPECT_EQ(res.MountOrder.front().Manifest.Name, "ocean-pack");

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(PackageAddLocal, MissingPackageJsonAndFilePrefixHandling)
{
    const fs::path root = TestUtils::MakeUniqueTempDirectory("pkgadd_bad");
    const fs::path project = root / "project";
    fs::create_directories(project / "Packages");
    fs::create_directories(root / "NotAPackage");

    PackageAddResult result;
    std::string error;
    EXPECT_FALSE(AddLocalPackageToProject(project, (root / "NotAPackage").string(), result, error));
    EXPECT_NE(error.find("no package.json"), std::string::npos) << error;
    EXPECT_FALSE(fs::exists(ManifestOf(project))) << "failed add must not create a manifest";

    // A pasted "file:<path>" spec is accepted and normalized.
    WritePackageJson(root / "Ext" / "ToolPack", "tool-pack", "0.3.0");
    ASSERT_TRUE(AddLocalPackageToProject(
        project, "file:" + (root / "Ext" / "ToolPack").generic_string(), result, error))
        << error;
    EXPECT_EQ(result.Name, "tool-pack");
    EXPECT_EQ(result.Spec, "file:" + (root / "Ext" / "ToolPack").generic_string());

    std::error_code ec;
    fs::remove_all(root, ec);
}

// ---------------------------------------------------------------------------
// Remove
// ---------------------------------------------------------------------------

TEST(PackageRemove, DropsDependencyDisabledEntryAndLockPin)
{
    const fs::path root = TestUtils::MakeUniqueTempDirectory("pkgremove");
    const fs::path project = root / "project";
    WriteTextFile(ManifestOf(project),
                  "{\n"
                  "  \"dependencies\": {\n"
                  "    \"git-pack\": \"git+https://host/repo.git#v1.0.0\",\n"
                  "    \"local-pack\": \"embedded\"\n"
                  "  },\n"
                  "  \"disabled\": [\"git-pack\"],\n"
                  "  \"customField\": 42\n"
                  "}\n");
    PackagesLock lock;
    PackagesLockEntry entry;
    entry.Spec = "git+https://host/repo.git#v1.0.0";
    entry.Url = "https://host/repo.git";
    entry.Ref = "v1.0.0";
    entry.Commit = "0123456789abcdef0123456789abcdef01234567";
    entry.Version = "1.0.0";
    entry.Integrity = "fnv1a64-0000000000000000";
    lock.Packages.emplace("git-pack", entry);
    ASSERT_TRUE(SavePackagesLock(LockOf(project), lock));

    std::string error;
    ASSERT_TRUE(RemovePackageFromProject(project, "git-pack", error)) << error;

    ProjectPackagesManifest manifest;
    ASSERT_TRUE(TryLoadProjectPackagesManifest(ManifestOf(project), manifest, error)) << error;
    EXPECT_EQ(manifest.Dependencies.count("git-pack"), 0u);
    EXPECT_EQ(manifest.Dependencies.count("local-pack"), 1u);
    EXPECT_TRUE(manifest.Disabled.empty());
    EXPECT_NE(ReadTextFile(ManifestOf(project)).find("customField"), std::string::npos)
        << "unrelated manifest fields must survive the rewrite";

    // The dead pin is dropped NOW — resolver lock hygiene only runs when
    // another git dependency loads the lock, which may never happen.
    PackagesLock after;
    ASSERT_TRUE(TryLoadPackagesLock(LockOf(project), after, error)) << error;
    EXPECT_TRUE(after.Packages.empty());

    // Removing the last dependency drops the whole dependencies object.
    ASSERT_TRUE(RemovePackageFromProject(project, "local-pack", error)) << error;
    EXPECT_EQ(ReadTextFile(ManifestOf(project)).find("\"dependencies\""), std::string::npos);

    // Unknown name = loud failure.
    EXPECT_FALSE(RemovePackageFromProject(project, "nope", error));
    EXPECT_NE(error.find("not declared"), std::string::npos) << error;

    std::error_code ec;
    fs::remove_all(root, ec);
}

// ---------------------------------------------------------------------------
// Re-pin
// ---------------------------------------------------------------------------

TEST(PackageRepin, SwapsRefPreservesSubdirAndDropsPin)
{
    const fs::path root = TestUtils::MakeUniqueTempDirectory("pkgrepin");
    const fs::path project = root / "project";
    const std::string spec =
        "git+https://github.com/Lunarsong/GameEngine-Packages.git#v0.1.0&path=packages/sample-water";
    WriteTextFile(ManifestOf(project),
                  "{ \"dependencies\": { \"sample-water\": \"" + spec + "\" } }");
    PackagesLock lock;
    PackagesLockEntry entry;
    entry.Spec = spec;
    entry.Url = "https://github.com/Lunarsong/GameEngine-Packages.git";
    entry.Ref = "v0.1.0";
    entry.Commit = "0123456789abcdef0123456789abcdef01234567";
    entry.Version = "0.1.0";
    entry.Integrity = "fnv1a64-0000000000000000";
    lock.Packages.emplace("sample-water", entry);
    ASSERT_TRUE(SavePackagesLock(LockOf(project), lock));

    std::string error;
    ASSERT_TRUE(RepinGitPackageToRef(project, "sample-water", "v0.2.1", error)) << error;

    ProjectPackagesManifest manifest;
    ASSERT_TRUE(TryLoadProjectPackagesManifest(ManifestOf(project), manifest, error)) << error;
    EXPECT_EQ(manifest.Dependencies.at("sample-water"),
              "git+https://github.com/Lunarsong/GameEngine-Packages.git#v0.2.1"
              "&path=packages/sample-water");

    PackagesLock after;
    ASSERT_TRUE(TryLoadPackagesLock(LockOf(project), after, error)) << error;
    EXPECT_TRUE(after.Packages.empty()) << "re-pin must drop the stale pin";

    // Re-pinning to the SAME ref is "update to latest on ref": the spec text
    // is unchanged but the pin must still be dropped.
    ASSERT_TRUE(UpsertPackagesLockEntry(LockOf(project), "sample-water", entry, error)) << error;
    ASSERT_TRUE(RepinGitPackageToRef(project, "sample-water", "v0.2.1", error)) << error;
    ASSERT_TRUE(TryLoadPackagesLock(LockOf(project), after, error)) << error;
    EXPECT_TRUE(after.Packages.empty());

    // Guard rails: bad refs and non-git dependencies.
    EXPECT_FALSE(RepinGitPackageToRef(project, "sample-water", "v1#oops", error));
    EXPECT_FALSE(RepinGitPackageToRef(project, "sample-water", "", error));
    WriteTextFile(ManifestOf(project), "{ \"dependencies\": { \"local\": \"embedded\" } }");
    EXPECT_FALSE(RepinGitPackageToRef(project, "local", "v1", error));
    EXPECT_NE(error.find("not a git dependency"), std::string::npos) << error;

    std::error_code ec;
    fs::remove_all(root, ec);
}

// ---------------------------------------------------------------------------
// Relocate
// ---------------------------------------------------------------------------

TEST(PackageRelocate, ValidatesNameAndRewritesPath)
{
    const fs::path root = TestUtils::MakeUniqueTempDirectory("pkgrelocate");
    const fs::path project = root / "project";
    WriteTextFile(ManifestOf(project),
                  "{ \"dependencies\": { \"tool-pack\": \"file:../Gone/ToolPack\" } }");

    // Wrong package name => refused, manifest untouched.
    WritePackageJson(root / "Elsewhere" / "WrongPack", "other-pack", "1.0.0");
    std::string error;
    EXPECT_FALSE(RelocatePackageInProject(project, "tool-pack", root / "Elsewhere" / "WrongPack",
                                          error));
    EXPECT_NE(error.find("names 'other-pack'"), std::string::npos) << error;
    ProjectPackagesManifest manifest;
    ASSERT_TRUE(TryLoadProjectPackagesManifest(ManifestOf(project), manifest, error)) << error;
    EXPECT_EQ(manifest.Dependencies.at("tool-pack"), "file:../Gone/ToolPack");

    // Outside the project => absolute path, in the spelling the caller gave
    // (the mount-root rule: no symlink resolution), so a manifest never bakes
    // in a resolved volume path the user did not type.
    WritePackageJson(root / "Elsewhere" / "ToolPack", "tool-pack", "1.0.0");
    ASSERT_TRUE(RelocatePackageInProject(project, "tool-pack", root / "Elsewhere" / "ToolPack",
                                         error))
        << error;
    ASSERT_TRUE(TryLoadProjectPackagesManifest(ManifestOf(project), manifest, error)) << error;
    {
        const fs::path expected = AssetPaths::NormalizeMountRoot(root / "Elsewhere" / "ToolPack");
        EXPECT_EQ(manifest.Dependencies.at("tool-pack"), "file:" + expected.generic_string());
    }

    // Inside the project => relative to Packages/.
    WritePackageJson(project / "Vendor" / "ToolPack", "tool-pack", "1.0.0");
    ASSERT_TRUE(RelocatePackageInProject(project, "tool-pack", project / "Vendor" / "ToolPack",
                                         error))
        << error;
    ASSERT_TRUE(TryLoadProjectPackagesManifest(ManifestOf(project), manifest, error)) << error;
    EXPECT_EQ(manifest.Dependencies.at("tool-pack"), "file:../Vendor/ToolPack");

    // The embedded location canonicalizes to "embedded".
    WritePackageJson(project / "Packages" / "tool-pack", "tool-pack", "1.0.0");
    ASSERT_TRUE(RelocatePackageInProject(project, "tool-pack", project / "Packages" / "tool-pack",
                                         error))
        << error;
    ASSERT_TRUE(TryLoadProjectPackagesManifest(ManifestOf(project), manifest, error)) << error;
    EXPECT_EQ(manifest.Dependencies.at("tool-pack"), "embedded");

    // Git dependencies cannot be relocated.
    WriteTextFile(ManifestOf(project),
                  "{ \"dependencies\": { \"g\": \"git+https://host/r.git#v1\" } }");
    EXPECT_FALSE(RelocatePackageInProject(project, "g", root / "Elsewhere" / "ToolPack", error));
    EXPECT_NE(error.find("re-pin"), std::string::npos) << error;

    std::error_code ec;
    fs::remove_all(root, ec);
}

// ---------------------------------------------------------------------------
// Lock entry helpers: exact JSON out
// ---------------------------------------------------------------------------

TEST(PackagesLockEntryEdit, UpsertAndRemoveRoundTrip)
{
    const fs::path root = TestUtils::MakeUniqueTempDirectory("pkglock_edit");
    const fs::path lockFile = root / "Packages" / kPackagesLockFileName;

    PackagesLockEntry entry;
    entry.Spec = "git+https://host/repo.git#v1";
    entry.Url = "https://host/repo.git";
    entry.Ref = "v1";
    entry.Commit = "0123456789abcdef0123456789abcdef01234567";
    entry.Version = "1.0.0";
    entry.Integrity = "fnv1a64-0000000000000000";

    std::string error;
    ASSERT_TRUE(UpsertPackagesLockEntry(lockFile, "p", entry, error)) << error;
    EXPECT_EQ(ReadTextFile(lockFile),
              "{\n"
              "  \"packages\": {\n"
              "    \"p\": {\n"
              "      \"commit\": \"0123456789abcdef0123456789abcdef01234567\",\n"
              "      \"integrity\": \"fnv1a64-0000000000000000\",\n"
              "      \"ref\": \"v1\",\n"
              "      \"spec\": \"git+https://host/repo.git#v1\",\n"
              "      \"url\": \"https://host/repo.git\",\n"
              "      \"version\": \"1.0.0\"\n"
              "    }\n"
              "  },\n"
              "  \"version\": 1\n"
              "}\n");

    // Removing an absent entry (or from a missing file) is quiet success.
    ASSERT_TRUE(RemovePackagesLockEntry(lockFile, "not-there", error)) << error;
    ASSERT_TRUE(RemovePackagesLockEntry(root / "nope" / "lock.json", "p", error)) << error;

    ASSERT_TRUE(RemovePackagesLockEntry(lockFile, "p", error)) << error;
    PackagesLock after;
    ASSERT_TRUE(TryLoadPackagesLock(lockFile, after, error)) << error;
    EXPECT_TRUE(after.Packages.empty());

    std::error_code ec;
    fs::remove_all(root, ec);
}

// ---------------------------------------------------------------------------
// Remote ref query: the sha fast-path needs no git and no network
// ---------------------------------------------------------------------------

TEST(GitRemoteRefQuery, FullShaIsItsOwnPin)
{
    std::string commit;
    std::string error;
    const std::string sha = "0123456789abcdef0123456789abcdef01234567";
    ASSERT_TRUE(QueryGitRemoteRefCommit("git", "https://example.invalid/repo.git", sha, commit,
                                        error))
        << error;
    EXPECT_EQ(commit, sha);
}

// ---------------------------------------------------------------------------
// Manifest upstream metadata parsing & validation
// ---------------------------------------------------------------------------

TEST(PackageUpstreamManifest, ParsesSingleMultiAndTagUpstreams)
{
    const fs::path dummy = "pkg/package.json";
    PackageManifest manifest;
    std::string error;

    ASSERT_TRUE(TryParsePackageManifest(
        R"({
          "name": "single-ref",
          "version": "1.0.0",
          "upstream": {
            "url": "https://github.com/example/cool-lib.git",
            "commit": "0123456789abcdef0123456789abcdef01234567"
          }
        })",
        dummy, manifest, error))
        << error;
    ASSERT_EQ(manifest.Upstreams.size(), 1u);
    EXPECT_EQ(manifest.Upstreams[0].Name, "cool-lib");
    EXPECT_EQ(manifest.Upstreams[0].Ref, "HEAD");
    EXPECT_EQ(manifest.Upstreams[0].Track, "ref");
    EXPECT_EQ(manifest.Upstreams[0].Commit, "0123456789abcdef0123456789abcdef01234567");

    ASSERT_TRUE(TryParsePackageManifest(
        R"({
          "name": "single-tag",
          "version": "1.0.0",
          "upstream": {
            "url": "https://github.com/example/sdk.git",
            "ref": "v1.1.4",
            "version": "1.1.4",
            "track": "tags"
          }
        })",
        dummy, manifest, error))
        << error;
    ASSERT_EQ(manifest.Upstreams.size(), 1u);
    EXPECT_EQ(manifest.Upstreams[0].Track, "tags");
    EXPECT_EQ(manifest.Upstreams[0].Version, "1.1.4");
    EXPECT_EQ(manifest.Upstreams[0].Ref, "v1.1.4");

    ASSERT_TRUE(TryParsePackageManifest(
        R"({
          "name": "multi-upstream",
          "version": "1.0.0",
          "upstreams": [
            {
              "name": "js-core",
              "url": "https://github.com/example/js-core.git",
              "commit": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
            },
            {
              "name": "native-core",
              "url": "https://github.com/example/native-core.git",
              "ref": "main",
              "commit": "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
            }
          ]
        })",
        dummy, manifest, error))
        << error;
    ASSERT_EQ(manifest.Upstreams.size(), 2u);
    EXPECT_EQ(manifest.Upstreams[0].Name, "js-core");
    EXPECT_EQ(manifest.Upstreams[1].Name, "native-core");
    EXPECT_EQ(manifest.Upstreams[1].Ref, "main");
}

TEST(PackageUpstreamManifest, RejectsInvalidUpstreamDefinitions)
{
    const fs::path dummy = "pkg/package.json";
    PackageManifest manifest;
    std::string error;

    // Both upstream and upstreams
    EXPECT_FALSE(TryParsePackageManifest(
        R"({
          "name": "both",
          "version": "1.0.0",
          "upstream": { "url": "https://example.com/a.git", "commit": "0123456789abcdef0123456789abcdef01234567" },
          "upstreams": [{ "url": "https://example.com/b.git", "commit": "0123456789abcdef0123456789abcdef01234567" }]
        })",
        dummy, manifest, error));

    // Leading dash in URL (option injection guard)
    EXPECT_FALSE(TryParsePackageManifest(
        R"({
          "name": "dash-url",
          "version": "1.0.0",
          "upstream": { "url": "--upload-pack=evil", "commit": "0123456789abcdef0123456789abcdef01234567" }
        })",
        dummy, manifest, error));

    EXPECT_FALSE(TryParsePackageManifest(
        R"({"name":"private-url","version":"1.0.0",
            "upstream":{"url":"https://user@example.com/lib.git","version":"1.0.0"}})",
        dummy, manifest, error));
    EXPECT_EQ(error.find("user@"), std::string::npos);

    // Invalid commit length
    EXPECT_FALSE(TryParsePackageManifest(
        R"({
          "name": "short-sha",
          "version": "1.0.0",
          "upstream": { "url": "https://example.com/a.git", "commit": "012345" }
        })",
        dummy, manifest, error));

    // Missing commit for track=ref
    EXPECT_FALSE(TryParsePackageManifest(
        R"({
          "name": "no-commit",
          "version": "1.0.0",
          "upstream": { "url": "https://example.com/a.git", "track": "ref" }
        })",
        dummy, manifest, error));

    // Invalid track mode
    EXPECT_FALSE(TryParsePackageManifest(
        R"({
          "name": "bad-track",
          "version": "1.0.0",
          "upstream": { "url": "https://example.com/a.git", "track": "magic", "version": "1.0.0" }
        })",
        dummy, manifest, error));
}

TEST(PackageUpstreamManifest, BundledEnginePackagesParseAndExposeUpstreams)
{
    const fs::path packagesDir =
        ApplicationPaths::GetExecutableDirectory() / "TestData" / "Packages";
    ASSERT_TRUE(fs::is_directory(packagesDir)) << packagesDir;

    std::set<std::string> withUpstreams;
    for (const auto& entry : fs::directory_iterator(packagesDir))
    {
        if (!entry.is_directory())
            continue;
        const fs::path manifestPath = entry.path() / "package.json";
        if (!fs::is_regular_file(manifestPath))
            continue;
        PackageManifest manifest;
        std::string error;
        ASSERT_TRUE(TryLoadPackageManifest(manifestPath, manifest, error))
            << manifestPath << ": " << error;
        if (!manifest.Upstreams.empty())
            withUpstreams.insert(manifest.Name);
    }

    for (const char* expected : {
             "allweather",
             "procthreetree",
             "foil",
             "tinynedo",
             "editroom",
             "compositor",
             "depth-of-field",
             "film-simulation",
         })
    {
        EXPECT_EQ(withUpstreams.count(expected), 1u)
            << "expected bundled package '" << expected << "' to declare upstream metadata";
    }
}

// ---------------------------------------------------------------------------
// Offline upstream checks against local bare git repositories
// ---------------------------------------------------------------------------

namespace
{

std::string RunGitOrFail(const std::vector<std::string>& args)
{
    const ShellProcessResult res =
        RunProcessCaptured("git", args, std::chrono::milliseconds(15000));
    EXPECT_EQ(res.exitCode, 0) << res.output;
    std::string out = res.output;
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' '))
        out.pop_back();
    return out;
}

struct LocalGitRepo
{
    fs::path BareDir;
    fs::path WorkDir;
    std::string Url;
    std::string FirstCommit;
};

LocalGitRepo CreateLocalGitRepo(const fs::path& parent, const std::string& name)
{
    LocalGitRepo repo;
    repo.BareDir = parent / (name + ".git");
    repo.WorkDir = parent / (name + "-work");
    fs::create_directories(repo.BareDir);
    fs::create_directories(repo.WorkDir);

    RunGitOrFail({"init", "--bare", "-q", repo.BareDir.string()});
    RunGitOrFail({"init", "-q", "-b", "main", repo.WorkDir.string()});
    RunGitOrFail({"-C", repo.WorkDir.string(), "config", "user.email", "test@example.invalid"});
    RunGitOrFail({"-C", repo.WorkDir.string(), "config", "user.name", "Test User"});
    WriteTextFile(repo.WorkDir / "README.md", "v1\n");
    RunGitOrFail({"-C", repo.WorkDir.string(), "add", "README.md"});
    RunGitOrFail({"-C", repo.WorkDir.string(), "commit", "-q", "-m", "initial"});
    RunGitOrFail({"-C", repo.WorkDir.string(), "remote", "add", "origin", repo.BareDir.string()});
    RunGitOrFail({"-C", repo.WorkDir.string(), "push", "-q", "origin", "main"});
    RunGitOrFail({"-C", repo.BareDir.string(), "symbolic-ref", "HEAD", "refs/heads/main"});
    repo.FirstCommit = RunGitOrFail({"-C", repo.WorkDir.string(), "rev-parse", "HEAD"});
    repo.Url = "file://" + repo.BareDir.generic_string();
    return repo;
}

std::string PushNewCommit(const LocalGitRepo& repo, const std::string& content)
{
    WriteTextFile(repo.WorkDir / "README.md", content);
    RunGitOrFail({"-C", repo.WorkDir.string(), "add", "README.md"});
    RunGitOrFail({"-C", repo.WorkDir.string(), "commit", "-q", "-m", "update"});
    RunGitOrFail({"-C", repo.WorkDir.string(), "push", "-q", "origin", "main"});
    return RunGitOrFail({"-C", repo.WorkDir.string(), "rev-parse", "HEAD"});
}

void PushTag(const LocalGitRepo& repo, const std::string& tag, bool annotated = false)
{
    if (annotated)
        RunGitOrFail({"-C", repo.WorkDir.string(), "tag", "-a", tag, "-m", tag});
    else
        RunGitOrFail({"-C", repo.WorkDir.string(), "tag", tag});
    RunGitOrFail({"-C", repo.WorkDir.string(), "push", "-q", "origin", tag});
}

} // namespace

TEST(PackageUpstreamVersion, ComparesPrereleaseIdentifiersInOrder)
{
    const char* versions[] = {"1.0.0-rc", "1.0.0-rc.2", "1.0.0-rc.10",
                              "1.0.0-rc.99999999999999999999", "1.0.0-rc.100000000000000000000",
                              "1.0.0-rc.1a", "1.0.0-rc.a", "1.0.0"};
    PackageVersion previous;
    for (const char* text : versions)
    {
        PackageVersion current;
        ASSERT_TRUE(PackageVersion::TryParse(text, current)) << text;
        EXPECT_LT(previous.Compare(current), 0) << text;
        EXPECT_GT(current.Compare(previous), 0) << text;
        EXPECT_EQ(current.Compare(current), 0) << text;
        previous = current;
    }
}

TEST(PackageUpstreamCheckOffline, OrdersNumericPrereleaseIdentifiers)
{
    std::string gitExe;
    std::string error;
    if (!TryFindGitExecutable(gitExe, error))
        GTEST_SKIP() << error;

    const fs::path root = TestUtils::MakeUniqueTempDirectory("pkg_prerelease");
    const LocalGitRepo repo = CreateLocalGitRepo(root, "sample");
    PushTag(repo, "v1.0.0-rc.2");
    const std::string next = PushNewCommit(repo, "next\n");
    PushTag(repo, "v1.0.0-rc.10", true);

    PackageUpstreamCheckResult result;
    ASSERT_TRUE(CheckGitRemoteRefForUpdates("sample", repo.Url, "v1.0.0-rc.2", repo.FirstCommit, result, error))
        << error;
    ASSERT_EQ(result.Upstreams.size(), 1u);
    EXPECT_EQ(result.State, PackageUpstreamState::UpdateAvailable);
    EXPECT_EQ(result.Upstreams[0].LatestRef, "v1.0.0-rc.10");
    EXPECT_EQ(result.Upstreams[0].RemoteCommit, next);

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(PackageUpstreamCheckOffline, ResolvesExactRefsAndPeelsOnlyTheSelectedTag)
{
    std::string gitExe;
    std::string error;
    if (!TryFindGitExecutable(gitExe, error))
        GTEST_SKIP() << error;

    const fs::path root = TestUtils::MakeUniqueTempDirectory("pkg_exact_refs");
    const LocalGitRepo repo = CreateLocalGitRepo(root, "sample");
    PushTag(repo, "nested/main", true);
    PushTag(repo, "nested/missing");
    const std::string next = PushNewCommit(repo, "next\n");
    std::string commit;
    ASSERT_TRUE(QueryGitRemoteRefCommit(gitExe, repo.Url, "main", commit, error)) << error;
    EXPECT_EQ(commit, next);
    EXPECT_FALSE(QueryGitRemoteRefCommit(gitExe, repo.Url, "missing", commit, error));

    RunGitOrFail({"-C", repo.WorkDir.string(), "tag", "-a", "main", repo.FirstCommit, "-m", "old"});
    RunGitOrFail({"-C", repo.WorkDir.string(), "push", "-q", "origin", "refs/tags/main"});
    ASSERT_TRUE(QueryGitRemoteRefCommit(gitExe, repo.Url, "refs/heads/main", commit, error)) << error;
    EXPECT_EQ(commit, next);
    ASSERT_TRUE(QueryGitRemoteRefCommit(gitExe, repo.Url, "refs/tags/main", commit, error)) << error;
    EXPECT_EQ(commit, repo.FirstCommit);
    ASSERT_TRUE(QueryGitRemoteRefCommit(gitExe, repo.Url, "main", commit, error)) << error;
    EXPECT_EQ(commit, repo.FirstCommit);

    RunGitOrFail({"-C", repo.WorkDir.string(), "fetch", "-q", "origin", "main"});
    EXPECT_EQ(commit, RunGitOrFail({"-C", repo.WorkDir.string(), "rev-parse", "FETCH_HEAD^{commit}"}));

    RunGitOrFail({"-C", repo.WorkDir.string(), "push", "-q", "origin", "HEAD:refs/heads/v1.0.0"});
    PushTag(repo, "v2.0.0");
    PackageUpstreamCheckResult result;
    ASSERT_TRUE(CheckGitRemoteRefForUpdates("sample", repo.Url, "v1.0.0", next, result, error)) << error;
    EXPECT_EQ(result.State, PackageUpstreamState::UpToDate);

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(PackageUpstreamCheckOffline, DetectsBranchCommitAndSemverTagUpdatesForGitRefs)
{
    std::string gitExe;
    std::string gitErr;
    if (!TryFindGitExecutable(gitExe, gitErr))
        GTEST_SKIP() << gitErr;

    const fs::path root = TestUtils::MakeUniqueTempDirectory("pkg_upstream_git");
    const LocalGitRepo repo = CreateLocalGitRepo(root, "sample");
    PushTag(repo, "v0.1.0", /*annotated=*/true);

    PackageUpstreamCheckResult result;
    std::string error;

    // Matching branch commit -> UpToDate
    ASSERT_TRUE(CheckGitRemoteRefForUpdates("sample", repo.Url, "main", repo.FirstCommit, result,
                                            error))
        << error;
    EXPECT_EQ(result.State, PackageUpstreamState::UpToDate);

    // Matching tag -> UpToDate (ignore non-semver and older tags)
    PushTag(repo, "notes");
    PushTag(repo, "v0.0.9");
    ASSERT_TRUE(CheckGitRemoteRefForUpdates("sample", repo.Url, "v0.1.0", repo.FirstCommit, result,
                                            error))
        << error;
    EXPECT_EQ(result.State, PackageUpstreamState::UpToDate);

    // Push a new commit on main -> branch check sees UpdateAvailable
    const std::string secondCommit = PushNewCommit(repo, "v2\n");
    ASSERT_TRUE(CheckGitRemoteRefForUpdates("sample", repo.Url, "main", repo.FirstCommit, result,
                                            error))
        << error;
    EXPECT_EQ(result.State, PackageUpstreamState::UpdateAvailable);
    ASSERT_EQ(result.Upstreams.size(), 1u);
    EXPECT_EQ(result.Upstreams[0].PinnedCommit, repo.FirstCommit);
    EXPECT_EQ(result.Upstreams[0].RemoteCommit, secondCommit);
    EXPECT_EQ(result.Upstreams[0].LatestRef, "main");

    // Push newer semver tag -> tag-pinned check discovers v0.2.0
    PushTag(repo, "v0.2.0", /*annotated=*/true);
    ASSERT_TRUE(CheckGitRemoteRefForUpdates("sample", repo.Url, "v0.1.0", repo.FirstCommit, result,
                                            error))
        << error;
    EXPECT_EQ(result.State, PackageUpstreamState::UpdateAvailable);
    ASSERT_EQ(result.Upstreams.size(), 1u);
    EXPECT_EQ(result.Upstreams[0].LatestRef, "v0.2.0");
    EXPECT_EQ(result.Upstreams[0].LatestVersion, "0.2.0");
    EXPECT_EQ(result.Upstreams[0].RemoteCommit, secondCommit);

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(PackageUpstreamCheckOffline, ChecksManifestRefTagMultiAndBadRemotes)
{
    std::string gitExe;
    std::string gitErr;
    if (!TryFindGitExecutable(gitExe, gitErr))
        GTEST_SKIP() << gitErr;

    const fs::path root = TestUtils::MakeUniqueTempDirectory("pkg_upstream_manifest");
    const LocalGitRepo repoA = CreateLocalGitRepo(root, "repo-a");
    const LocalGitRepo repoB = CreateLocalGitRepo(root, "repo-b");
    PushTag(repoB, "v1.1.3");

    PackageUpstreamSource srcA;
    srcA.Name = "repo-a";
    srcA.Url = repoA.Url;
    srcA.Ref = "HEAD";
    srcA.Commit = repoA.FirstCommit;
    srcA.Track = "ref";

    PackageUpstreamSource srcB;
    srcB.Name = "repo-b";
    srcB.Url = repoB.Url;
    srcB.Ref = "v1.1.3";
    srcB.Version = "1.1.3";
    srcB.Track = "tags";

    PackageUpstreamCheckResult result;
    std::string error;

    // Both up to date
    ASSERT_TRUE(CheckManifestUpstreamsForUpdates("combo", {srcA, srcB}, result, error)) << error;
    EXPECT_EQ(result.State, PackageUpstreamState::UpToDate);
    ASSERT_EQ(result.Upstreams.size(), 2u);
    EXPECT_EQ(result.Upstreams[0].State, PackageUpstreamState::UpToDate);
    EXPECT_EQ(result.Upstreams[1].State, PackageUpstreamState::UpToDate);

    // Advance only repoB with a new semver tag (repoA stays up to date)
    PushNewCommit(repoB, "v1.1.4\n");
    PushTag(repoB, "v1.1.4");
    PushTag(repoB, "not-a-version");
    PushTag(repoB, "v2.0.0-beta.1");
    ASSERT_TRUE(CheckManifestUpstreamsForUpdates("combo", {srcA, srcB}, result, error)) << error;
    EXPECT_EQ(result.State, PackageUpstreamState::UpdateAvailable);
    ASSERT_EQ(result.Upstreams.size(), 2u);
    EXPECT_EQ(result.Upstreams[0].State, PackageUpstreamState::UpToDate);
    EXPECT_EQ(result.Upstreams[1].State, PackageUpstreamState::UpdateAvailable);
    EXPECT_EQ(result.Upstreams[1].LatestRef, "v1.1.4");
    EXPECT_EQ(result.Upstreams[1].LatestVersion, "1.1.4");

    // Bad/missing local remote records Error without failing the process
    PackageUpstreamSource bad;
    bad.Name = "missing";
    bad.Url = "file://" + (root / "does-not-exist.git").generic_string();
    bad.Ref = "HEAD";
    bad.Commit = repoA.FirstCommit;
    bad.Track = "ref";
    ASSERT_TRUE(CheckManifestUpstreamsForUpdates("broken", {bad}, result, error)) << error;
    EXPECT_EQ(result.State, PackageUpstreamState::Error);
    ASSERT_EQ(result.Upstreams.size(), 1u);
    EXPECT_FALSE(result.Upstreams[0].Error.empty());

    ASSERT_TRUE(CheckManifestUpstreamsForUpdates("partial", {bad, srcB}, result, error)) << error;
    EXPECT_EQ(result.State, PackageUpstreamState::UpdateAvailable);
    EXPECT_FALSE(result.Error.empty());
    ASSERT_EQ(result.Upstreams.size(), 2u);
    EXPECT_EQ(result.Upstreams[0].State, PackageUpstreamState::Error);
    EXPECT_EQ(result.Upstreams[1].LatestVersion, "1.1.4");

    std::error_code ec;
    fs::remove_all(root, ec);
}

// ---------------------------------------------------------------------------
// LIVE git end-to-end (opt-in: set GE_GIT_E2E=1; requires git + network):
// add by tag -> lock pinned + offline re-resolve -> check-updates says up to
// date on the tag -> re-pin to an older tag -> resolve moves the pin.
// ---------------------------------------------------------------------------

TEST(PackageManagementLive, AddRepinCheckAgainstGameEnginePackagesRepo)
{
    const char* enabled = std::getenv("GE_GIT_E2E");
    if (!enabled || std::string(enabled) != "1")
        GTEST_SKIP() << "set GE_GIT_E2E=1 to run the live git end-to-end test";

    const fs::path root = TestUtils::MakeUniqueTempDirectory("pkgmgmt_live");
    const fs::path cacheDir = root / "cache";
    const fs::path project = root / "project";
    ScopedPackageCacheDir scoped(cacheDir);
    fs::create_directories(project / "Packages");

    const std::string repo = "https://github.com/Lunarsong/GameEngine-Packages.git";
    const std::string spec = "git+" + repo + "#v0.2.1&path=packages/sample-water";

    // Add learns the name from the fetched package.json and pins the lock.
    PackageAddResult added;
    std::string error;
    ASSERT_TRUE(AddGitPackageToProject(project, spec, added, error)) << error;
    EXPECT_EQ(added.Name, "sample-water");

    PackagesLock lock;
    ASSERT_TRUE(TryLoadPackagesLock(LockOf(project), lock, error)) << error;
    ASSERT_EQ(lock.Packages.count("sample-water"), 1u);
    const std::string v021Commit = lock.Packages.at("sample-water").Commit;
    EXPECT_GE(v021Commit.size(), 40u);

    // The follow-up resolve honors the fresh pin offline (warm cache).
    const PackageResolution res = PackageResolver::Resolve(project, root / "no-engine-packages");
    ASSERT_TRUE(res.Errors.empty()) << (res.Errors.empty() ? "" : res.Errors.front());
    ASSERT_EQ(res.MountOrder.size(), 1u);
    EXPECT_EQ(res.MountOrder.front().GitCommit, v021Commit);

    // Check-updates: a tag does not move, so the pin is up to date.
    std::string status;
    ASSERT_TRUE(CheckGitPackageForUpdates(project, "sample-water", status, error)) << error;
    EXPECT_NE(status.find("up to date"), std::string::npos) << status;

    // Re-pin to the older tag: spec ref swaps, pin drops, resolve re-acquires.
    ASSERT_TRUE(RepinGitPackageToRef(project, "sample-water", "v0.1.0", error)) << error;
    ASSERT_TRUE(TryLoadPackagesLock(LockOf(project), lock, error)) << error;
    EXPECT_EQ(lock.Packages.count("sample-water"), 0u);

    const PackageResolution repinned = PackageResolver::Resolve(project, root / "no-engine-packages");
    ASSERT_TRUE(repinned.Errors.empty())
        << (repinned.Errors.empty() ? "" : repinned.Errors.front());
    ASSERT_EQ(repinned.MountOrder.size(), 1u);
    EXPECT_NE(repinned.MountOrder.front().GitCommit, v021Commit)
        << "v0.1.0 must resolve to a different commit than v0.2.1";
    ASSERT_TRUE(TryLoadPackagesLock(LockOf(project), lock, error)) << error;
    ASSERT_EQ(lock.Packages.count("sample-water"), 1u);
    EXPECT_EQ(lock.Packages.at("sample-water").Ref, "v0.1.0");

    // Remove ejects manifest + pin.
    ASSERT_TRUE(RemovePackageFromProject(project, "sample-water", error)) << error;
    ASSERT_TRUE(TryLoadPackagesLock(LockOf(project), lock, error)) << error;
    EXPECT_TRUE(lock.Packages.empty());

    std::error_code ec;
    fs::remove_all(root, ec);
}
