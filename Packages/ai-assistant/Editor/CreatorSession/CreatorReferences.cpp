#include "CreatorReferences.h"

#include "AssetCore/AssetTypes.h"
#include "Assets/MaterialAsset.h"
#include "Collaboration/Session/SessionDirections.h"
#include "Components/Rendering/LightPhotometry.h"
#include "CreatorPins.h"
#include "CreatorSessionService.h"
#include "Core/Engine.h"
#include "CreatorStoreIO.h"
#include "CreatorTimeline.h"
#include "DebugServer/DebugServerReply.h"
#include "Editor/Registries/DebugRequestGateRegistry.h"
#include "FileSystem/FileIdentity.h"
#include "Projects/Creator/ProjectBlobStore.h"
#include "PromptFiles/PromptFiles.h"
#include "PromptFiles/PromptMarks.h"

#include "Types/PathUtils.h"
#include <algorithm>
#include <nlohmann/json.hpp>

namespace GameEngine::CreatorSession::References
{
namespace
{
using nlohmann::json;
namespace fs = std::filesystem;
namespace Blobs = Editor::ProjectBlobs;
constexpr size_t kMaxManifest = 8 * 1024 * 1024;

fs::path Directory(const fs::path& project)
{
    return project / ".lucia" / "creator-session" / "references";
}

bool Safe(const PromptFile& file)
{
    if (file.Name.empty() || file.Name.find_first_of("/\\") != std::string::npos ||
        file.Name.find('\0') != std::string::npos || file.BlockPath.find_first_of("\\:") != std::string::npos ||
        file.BlockPath.find('\0') != std::string::npos)
        return false;
    const auto path = PathFromUtf8(file.BlockPath);
    if (path.has_root_path() || std::ranges::any_of(path, [](const auto& p) { return p == ".." || p == "."; }))
        return false;
    if (file.Kind == PromptFileKind::Folder)
        return file.InProject && !path.empty() && file.Bytes.empty() && !file.Marks;
    if (file.Kind == PromptFileKind::Text)
        return file.Bytes.size() <= PromptFiles::kMaxTextFileBytes && !file.Marks;
    return file.Kind == PromptFileKind::Image && !file.Bytes.empty() && file.Width && file.Height &&
           file.Width <= PromptFiles::kMaxImageSide && file.Height <= PromptFiles::kMaxImageSide &&
           file.Bytes.size() <= PromptFiles::kMaxImageBytes &&
           (file.MediaType == "image/png" || file.MediaType == "image/jpeg" || file.MediaType == "image/gif") &&
           (file.FrameTimesMs.empty() || (file.FrameTimesMs.size() == 6 && std::ranges::is_sorted(file.FrameTimesMs)));
}

std::string Put(const fs::path& directory, std::string_view bytes)
{
    const auto id = Blobs::Digest(bytes);
    uint64_t written = 0;
    return Blobs::Publish(directory / (id + ".blob"), bytes, written) ? id : std::string{};
}

bool Get(const fs::path& directory, std::string_view id, size_t limit, std::string& bytes)
{
    return Blobs::IsDigest(id) && Blobs::ReadVerified(directory / (std::string(id) + ".blob"), limit, bytes);
}

std::optional<StoredAsset> VerifyAsset(const fs::path& path, std::string_view bytes, const std::string& digest)
{
    SharedFileReader stream(path);
    const auto before = stream.Facts();
    if (!before || stream.Size() != static_cast<int64_t>(bytes.size()))
        return {};
    std::string data(bytes.size(), '\0');
    if (stream.Read(data.data(), data.size()) != static_cast<int64_t>(data.size()) ||
        data != bytes || before != FileSystem::ReadFileFacts(path))
        return {};
    return StoredAsset{path, digest, *before};
}

std::optional<StoredAsset> PublishAsset(const fs::path& base, const std::string& ext, std::string_view bytes,
                                        const std::string& digest)
{
    const auto path = base / "Assets" / "Studio" / (digest + ext);
    if (!StoreIO::SafeFile(path))
        return {};
    fs::create_directories(path.parent_path());
    uint64_t written = 0;
    if (Blobs::Publish(path, bytes, written))
        return VerifyAsset(path, bytes, digest);
    return {};
}
} // namespace

std::optional<StoredAsset> StoreImage(const fs::path& project, const std::string& name, std::string_view bytes,
                                      const fs::path& source)
{
    if (project.empty() || name.empty() || name.find_first_of("/\\:") != std::string::npos ||
        name.find('\0') != std::string::npos || bytes.empty() || bytes.size() > kMaxAttachment)
        return {};
    const auto ext = LowerCaseExtension(PathFromUtf8(name));
    if (GetAssetTypeFromExtension(ext) != AssetType::Texture)
        return {};
    try
    {
        const auto base = fs::canonical(project);
        const auto digest = Blobs::Digest(bytes);
        std::error_code ec;
        const auto candidate = source.lexically_normal();
        if (!source.empty() && LowerCaseExtension(source) == ext &&
            !RelativePathUnderRoot(candidate, base / "Assets").empty() &&
            fs::canonical(candidate, ec) == candidate && !ec && fs::is_regular_file(candidate, ec))
        {
            if (auto existing = VerifyAsset(candidate, bytes, digest))
                return existing;
        }
        return PublishAsset(base, ext, bytes, digest);
    }
    catch (const fs::filesystem_error&) {}
    return {};
}

std::optional<StoredAsset> StoreImageMaterial(const fs::path& project, const GUID& texture,
                                              const std::string& assetPath, bool transparent)
{
    if (project.empty() || texture.IsNull() || assetPath.empty())
        return {};
    try
    {
        // A picture keeps its authored brightness under the game's camera exposure.
        // Black metal suppresses reflected light. Albedo carries the picture's alpha.
        auto material = MaterialDocument::CreateDefaultPBR("Studio image");
        material.doubleSided = true;
        material.properties["baseColor"] = std::vector<float>{0, 0, 0, 1};
        material.properties["metallic"] = 1.0f;
        material.properties["roughness"] = 1.0f;
        material.properties["emissiveExposureWeight"] = 0.0f;
        material.properties["emissionLuminance"] = Components::kReferenceWhiteNits;
        for (const auto* slot : {"albedoMap", "emissiveMap"})
        {
            material.textures[slot] = texture.ToString();
            material.texturePaths[slot] = assetPath;
        }
        if (transparent)
            material.alphaMode = MaterialAlphaMode::Blend;
        const auto data = SerializeMaterialDocument(material).dump(2) + "\n";
        return PublishAsset(fs::canonical(project), ".material", data, Blobs::Digest(data));
    }
    catch (const fs::filesystem_error&) {}
    return {};
}

std::string SaveBytes(const fs::path& project, std::string_view bytes)
{
    const auto directory = Directory(project);
    if (project.empty() || bytes.empty() || bytes.size() > kMaxAttachment || !StoreIO::SafeFile(directory / "index", 4))
        return {};
    try
    {
        fs::create_directories(directory);
        return Put(directory, bytes);
    }
    catch (const fs::filesystem_error&) {}
    return {};
}

bool ReadBytes(const fs::path& project, std::string_view digest, std::string& bytes, size_t limit)
{
    bytes.clear();
    const auto directory = Directory(project);
    if (project.empty() || !Blobs::IsDigest(digest) || !StoreIO::SafeFile(directory / "index", 4))
        return false;
    try
    {
        if (Get(directory, digest, std::min(kMaxAttachment, limit), bytes))
            return true;
    }
    catch (const fs::filesystem_error&) {}
    bytes.clear();
    return false;
}

std::string SaveGuest(const fs::path& project, const Editor::GameDirection& guest)
{
    if (!guest.Preview)
        return {};
    auto picture = PromptFiles::FromRoomPreview("Guest reference.png", *guest.Preview);
    if (!picture.File)
        return {};
    auto& file = *picture.File;
    file.FrameTimesMs = guest.FrameTimesMs;
    if (guest.SharedOriginal)
    {
        if (!guest.Drawing || !guest.Drawing->Picture || guest.Drawing->Strokes.empty())
            return {};
        auto source = PromptFiles::FromRoomPreview("Guest original.png", *guest.Drawing->Picture);
        if (!source.File || source.File->Width != file.Width || source.File->Height != file.Height)
            return {};
        auto marks = std::make_shared<PromptMarks>();
        marks->SourceBytes = std::move(source.File->Bytes);
        marks->SourceName = std::move(source.File->Name);
        marks->Layers.push_back(guest.Drawing->Strokes);
        file.Marks = std::move(marks);
    }
    return Save(project, {&file, 1});
}

std::string Save(const fs::path& project, std::span<const PromptFile> files)
{
    const auto directory = Directory(project);
    if (project.empty() || files.empty() || files.size() > PromptFiles::kMaxFiles ||
        !StoreIO::SafeFile(directory / "index", 4))
        return {};
    try
    {
        fs::create_directories(directory);
        json items = json::array();
        for (const auto& file : files)
        {
            if (!Safe(file))
                return {};
            json item{{"name", file.Name}, {"kind", file.Kind}, {"path", file.BlockPath},
                      {"project", file.InProject}, {"mime", file.MediaType}, {"width", file.Width},
                      {"height", file.Height}, {"timesMs", file.FrameTimesMs}};
            if (!file.Bytes.empty())
            {
                const auto content = Put(directory, file.Bytes);
                if (content.empty())
                    return {};
                item["content"] = content;
            }
            if (const auto& marks = file.Marks)
            {
                if (marks->SourceBytes.empty() || marks->SourceBytes.size() > PromptFiles::kMaxImageBytes)
                    return {};
                const auto original = Put(directory, marks->SourceBytes);
                if (original.empty())
                    return {};
                item["original"] = original;
                item["originalName"] = marks->SourceName;
                for (const auto& layer : marks->Layers)
                {
                    auto packed = Editor::SessionInk::Pack(layer);
                    if (packed.empty())
                        return {};
                    item["layers"].push_back(std::move(packed));
                }
            }
            items.push_back(std::move(item));
        }
        const auto manifest = items.dump();
        return manifest.size() <= kMaxManifest ? Put(directory, manifest) : std::string{};
    }
    catch (const fs::filesystem_error&) { return {}; }
    catch (const json::exception&) { return {}; }
}

std::vector<PromptFile> Read(const fs::path& project, std::string_view digest)
{
    const auto directory = Directory(project);
    if (project.empty() || !StoreIO::SafeFile(directory / "index", 4))
        return {};
    try
    {
        std::string manifest;
        if (!Get(directory, digest, kMaxManifest, manifest))
            return {};
        const auto items = json::parse(manifest);
        if (!items.is_array() || items.empty() || items.size() > PromptFiles::kMaxFiles)
            return {};
        std::vector<PromptFile> files;
        for (const auto& item : items)
        {
            PromptFile file;
            item.at("name").get_to(file.Name);
            item.at("kind").get_to(file.Kind);
            item.at("path").get_to(file.BlockPath);
            item.at("project").get_to(file.InProject);
            item.at("mime").get_to(file.MediaType);
            item.at("width").get_to(file.Width);
            item.at("height").get_to(file.Height);
            item.at("timesMs").get_to(file.FrameTimesMs);
            const auto limit = file.Kind == PromptFileKind::Image ? PromptFiles::kMaxImageBytes
                                                                  : PromptFiles::kMaxTextFileBytes;
            if (item.contains("content") && !Get(directory, item.at("content").get<std::string>(), limit, file.Bytes))
                return {};
            if (item.contains("original"))
            {
                auto marks = std::make_shared<PromptMarks>();
                item.at("originalName").get_to(marks->SourceName);
                if (!Get(directory, item.at("original").get<std::string>(), limit, marks->SourceBytes))
                    return {};
                for (const auto& layer : item.at("layers"))
                {
                    auto strokes = Editor::SessionInk::Unpack(layer);
                    if (!strokes || strokes->empty())
                        return {};
                    marks->Layers.push_back(std::move(*strokes));
                }
                file.Marks = std::move(marks);
            }
            if (!Safe(file))
                return {};
            files.push_back(std::move(file));
        }
        return files;
    }
    catch (const fs::filesystem_error&) { return {}; }
    catch (const json::exception&) { return {}; }
}

Source ForActivity(const Activity* activity)
{
    if (!activity)
        return {};
    const auto& data = activity->Details;
    const auto* placed = activity->PlacedImage();
    if (activity->Kind != "pin" && !placed)
    {
        if (!data.contains("files") || data.at("files").empty())
            return {};
        const auto digest = data.find("referenceDigest");
        if (digest == data.end())
            return {.Type = Source::Kind::Pending};
        return {.Type = Source::Kind::Manifest, .Digest = digest->is_string() ? digest->get<std::string>() : ""};
    }
    try
    {
        const auto& item = placed ? *placed : data;
        auto name = item.at(placed ? "name" : "file").get<std::string>();
        if (name.empty())
            return {};
        if (name.size() > 255 || name.find_first_of("/\\:\n\r\t") != std::string::npos ||
            name.find('\0') != std::string::npos)
            return {.Type = Source::Kind::Picture};
        const auto ext = LowerCaseExtension(PathFromUtf8(name));
        if (Pins::IsPhoto(ext))
            return {Source::Kind::Picture, item.at("digest").get<std::string>(), std::move(name), {}};
        if (!Pins::IsVideo(ext) || !item.contains("preview") || item.at("preview") == "")
            return {};
        const auto& times = item.at("frameTimesMs");
        if (!times.is_array() || times.empty() || times.size() > 6)
            return {.Type = Source::Kind::Picture};
        Source frames{Source::Kind::Picture, item.at("preview").get<std::string>(), name + ".png", {}};
        for (const auto& time : times)
        {
            if (!time.is_number_unsigned() || time > 120000 ||
                (!frames.FrameTimesMs.empty() && time < frames.FrameTimesMs.back()))
                return {.Type = Source::Kind::Picture};
            frames.FrameTimesMs.push_back(time.get<uint32_t>());
        }
        return frames;
    }
    catch (const json::exception&)
    {
        return {.Type = Source::Kind::Picture};
    }
}

std::vector<PromptFile> Read(const fs::path& project, const Source& source)
{
    if (source.Type == Source::Kind::Manifest)
        return Read(project, source.Digest);
    std::string bytes;
    if (source.Type != Source::Kind::Picture || source.Name.empty() ||
        !ReadBytes(project, source.Digest, bytes, 32 * 1024 * 1024))
        return {};
    auto picture = PromptFiles::FromClipboard(source.Name, {reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()});
    if (!picture.File)
        return {};
    picture.File->FrameTimesMs = source.FrameTimesMs;
    std::vector<PromptFile> result;
    result.push_back(std::move(*picture.File));
    return result;
}
} // namespace GameEngine::CreatorSession::References

namespace GameEngine::CreatorSession
{
void CreatorSessionService::RecordReferences(const std::string& id, const std::string& digest)
{
    m_Session.Record("references", "Editor", "Project", digest.empty() ? "Reference storage failed" : "References saved",
                     {{"digest", digest}}, id);
}

template <class Writer>
void CreatorSessionService::WriteReferences(const std::string& id, Writer save)
{
    if (EngineCore::GetInstance().FindJobSystem())
        m_Writing.push_back({id, ReferenceJobs().Submit(std::move(save))});
    else
        RecordReferences(id, save());
}

std::string CreatorSessionService::RecordRequest(std::string kind, std::string author, std::string source,
                                                std::string text, const std::vector<PromptFile>& files,
                                                nlohmann::json details, std::string parent)
{
    if (m_BoundProjectRoot.empty())
        return {};
    if (details.is_null())
        details = nlohmann::json::object();
    for (const auto& file : files)
    {
        size_t marks = 0;
        if (file.Marks)
            for (const auto& layer : file.Marks->Layers)
                marks += layer.size();
        details["files"].push_back({{"name", file.Name}, {"marks", marks}, {"timesMs", file.FrameTimesMs},
                                    {"picture", file.Kind == PromptFileKind::Image}});
    }
    const auto id = m_Session.Record(std::move(kind), std::move(author), std::move(source), std::move(text),
                                     std::move(details), std::move(parent));
    if (!id.empty() && !files.empty())
    {
        WriteReferences(id, [project = m_BoundProjectRoot, files] {
            return References::Save(project, files);
        });
    }
    return id;
}

nlohmann::json CreatorSessionService::KeepDirection(const Editor::GameDirection& line, bool saveNote)
{
    if (Editor::DebugInputScope::Active() || m_BoundProjectRoot.empty() || line.Text.empty() ||
        (!line.Caption.empty() && !line.Preview) || (line.MarkCount && !line.Drawing))
        return Editor::RefuseRequest("Wait for the guest reference to load in the current project.");
    auto details = nlohmann::json::object();
    if (saveNote)
    {
        if (!StoreReadable("feedback.json"))
            return Editor::RefuseRequest("Repair feedback.json and reopen the project before using playtest notes.");
        // The guest event below is the note's single entry in the decision tree.
        details = SubmitFeedback({{"note", line.Text}, {"author", line.Author},
                                  {"tags", {"guest"}}, {"severity", "feel"}}, false);
        if (Editor::IsRefusal(details))
            return details;
    }
    details["guest"] = true;
    if (line.Frame)
        details["frame"] = *line.Frame;
    if (line.Point)
        details["point"] = {line.Point->x, line.Point->y};
    if (line.Preview)
    {
        details["caption"] = line.Caption;
        details["files"].push_back({{"name", "Guest reference.png"}, {"marks", line.MarkCount},
                                    {"picture", true}, {"timesMs", line.FrameTimesMs}});
        if (line.Drawing)
        {
            details["penMode"] = line.LiveMarks ? "live" : "send";
            details["sharedOriginal"] = line.SharedOriginal;
            if (!line.SharedOriginal)
                details["strokes"] = Editor::SessionInk::Pack(line.Drawing->Strokes);
        }
    }
    const auto source = line.Input.empty() ? "Guest" : line.Input + " · Guest";
    const auto id = m_Session.Record(saveNote ? "note" : "direction", line.Author, source, line.Text, std::move(details));
    if (id.empty())
        return Editor::RefuseRequest(saveNote ? "Saved the note, but could not add it to history."
                                             : "Could not save this guest direction in project history.");
    if (line.Preview)
    {
        WriteReferences(id, [project = m_BoundProjectRoot, line] {
            return References::SaveGuest(project, line);
        });
    }
    return {{"activityId", id}};
}

JobSystem::JobChannel& CreatorSessionService::ReferenceJobs()
{
    if (!m_ReferenceJobs)
        m_ReferenceJobs = std::make_unique<JobSystem::JobChannel>(EngineCore::GetInstance().GetJobSystem(),
                                                                  JobSystem::JobChannelDesc{"Creator references", 1});
    return *m_ReferenceJobs;
}

void CreatorSessionService::PollReferences(bool closing)
{
    std::erase_if(m_Writing, [&](auto& pending) {
        auto& handle = pending.Handle;
        if (handle.IsValid() && !handle.IsDone())
        {
            if (!closing)
                return false;
            handle.Wait();
        }
        std::string digest;
        if (!handle.IsValid() || !handle.TryGetResult(digest))
            digest.clear();
        RecordReferences(pending.Request, digest);
        return true;
    });
    if (closing)
        m_ReferenceJobs.reset();
}
} // namespace GameEngine::CreatorSession
