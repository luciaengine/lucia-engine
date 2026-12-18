#include "WorldCells.h"

#include "FileSystem/FileSystem.h"
#include "FileSystem/SharedFileRead.h"
#include "Scene/SceneIO.h"
#include "Types/FlatSet.h"
#include "Types/PathUtils.h"
#include "Types/Sha256.h"

#include <cmath>
#include <fstream>
#include <stdexcept>

#include <nlohmann/json.hpp>

namespace GameEngine::Tools
{
namespace
{
void ValidateBounds(const nlohmann::json& box, const std::string& name)
{
    if (!box.is_array() || box.size() != 6)
        throw std::runtime_error("Expected six bounds coordinates for " + name);
    for (size_t axis = 0; axis < 3; ++axis)
    {
        const double low = box[axis].get<double>();
        const double high = box[axis + 3].get<double>();
        if (!std::isfinite(low) || !std::isfinite(high) || low > high)
            throw std::runtime_error("Invalid cell bounds for " + name);
    }
}
}

void WriteWorldCells(const std::filesystem::path& output, const std::filesystem::path& bounds,
                     const std::filesystem::path& source)
{
    std::ifstream input(bounds);
    const auto boxes = nlohmann::json::parse(input);
    if (!boxes.is_object() || boxes.empty() || boxes.size() > 65536)
        throw std::runtime_error("Expected 1 to 65536 named world cells");
    FlatSet<std::string> owners;
    nlohmann::json cells = nlohmann::json::object();
    for (const auto& file : std::filesystem::directory_iterator(output))
    {
        if (file.path().extension() != ".scene")
            continue;
        const auto name = PathToUtf8(file.path().stem());
        const auto& box = boxes.at(name);
        ValidateBounds(box, name);
        const auto prepared = Scene::PrepareSceneFromFile(file.path());
        if (!prepared)
            throw std::runtime_error(Scene::GetLastSceneIOError().message);
        const auto info = Scene::DescribePreparedScene(*prepared);
        if (!info || info->empty())
            throw std::runtime_error("World cell has no entities: " + name);
        for (const auto& entity : *info)
        {
            if (owners.Contains(entity.Id))
                throw std::runtime_error("Multiple cells own entity " + entity.Id);
            owners.Insert(entity.Id);
        }
        const auto write = Scene::WriteSceneBinarySnapshot(file.path());
        if (!write)
            throw std::runtime_error(write.Error->message);
        ByteBuffer data;
        if (!ReadFileBytesShared(file.path().string() + ".snapshot", data, 256u * 1024u * 1024u))
            throw std::runtime_error("Could not read baked cell " + name);
        cells[name] = {{"bounds", box}, {"sha256", Hashing::Sha256(
            {reinterpret_cast<const char*>(data.Data()), data.Size()})}, {"entities", info->size()}};
    }
    if (cells.size() != boxes.size())
        throw std::runtime_error("The bounds must name exactly the selected groups");
    const auto document = nlohmann::json{{"format", 1}, {"scene", PathToUtf8(source.filename())}, {"cells", cells}};
    if (!FileSystem::ReplaceFileContents(output / "world.json", document.dump(2)))
        throw std::runtime_error("Could not publish world.json");
}
}
