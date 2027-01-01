#include "Projects/Creator/ProjectRevisionStore.h"

#include "AssetCore/GUID.h"
#include "FileSystem/FileIdentity.h"
#include "FileSystem/ScopedFileLock.h"
#include "FileSystem/SharedFileRead.h"
#include "Projects/NewProjectLocation.h"
#include "Projects/Creator/ProjectBlobStore.h"
#include "Types/PathUtils.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <mutex>
#include <system_error>

namespace GameEngine::Editor
{
namespace
{
using nlohmann::json;
namespace fs = std::filesystem;
constexpr size_t kChunkBytes = 4 * 1024 * 1024;
constexpr size_t kMaxManifestBytes = 128 * 1024 * 1024;
constexpr std::string_view kTrees[] = {"Assets", "Scripts", "Source", "Managed", "Packages", "ProjectSettings"};
constexpr std::string_view kFiles[] = {"AssetDatabase.assetdb", "game.config", ".Editor/ProjectSettings.json",
                                       "CMakeLists.txt", "CMakePresets.json", "packages.json"};

using Inventory = std::vector<std::pair<std::string, FileSystem::FileFacts>>;

using ProjectBlobs::Digest;
using ProjectBlobs::IsDigest;
using ProjectBlobs::Publish;
using ProjectBlobs::ReadVerified;

bool Authored(std::string_view name)
{
    if (name.empty() || name.find_first_of("\\:") != std::string_view::npos || name.find('\0') != std::string_view::npos)
        return false;
    const auto path = PathFromUtf8(name);
    if (path.has_root_path() || PathToUtf8(path.lexically_normal()) != name)
        return false;
    for (const auto& part : path)
        if (part == "." || part == ".." || part.empty())
            return false;
    if (std::ranges::find(kFiles, name) != std::end(kFiles))
        return true;
    const auto slash = name.find('/');
    return slash != std::string_view::npos && std::ranges::find(kTrees, name.substr(0, slash)) != std::end(kTrees);
}

// Do not follow links in either the source or the store. A missing component
// can be made only after all of its parents have passed the same check.
bool Folder(const fs::path& path, bool create)
{
    const auto type = fs::symlink_status(path).type();
    return type == fs::file_type::directory ||
        (type == fs::file_type::not_found && create && fs::create_directory(path));
}

bool Scan(const fs::path& root, Inventory& files, std::string& error)
{
    auto add = [&](const fs::path& path) {
        const auto relative = PathToUtf8(path.lexically_relative(root));
        const auto facts = FileSystem::ReadFileFacts(path);
        if (!facts || !HasExactUtf8Form(path) || !Authored(relative) || !fs::is_regular_file(fs::symlink_status(path)))
        {
            error = "Cannot snapshot a link, special file or unavailable asset: " + relative;
            return false;
        }
        files.emplace_back(relative, *facts);
        return true;
    };
    for (const auto tree : kTrees)
    {
        const auto directory = root / tree;
        if (tree != "Assets" && fs::symlink_status(directory).type() == fs::file_type::not_found)
            continue;
        if (!Folder(directory, false))
        {
            error = "A project source directory is unavailable or links outside the project: " + std::string(tree);
            return false;
        }
        for (const auto& entry : fs::recursive_directory_iterator(directory))
        {
            const auto status = entry.symlink_status();
            if (!fs::is_directory(status) && (!fs::is_regular_file(status) || !add(entry.path())))
            {
                if (error.empty())
                    error = "Resolve the link or special file before snapshotting: " + PathToUtf8(entry.path());
                return false;
            }
        }
    }
    if (fs::is_symlink(fs::symlink_status(root / ".Editor")))
    {
        error = "Project settings must be local to the project.";
        return false;
    }
    for (const auto name : kFiles)
    {
        const auto file = root / name;
        if (fs::symlink_status(file).type() != fs::file_type::not_found && !add(file))
            return false;
    }
    std::ranges::sort(files, {}, &Inventory::value_type::first);
    return true;
}

json Summary(const json& manifest, const std::string& id)
{
    return {{"revisionId", id}, {"label", manifest.at("label")}, {"createdAtMs", manifest.at("createdAtMs")},
            {"fileCount", manifest.at("files").size()}, {"bytes", manifest.at("bytes")}};
}

json ReadSource(const fs::path& root, const fs::path& store, uint64_t& total, uint64_t& written, std::string& error)
{
    Inventory files;
    if (!Scan(root, files, error))
        return {};
    json entries = json::object();
    std::string block(kChunkBytes, '\0');
    for (const auto& [name, facts] : files)
    {
        const auto path = root / PathFromUtf8(name);
        SharedFileReader file(path);
        if (file.Facts() != facts || fs::canonical(path) != path)
        {
            error = "The source changed while taking the revision: " + name;
            return {};
        }
        json chunks = json::array();
        for (int64_t left = facts.Size; left > 0;)
        {
            const auto count = std::min<int64_t>(left, kChunkBytes);
            if (file.Read(block.data(), count) != count)
            {
                error = "Could not read the entire project file: " + name;
                return {};
            }
            const std::string_view bytes(block.data(), static_cast<size_t>(count));
            const auto id = Digest(bytes);
            if (!store.empty() && !Publish(store / "chunks" / id, bytes, written))
            {
                error = "A revision chunk is damaged or could not be stored for " + name;
                return {};
            }
            chunks.push_back(id);
            left -= count;
        }
        entries[name] = {{"size", facts.Size}, {"chunks", std::move(chunks)}};
        total += facts.Size;
    }
    Inventory after;
    if (!Scan(root, after, error) || files != after)
    {
        if (error.empty())
            error = "Project files changed during the revision. Save and try again.";
        return {};
    }
    return entries;
}

json Create(const fs::path& root, const fs::path& store, const json& request, std::string& error)
{
    if (!request.contains("label") || !request.at("label").is_string() || request.at("label").get_ref<const std::string&>().empty()
        || request.at("label").get_ref<const std::string&>().size() > 200)
    {
        error = "Give this revision a label of up to 200 bytes.";
        return {};
    }
    uint64_t total = 0, written = 0;
    auto entries = ReadSource(root, store, total, written, error);
    if (!entries.is_object())
        return {};
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const json manifest{{"version", 1}, {"label", request.at("label")}, {"files", std::move(entries)}, {"bytes", total},
                        {"createdAtMs", std::chrono::duration_cast<std::chrono::milliseconds>(now).count()}};
    const auto encoded = manifest.dump();
    const auto id = Digest(encoded);
    uint64_t manifestBytes = 0;
    if (encoded.size() > kMaxManifestBytes || !Publish(store / (id + ".json"), encoded, manifestBytes))
    {
        error = "Could not publish the complete revision manifest.";
        return {};
    }
    json result = Summary(manifest, id);
    result["newBytes"] = written;
    return result;
}

json Load(const fs::path& store, const std::string& id)
{
    std::string text;
    if (!IsDigest(id) || !ReadVerified(store / (id + ".json"), kMaxManifestBytes, text))
        return {};
    auto manifest = json::parse(text, nullptr, false);
    if (!manifest.is_object() || manifest.value("version", 0) != 1 || !manifest["files"].is_object()
        || !manifest["createdAtMs"].is_number_integer() || !manifest["label"].is_string() || !manifest["bytes"].is_number_unsigned())
        return {};
    return manifest;
}

struct StagingDirectory
{
    fs::path Path;
    ~StagingDirectory()
    {
        std::error_code ec;
        if (!Path.empty())
            fs::remove_all(Path, ec);
    }
};

bool Extract(const fs::path& store, const json& manifest, const fs::path& path, std::string& error)
{
    fs::create_directory(path / "Assets");
    uint64_t total = 0;
    std::string bytes;
    for (const auto& [name, entry] : manifest.at("files").items())
    {
        if (!Authored(name) || !entry.at("chunks").is_array() || !entry.at("size").is_number_unsigned())
        {
            error = "Invalid project path or file entry in the manifest.";
            return false;
        }
        const auto file = path / PathFromUtf8(name);
        fs::create_directories(file.parent_path());
        if (fs::exists(file))
        {
            error = "Two revision files resolve to the same name: " + name;
            return false;
        }
        std::ofstream out(file, std::ios::binary);
        uint64_t size = 0;
        for (const auto& block : entry.at("chunks"))
        {
            const auto digest = block.get<std::string>();
            if (!IsDigest(digest) || !ReadVerified(store / "chunks" / digest, kChunkBytes, bytes))
            {
                error = "A revision chunk is missing or damaged for " + name;
                return false;
            }
            out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            size += bytes.size();
        }
        out.close();
        if (!out || size != entry.at("size").get<uint64_t>())
        {
            error = "The restored file is incomplete: " + name;
            return false;
        }
        total += size;
    }
    if (total == manifest.at("bytes").get<uint64_t>())
        return true;
    error = "Revision contents do not match the recorded size.";
    return false;
}

json Restore(const fs::path& root, const fs::path& store, const json& request, std::string& error)
{
    fs::path destination;
    if (!ResolveNewGameDestination(root, request.value("name", std::string{}), destination, error))
        return {};
    const auto id = request.value("revisionId", std::string{});
    const auto manifest = Load(store, id);
    if (manifest.is_null())
    {
        error = "The requested revision is missing or damaged.";
        return {};
    }
    const auto path = destination.parent_path() / (".restore-" + GUID::Generate().ToCompactString());
    if (!fs::create_directory(path))
    {
        error = "Could not reserve a restore directory.";
        return {};
    }
    StagingDirectory staging{path};
    if (!Extract(store, manifest, path, error))
        return {};
    if (!fs::create_directory(destination))
    {
        error = "Cannot publish the restored project. Check its size and destination.";
        return {};
    }
    // Move only into the directory we just acquired. Never replace another
    // project, including one created while this version was being checked.
    for (const auto& child : fs::directory_iterator(path))
        fs::rename(child.path(), destination / child.path().filename());
    json result = Summary(manifest, id);
    result["projectRoot"] = PathToUtf8(destination);
    result["opened"] = false;
    return result;
}

json CompareFiles(const json& a, const json& b)
{
    json result{{"added", json::array()}, {"changed", json::array()}, {"removed", json::array()}};
    for (const auto& [path, entry] : b.items())
    {
        if (!a.contains(path))
            result["added"].push_back(path);
        else if (a.at(path) != entry)
            result["changed"].push_back(path);
    }
    for (auto it = a.begin(); it != a.end(); ++it)
        if (!b.contains(it.key()))
            result["removed"].push_back(it.key());
    return result;
}

json Compare(const fs::path& store, const json& request, std::string& error)
{
    const auto first = Load(store, request.value("from", std::string{}));
    const auto next = Load(store, request.value("to", std::string{}));
    if (first.is_null() || next.is_null())
    {
        error = "Choose two valid project revisions.";
        return {};
    }
    return CompareFiles(first.at("files"), next.at("files"));
}

fs::path ExistingStore(const fs::path& root)
{
    auto path = root;
    for (const auto* part : {".lucia", "creator-session", "revisions", "chunks"})
    {
        path /= part;
        if (!Folder(path, false))
            return {};
    }
    return path.parent_path();
}
} // namespace

bool ProjectBackupPath(const fs::path& relative)
{
    const auto name = PathToUtf8(relative);
    return Authored(name) || std::ranges::find(kTrees, name) != std::end(kTrees);
}

json InspectProjectFiles(const fs::path& project, const std::string& revision, std::string& error)
{
    const auto root = fs::canonical(project);
    if (revision.empty())
    {
        Inventory files;
        if (!Scan(root, files, error))
            return {};
        json result{{"added", json::array()}, {"changed", json::array()}, {"removed", json::array()}};
        for (const auto& file : files)
            result.at("added").push_back(file.first);
        return result;
    }
    const auto store = ExistingStore(root);
    const auto saved = store.empty() ? json{} : Load(store, revision);
    if (saved.is_null())
    {
        error = "The backup index is missing or damaged. Create a new backup.";
        return {};
    }
    uint64_t total = 0, written = 0;
    const auto files = ReadSource(root, {}, total, written, error);
    return files.is_object() ? CompareFiles(saved.at("files"), files) : json{};
}

bool ExportProjectRevision(const fs::path& project, const std::string& revision,
                           const fs::path& emptyDirectory, std::string& error)
{
    const auto store = ExistingStore(fs::canonical(project));
    const auto saved = store.empty() ? json{} : Load(store, revision);
    if (saved.is_null() || !Folder(emptyDirectory, false) || !fs::is_empty(emptyDirectory))
    {
        error = "The backup revision or staging area is unavailable.";
        return false;
    }
    return Extract(store, saved, emptyDirectory, error);
}

json RunProjectRevision(const fs::path& projectRoot, std::string_view method, const json& request, std::string& error)
{
    error.clear();
    try
    {
        const auto root = fs::canonical(projectRoot);
        if (root == root.root_path() || !Folder(root / "Assets", false))
        {
            error = "Open a project with a local Assets directory first.";
            return {};
        }
        const bool create = method == "creator_create_revision";
        auto store = root;
        for (const char* part : {".lucia", "creator-session", "revisions", "chunks"})
        {
            store /= part;
            if (method == "creator_list_revisions" && fs::symlink_status(store).type() == fs::file_type::not_found)
                return {{"revisions", json::array()}};
            if (!Folder(store, create))
            {
                error = "The local revision store is missing or contains a link.";
                return {};
            }
        }
        store = store.parent_path();
        if (method == "creator_list_revisions")
        {
            json entries = json::array();
            for (const auto& file : fs::directory_iterator(store))
            {
                if (file.path().extension() != ".json")
                    continue;
                const auto id = PathToUtf8(file.path().stem());
                const auto manifest = Load(store, id);
                if (manifest.is_null())
                {
                    error = "A revision manifest failed verification: " + id;
                    return {};
                }
                entries.push_back(Summary(manifest, id));
            }
            std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
                return a.at("createdAtMs") > b.at("createdAtMs");
            });
            return {{"revisions", std::move(entries)}};
        }
        if (method == "creator_compare_revisions")
            return Compare(store, request, error);
        if (method == "creator_restore_revision")
            return Restore(root, store, request, error);
        if (create)
        {
            const auto lockPath = store / "revision.lock";
            if (!fs::is_symlink(fs::symlink_status(lockPath)))
            {
#ifdef __EMSCRIPTEN__
                // This mount has no advisory locks. Serialize its snapshot writers,
                // including a background backup racing a manual project version.
                static std::mutex writer;
                std::unique_lock lock(writer, std::try_to_lock);
                if (lock.owns_lock())
#else
                FileSystem::ScopedFileLock lock(lockPath, FileSystem::ScopedFileLock::Mode::Exclusive, false);
                if (lock.IsLocked())
#endif
                    return Create(root, store, request, error);
            }
            error = "Cannot reserve the project revision store.";
            return {};
        }
        error = "Unknown revision operation.";
    }
    catch (const std::exception& exception)
    {
        error = std::string("Revision operation failed. ") + exception.what();
    }
    return {};
}
} // namespace GameEngine::Editor
