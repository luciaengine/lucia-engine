#include "FramingPreview.h"

#include "Engine/Rendering/PrimitiveGenerator.h"
#include "LevelDesign/PlacementView.h"
#include "Mathematics/WorldPosition.h"
#include "Types/StringUtils.h"

#include <nlohmann/json.hpp>

#include <array>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace GameEngine::Tools
{
namespace
{
using json = nlohmann::json;
using Engine::Renderer::PrimitiveGenerator;
using LevelDesign::PlacementObject;
using LevelDesign::PlacementView;
using Mathematics::Quaternion;
using Mathematics::Vector3;
using Mathematics::WorldPosition;
using Rgb = std::array<unsigned char, 3>;

constexpr std::size_t kMaxFramingObjects = 8192;
constexpr Rgb kBackground{24, 30, 40};
constexpr std::array<Rgb, 8> kPalette{{
    {81, 200, 176}, {240, 171, 90}, {118, 169, 243}, {224, 120, 157},
    {166, 207, 106}, {192, 149, 239}, {244, 209, 113}, {118, 202, 235},
}};

template <std::size_t Count>
std::array<double, Count> ReadTuple(const json& values, std::string_view field)
{
    if (!values.is_array() || values.size() != Count)
        throw std::invalid_argument(std::string(field) + " must contain " + std::to_string(Count) + " numbers");
    std::array<double, Count> result{};
    for (std::size_t index = 0; index < result.size(); ++index)
    {
        if (!values[index].is_number())
            throw std::invalid_argument(std::string(field) + " must contain only numbers");
        result[index] = values[index].get<double>();
        if (!std::isfinite(result[index]))
            throw std::invalid_argument(std::string(field) + " requires finite numbers");
    }
    return result;
}

WorldPosition ReadWorldPoint(const json& values, std::string_view field)
{
    const auto [x, y, z] = ReadTuple<3>(values, field);
    return {x, y, z};
}

bool IsFinite(const Vector3& value)
{
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

PlacementObject ExplicitBounds(const std::string& id, const json& bounds, const WorldPosition& anchor)
{
    const auto low = ReadWorldPoint(bounds.at("min"), "bounds.min") - anchor;
    const auto high = ReadWorldPoint(bounds.at("max"), "bounds.max") - anchor;
    const auto halfExtents = (high - low) * 0.5f;
    if (!IsFinite(halfExtents) || halfExtents.x <= 0.0f || halfExtents.y <= 0.0f || halfExtents.z <= 0.0f)
        throw std::invalid_argument("Explicit bounds for " + id + " need finite, positive size on every axis");
    return {id, low + halfExtents, {}, halfExtents, true};
}

std::optional<PlacementObject> ReadPrimitiveCube(const json& entity, const WorldPosition& anchor, std::string& reason)
{
    const auto& id = entity.at("id").get_ref<const std::string&>();
    const auto& fields = entity.at("properties");
    const auto mesh = fields.find("meshrenderer");
    if (mesh == fields.end())
    {
        reason = "noMeshRenderer";
        return {};
    }
    if (!mesh->value("enabled", true) || ToLowerAscii(mesh->value("shadowcasting", "")) == "shadowsonly")
    {
        reason = "meshHidden";
        return {};
    }
    if (ToLowerAscii(mesh->value("meshprimitive", "")) != "cube")
    {
        reason = "meshNeedsExplicitBounds";
        return {};
    }
    if (!entity.at("parent").is_null())
    {
        reason = "parentedTransformNeedsExplicitBounds";
        return {};
    }

    const auto transform = fields.value("transform", json::object());
    if (transform.contains("basis"))
    {
        reason = "transformBasisNeedsExplicitBounds";
        return {};
    }
    const auto position = ReadWorldPoint(transform.value("position", json::array({0, 0, 0})), "Transform.position") - anchor;
    const auto [sx, sy, sz] = ReadTuple<3>(transform.value("scale", json::array({1, 1, 1})), "Transform.scale");
    const auto [rx, ry, rz, rw] = ReadTuple<4>(transform.value("rotation", json::array({0, 0, 0, 1})), "Transform.rotation");
    const auto unit = PrimitiveGenerator::MakePrimitiveLocalBounds(nullptr, PrimitiveGenerator::CubeGuid()).Box.halfExtents;
    const Vector3 extents{unit.x * static_cast<float>(std::abs(sx)),
                          unit.y * static_cast<float>(std::abs(sy)),
                          unit.z * static_cast<float>(std::abs(sz))};
    const Quaternion rotation{static_cast<float>(rw), static_cast<float>(rx),
                              static_cast<float>(ry), static_cast<float>(rz)};
    const float length = glm::dot(rotation.GetGLM(), rotation.GetGLM());
    if (!IsFinite(position) || !IsFinite(extents) || extents.x <= 0.0f || extents.y <= 0.0f || extents.z <= 0.0f ||
        !std::isfinite(length) || length <= 0.0f)
    {
        reason = "invalidCubeTransform";
        return {};
    }
    return PlacementObject{id, position, rotation.Normalized(), extents, true};
}

std::string EncodeProxyPixels(const PlacementView& view)
{
    std::string image = "P6\n" + std::to_string(PlacementView::Width) + " " +
        std::to_string(PlacementView::Height) + "\n255\n";
    image.reserve(image.size() + view.Samples.size() * sizeof(Rgb));
    for (int sample : view.Samples)
    {
        const auto& color = sample < 0 ? kBackground : kPalette[static_cast<std::size_t>(sample) % kPalette.size()];
        image.append(reinterpret_cast<const char*>(color.data()), color.size());
    }
    return image;
}

} // namespace

FramingPreview MakeFramingPreview(const std::filesystem::path& cameraPath, const json& entities)
{
    std::ifstream input(cameraPath);
    if (!input)
        throw std::runtime_error("Could not open framing camera file");
    json request;
    input >> request;
    const auto eye = ReadWorldPoint(request.at("eye"), "eye");
    const auto target = ReadWorldPoint(request.at("target"), "target") - eye;
    if (!IsFinite(target) || !std::isfinite(target.LengthSquared()))
        throw std::invalid_argument("Use a camera target within the finite framing range");

    const auto overrides = request.value("bounds", json::object());
    if (!overrides.is_object())
        throw std::invalid_argument("bounds must map exact catalog entity IDs to world min and max points");
    std::size_t usedOverrides = 0;
    std::vector<PlacementObject> objects;
    std::vector<std::string_view> sources;
    json skipped = json::array();
    for (const auto& entity : entities)
    {
        const auto& id = entity.at("id").get_ref<const std::string&>();
        if (const auto bounds = overrides.find(id); bounds != overrides.end())
        {
            objects.push_back(ExplicitBounds(id, *bounds, eye));
            sources.push_back("explicitBounds");
            ++usedOverrides;
        }
        else
        {
            std::string reason;
            try
            {
                if (auto object = ReadPrimitiveCube(entity, eye, reason))
                {
                    objects.push_back(std::move(*object));
                    sources.push_back("primitiveCube");
                    continue;
                }
            }
            catch (const std::invalid_argument&)
            {
                reason = "invalidCubeTransform";
            }
            catch (const json::exception&)
            {
                reason = "invalidMeshOrTransform";
            }
            skipped.push_back({{"entityId", id}, {"reason", reason}});
        }
    }
    if (usedOverrides != overrides.size())
        throw std::invalid_argument("Explicit bounds use an entity ID outside the selected catalog");
    if (objects.size() > kMaxFramingObjects)
        throw std::invalid_argument("Framing supports at most 8192 proxy objects. Select a smaller scene subset.");

    const auto view = LevelDesign::InspectPlacement(objects, {{}, target,
        request.value("verticalFovDegrees", 60.0f), request.value("near", 0.1f), request.value("far", 10000.0f)});
    if (!view)
        throw std::invalid_argument("Use distinct camera eye and target, a field of view in (0, 179), and 0 < near < far");
    json coverage = json::array();
    for (std::size_t index = 0; index < objects.size(); ++index)
        coverage.push_back({{"entityId", objects[index].Id}, {"source", sources[index]},
                            {"projected", view->Projected[index]}, {"visible", view->Visible[index]},
                            {"rgb", kPalette[index % kPalette.size()]}});
    json report{{"format", 1}, {"width", PlacementView::Width}, {"height", PlacementView::Height},
                {"image", "framing.ppm"}, {"coverage", coverage}, {"skipped", skipped},
                {"backgroundRgb", kBackground}};
    return {report.dump(2) + '\n', EncodeProxyPixels(*view)};
}

} // namespace GameEngine::Tools
