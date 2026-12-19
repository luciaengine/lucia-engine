#include "CharacterDocument.h"

#include "Assets/ModelAsset.h"

#include <cstring>
#include <limits>

namespace GameEngine::Humanoid
{
namespace
{
constexpr size_t kJsonOffset = 20;
constexpr uint32 kVersion = 2;

uint32 ReadWord(std::string_view bytes, size_t offset)
{
    uint32 value;
    std::memcpy(&value, bytes.data() + offset, sizeof(value));
    return value;
}

void AppendWord(std::string& bytes, uint32 value)
{
    bytes.append(reinterpret_cast<const char*>(&value), sizeof(value));
}

bool HasExternalFiles(const nlohmann::json& model)
{
    for (const char* key : {"buffers", "images"})
    {
        if (!model.contains(key))
            continue;
        for (const auto& entry : model.at(key))
            if (entry.contains("uri") && (!entry.at("uri").is_string() ||
                !entry.at("uri").get_ref<const std::string&>().starts_with("data:")))
                return true;
    }
    return false;
}
}

bool CharacterDocument::Open(std::string_view bytes, std::string& error)
{
    error = "Choose a complete binary glTF 2.0 character.";
    if (bytes.size() < kJsonOffset || !bytes.starts_with("glTF") || ReadWord(bytes, 4) != kVersion ||
        ReadWord(bytes, 8) != bytes.size() || bytes.substr(16, 4) != "JSON")
        return false;
    const size_t length = ReadWord(bytes, 12);
    if (length % 4 || length > bytes.size() - kJsonOffset)
        return false;
    auto model = nlohmann::json::parse(bytes.substr(kJsonOffset, length), nullptr, false);
    if (!model.is_object() || !model.contains("meshes") || !model["meshes"].is_array())
        return false;
    if (HasExternalFiles(model))
    {
        error = "Export a GLB with embedded textures and buffers.";
        return false;
    }
    ModelAsset asset(GUID::Generate(), "Humanoid.glb");
    if (!asset.LoadFromData({reinterpret_cast<const uint8*>(bytes.data()), bytes.size()}) || asset.GetMeshes().empty())
    {
        if (!asset.GetLoadFailure().empty())
            error = asset.GetLoadFailure();
        return false;
    }
    Model = std::move(model);
    Binary = bytes.substr(kJsonOffset + length);
    error.clear();
    return true;
}

std::string CharacterDocument::Encode() const
{
    std::string metadata = Model.dump();
    while (metadata.size() % 4)
        metadata.push_back(' ');
    const size_t size = kJsonOffset + metadata.size() + Binary.size();
    if (size > std::numeric_limits<uint32>::max())
        return {};
    std::string bytes = "glTF";
    bytes.reserve(size);
    AppendWord(bytes, kVersion);
    AppendWord(bytes, static_cast<uint32>(size));
    AppendWord(bytes, static_cast<uint32>(metadata.size()));
    bytes += "JSON";
    bytes += metadata;
    bytes += Binary;
    return bytes;
}
}
