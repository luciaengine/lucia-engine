#include "SceneDoc.h"

#include "FileSystem/FileSystem.h"
#include "FileSystem/SharedFileRead.h"
#include "Types/LittleEndianReader.h"
#include "Types/LittleEndianWriter.h"
#include "Types/PathUtils.h"
#include "Types/Sha256.h"

#include <algorithm>
#include <bit>

namespace GameEngine::Scene
{
namespace
{

constexpr uint32 kSnapshotMagic = 0x4E43534Cu; // LSCN
// Advance this when the schema or the text parser's SceneDoc output changes.
constexpr uint32 kSnapshotVersion = 1u;
constexpr uint64 kMaximumSnapshotBytes = 256u * 1024u * 1024u;
using Digest = decltype(Hashing::Sha256(std::string_view{}));

std::filesystem::path SnapshotPath(const std::filesystem::path& scenePath)
{
    auto path = scenePath;
    return path += ".snapshot";
}

bool CanSnapshot(const SceneDoc& doc)
{
    return !doc.isPrefab && doc.includes.empty() && doc.embeds.empty() &&
           doc.prefabInstances.empty() && doc.subscenes.empty();
}

class SnapshotWriter
{
public:
    void String(std::string_view value)
    {
        Number<uint32>(static_cast<uint32>(value.size()));
        m_Bytes.insert(m_Bytes.end(), value.begin(), value.end());
    }

    template<class Integer>
    void Number(Integer value) { m_Writer.Write<Integer>(value); }

    void Line(int line) { Number(std::bit_cast<uint32>(line)); }
    void Boolean(bool value) { Number<uint8>(value ? 1u : 0u); }

    template<class Range, class WriteElement>
    void List(const Range& range, WriteElement writeElement)
    {
        Number<uint32>(static_cast<uint32>(range.size()));
        for (const auto& element : range)
            writeElement(element);
    }

    std::string_view Bytes() const
    {
        return {reinterpret_cast<const char*>(m_Bytes.data()), m_Bytes.size()};
    }

private:
    std::vector<uint8> m_Bytes;
    LittleEndianWriter m_Writer{m_Bytes};
};

class SnapshotReader
{
public:
    explicit SnapshotReader(std::span<const uint8> bytes) : m_Reader(bytes), m_Size(bytes.size()) {}

    bool String(std::string& value)
    {
        uint32 size = 0;
        const uint8* data = nullptr;
        if (!m_Reader.Read(size) || !m_Reader.Take(size, data))
            return false;
        value.assign(reinterpret_cast<const char*>(data), size);
        return true;
    }

    template<class Integer>
    bool Number(Integer& value) { return m_Reader.Read(value); }

    bool Line(int& line)
    {
        uint32 bits = 0;
        if (!Number(bits))
            return false;
        line = std::bit_cast<int>(bits);
        return true;
    }

    bool Boolean(bool& value)
    {
        uint8 byte = 0;
        if (!Number(byte) || byte > 1)
            return false;
        value = byte != 0;
        return true;
    }

    template<class ReadElement>
    bool List(size_t minimumBytes, ReadElement readElement)
    {
        uint32 size = 0;
        if (!Number(size) || size > (m_Size - m_Reader.Offset()) / minimumBytes)
            return false;
        for (uint32 i = 0; i < size; ++i)
        {
            if (!readElement())
                return false;
        }
        return true;
    }

    bool AtEnd() const { return m_Reader.AtEnd(); }

private:
    LittleEndianReader m_Reader;
    size_t m_Size;
};

void WriteComponent(SnapshotWriter& writer, const SceneDoc::ComponentProps& component)
{
    writer.String(component.name);
    writer.String(component.originalName);
    writer.List(component.props, [&](const auto& pair) {
        const auto& [key, property] = pair;
        writer.String(key);
        writer.String(property.originalKey);
        writer.String(property.value);
        writer.Line(property.line);
    });
}

bool ReadComponent(SnapshotReader& reader, SceneDoc::ComponentProps& component)
{
    return reader.String(component.name) && reader.String(component.originalName) && reader.List(16, [&] {
        auto& [key, property] = component.props.emplace_back();
        return reader.String(key) && reader.String(property.originalKey) &&
               reader.String(property.value) && reader.Line(property.line);
    });
}

void WriteEntity(SnapshotWriter& writer, const SceneDoc::Entity& entity)
{
    writer.String(entity.id);
    writer.Line(entity.headerLine);
    writer.Boolean(entity.parent.has_value());
    if (entity.parent)
        writer.String(*entity.parent);
    writer.List(entity.components, [&](const auto& component) { WriteComponent(writer, component); });
    writer.List(entity.unreadLines, [&](const auto& unread) {
        writer.Line(unread.first);
        writer.String(unread.second);
    });
}

bool ReadEntity(SnapshotReader& reader, SceneDoc::Entity& entity)
{
    bool hasParent = false;
    return reader.String(entity.id) && reader.Line(entity.headerLine) && reader.Boolean(hasParent) &&
           (!hasParent || reader.String(entity.parent.emplace())) &&
           reader.List(12, [&] { return ReadComponent(reader, entity.components.emplace_back()); }) &&
           reader.List(8, [&] {
               auto& [line, text] = entity.unreadLines.emplace_back();
               return reader.Line(line) && reader.String(text);
           });
}

void WriteEditorMetadata(SnapshotWriter& writer, const SceneDoc& doc)
{
    writer.Boolean(doc.hasHierarchyUi);
    if (doc.hasHierarchyUi)
    {
        auto writeTag = [&](std::string_view tag) { writer.String(tag); };
        writer.List(doc.hierarchyUi.expandedSceneEntityTags, writeTag);
        writer.List(doc.hierarchyUi.selectionSceneEntityTagsOrdered, writeTag);
    }
    writer.Boolean(doc.hasEditorCamera);
    if (doc.hasEditorCamera)
    {
        const auto& camera = doc.editorCamera;
        writer.Number(std::bit_cast<uint64>(camera.Position.X));
        writer.Number(std::bit_cast<uint64>(camera.Position.Y));
        writer.Number(std::bit_cast<uint64>(camera.Position.Z));
        writer.Number(std::bit_cast<uint32>(camera.YawDeg));
        writer.Number(std::bit_cast<uint32>(camera.PitchDeg));
        writer.Number(std::bit_cast<uint32>(camera.Distance));
        writer.Boolean(camera.Is2D);
    }
}

bool ReadEditorMetadata(SnapshotReader& reader, SceneDoc& doc)
{
    if (!reader.Boolean(doc.hasHierarchyUi))
        return false;
    auto& ui = doc.hierarchyUi;
    if (doc.hasHierarchyUi &&
        (!reader.List(4, [&] { return reader.String(ui.expandedSceneEntityTags.emplace_back()); }) ||
         !reader.List(4, [&] { return reader.String(ui.selectionSceneEntityTagsOrdered.emplace_back()); })))
        return false;
    if (!reader.Boolean(doc.hasEditorCamera))
        return false;
    if (doc.hasEditorCamera)
    {
        uint64 x = 0, y = 0, z = 0;
        uint32 yaw = 0, pitch = 0, distance = 0;
        bool is2D = false;
        if (!reader.Number(x) || !reader.Number(y) || !reader.Number(z) ||
            !reader.Number(yaw) || !reader.Number(pitch) || !reader.Number(distance) || !reader.Boolean(is2D))
            return false;
        doc.editorCamera = {
            {std::bit_cast<float64>(x), std::bit_cast<float64>(y), std::bit_cast<float64>(z)},
            std::bit_cast<float32>(yaw), std::bit_cast<float32>(pitch), std::bit_cast<float32>(distance), is2D};
    }
    return true;
}

void WritePayload(SnapshotWriter& writer, std::string_view stem, const SceneDoc& doc)
{
    writer.String(stem);
    writer.String(doc.name);
    writer.Line(doc.version);
    writer.Boolean(doc.simulationTick.has_value());
    if (doc.simulationTick)
        writer.Number(*doc.simulationTick);

    std::vector<const SceneDoc::Resource*> orderedResources;
    orderedResources.reserve(doc.resources.size());
    for (const auto& entry : doc.resources)
        orderedResources.push_back(&entry.second);
    std::ranges::sort(orderedResources, {}, &SceneDoc::Resource::id);
    writer.List(orderedResources, [&](const SceneDoc::Resource* resource) {
        writer.String(resource->id);
        writer.String(resource->path);
        writer.String(resource->guid);
        writer.Line(resource->headerLine);
    });
    writer.List(doc.entities, [&](const auto& entity) { WriteEntity(writer, entity); });
    WriteEditorMetadata(writer, doc);
}

bool ReadPayload(SnapshotReader& reader, std::string_view stem, SceneDoc& doc)
{
    std::string storedStem;
    bool hasTick = false;
    return reader.String(storedStem) && storedStem == stem && reader.String(doc.name) &&
           reader.Line(doc.version) && reader.Boolean(hasTick) &&
           (!hasTick || reader.Number(doc.simulationTick.emplace())) &&
           reader.List(16, [&] {
               SceneDoc::Resource resource;
               if (!reader.String(resource.id) || !reader.String(resource.path) ||
                   !reader.String(resource.guid) || !reader.Line(resource.headerLine))
                   return false;
               const std::string id = resource.id;
               return doc.resources.emplace(id, std::move(resource)).second;
           }) &&
           reader.List(17, [&] { return ReadEntity(reader, doc.entities.emplace_back()); }) &&
           ReadEditorMetadata(reader, doc) && reader.AtEnd();
}

bool ReadMatchingDigest(LittleEndianReader& reader, std::string_view bytes)
{
    const uint8* stored = nullptr;
    if (!reader.Take(Digest{}.size(), stored))
        return false;
    const auto digest = Hashing::Sha256(bytes);
    return std::ranges::equal(digest, std::span(stored, digest.size()));
}

bool DecodeSnapshot(const std::filesystem::path& path, std::span<const uint8> snapshot,
                    const std::string_view* text, SceneDoc& document)
{
    LittleEndianReader header(snapshot);
    uint32 magic = 0, version = 0;
    if (!header.Read(magic) || magic != kSnapshotMagic || !header.Read(version) || version != kSnapshotVersion)
        return false;
    constexpr size_t headerSize = sizeof(uint32) * 2 + Digest{}.size() * 2;
    const uint8* sourceDigest = nullptr;
    if (snapshot.size() <= headerSize || (text ? !ReadMatchingDigest(header, *text)
                                              : !header.Take(Digest{}.size(), sourceDigest)))
        return false;
    const auto payload = snapshot.subspan(headerSize);
    if (!ReadMatchingDigest(header, {reinterpret_cast<const char*>(payload.data()), payload.size()}))
        return false;

    SceneDoc candidate;
    SnapshotReader reader(payload);
    if (!ReadPayload(reader, PathToUtf8(path.stem()), candidate))
        return false;
    document = std::move(candidate);
    return true;
}

} // namespace

bool TryReadSceneBinarySnapshot(const std::filesystem::path& path, std::string_view text, SceneDoc& document)
{
    ByteBuffer bytes;
    if (text.size() > kMaximumSnapshotBytes || !ReadFileBytesShared(SnapshotPath(path), bytes, kMaximumSnapshotBytes))
        return false;
    const std::span<const uint8> snapshot(bytes.Data(), bytes.Size());
    return DecodeSnapshot(path, snapshot, &text, document);
}

bool ReadBakedCell(const std::filesystem::path& path, std::span<const uint8> digest, SceneDoc& document)
{
    ByteBuffer bytes;
    if (!ReadFileBytesShared(SnapshotPath(path), bytes, kMaximumSnapshotBytes))
        return false;
    const auto actual = Hashing::Sha256({reinterpret_cast<const char*>(bytes.Data()), bytes.Size()});
    return std::ranges::equal(digest, actual) && DecodeSnapshot(path, {bytes.Data(), bytes.Size()}, nullptr, document);
}

SceneIOResult WriteSceneBinarySnapshot(const std::filesystem::path& sceneFilePath)
{
    SceneIOResult result;
    SceneIOError error{sceneFilePath};
    std::string text;
    SceneDoc doc;
    if (!ReadTextFile(sceneFilePath, text))
        error.message = "Failed to read scene source";
    else if (text.size() > kMaximumSnapshotBytes)
        error.message = "Scene source exceeds the binary snapshot size limit";
    else if (ParseDocument(sceneFilePath, text, doc, &error.message, &error.line))
    {
        if (!CanSnapshot(doc))
            error.message = "Binary snapshots require a scene without includes, prefab instances, subscenes or embeds";
        else if (ValidateDocument(doc, &error.message, &error.line))
        {
            SnapshotWriter payload;
            WritePayload(payload, PathToUtf8(sceneFilePath.stem()), doc);

            std::vector<uint8> file;
            LittleEndianWriter writer(file);
            writer.Write<uint32>(kSnapshotMagic);
            writer.Write<uint32>(kSnapshotVersion);
            for (const auto& digest : {Hashing::Sha256(text), Hashing::Sha256(payload.Bytes())})
                file.insert(file.end(), digest.begin(), digest.end());
            if (file.size() + payload.Bytes().size() > kMaximumSnapshotBytes)
                error.message = "Binary snapshot exceeds the size limit";
            else
            {
                file.insert(file.end(), payload.Bytes().begin(), payload.Bytes().end());
                const auto target = SnapshotPath(sceneFilePath);
                if (FileSystem::ReplaceFileContents(target, {reinterpret_cast<const char*>(file.data()), file.size()}))
                    return result;
                error = SceneIOError{target, 0, "Failed to write the binary scene snapshot"};
            }
        }
    }

    result.Error = std::move(error);
    return result;
}

} // namespace GameEngine::Scene
