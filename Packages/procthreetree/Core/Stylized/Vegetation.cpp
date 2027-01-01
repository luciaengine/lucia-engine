#include "Vegetation.h"

#include "PlantBuilder.h"
#include "PlantCycle.h"
#include "PlantIllustration.h"

#include <algorithm>
#include <array>
#include <cmath>

#include <nlohmann/json.hpp>

namespace GameEngine::ProcThreeTree
{
namespace
{
using Json = nlohmann::json;

constexpr std::array<std::string_view, kHabitatCount> kHabitats = {
    "Woodland", "Cloud Forest", "Desert Bloom", "Mangrove Lagoon", "Frostwood", "Cherry Grove",
    "Giant Redwoods", "Luminous Caverns", "Windward Coast", "Golden Savanna", "Moonlit Marsh"
};

constexpr std::array<std::string_view, kHabitatCount * kSpecimensPerHabitat> kNames = {
    "Ancient oak", "Hooked spruce", "Flame maple", "Weeping willow", "Scarlet mushrooms",
    "Golden chanterelles", "Cushion moss", "Fiddlehead fern", "Climbing ivy",
    "Rainforest giant", "Tree fern", "Coral tree", "Wild banana", "Scarlet cup fungi",
    "Tank bromeliad", "Liverwort", "Elephant ear", "Split-leaf vine",
    "Saguaro", "Joshua tree", "Desert ironwood", "Desert rose", "Prickly pear",
    "Barrel cactus", "Blue agave", "Earthstar lichen", "Trumpet vine",
    "Red mangrove", "Black mangrove", "Screwpine", "Sea hibiscus", "Mangrove fern",
    "Orange fan fungi", "Glasswort", "Beach morning glory", "Mangrove seedling",
    "Snow pine", "Paper birches", "Alpine fir", "Winter rowan", "Winter mushrooms",
    "Dwarf juniper", "Reindeer lichen", "Snowdrops", "Winter ivy",
    "Flowering cherry", "Bamboo grove", "Wisteria", "Star magnolia", "Shiitake",
    "Bamboo shoots", "Petal moss", "Iris sedge", "Climbing rose",
    "Giant sequoia", "Coast redwood", "Western red cedar", "Nurse log hemlock", "Turkey tail fungi",
    "Porcini", "Sword fern", "Wood sorrel", "Star moss stump",
    "Luminous parasol", "Trumpet colony", "Violet coral fungus", "Bracket tower", "Bell mushrooms",
    "Glowing puffballs", "Starlight moss", "Spiral fern", "Amber mycelium",
    "Monterey cypress", "Shore pine", "Wild olive", "Strawberry tree", "Marram grass",
    "Sea thrift", "Ice plant", "Driftwood fungi", "Beach pea",
    "Baobab", "Umbrella thorn", "Doum palm", "Tree aloe", "Savanna grass",
    "Termite mushrooms", "Flame lily", "Resurrection moss", "Spiny euphorbia",
    "Bald cypress", "Marsh willow", "Lantern alder", "Lotus tree", "Cattails",
    "Violet ink caps", "Sundew moss", "Water lily", "Moonflower vine",
    "Mossy granite", "Jungle basalt", "Sandstone spire", "Tidal limestone", "Frosted slate",
    "Petal garden stone", "Fern crag", "Glowing geode", "Sea arch", "Savanna kopje", "Marsh shale"
};

struct Control
{
    const char* Key;
    const char* Label;
    double Default;
    double Min;
    double Max;
    double Step;
    int Specimen = -1;
};

constexpr Control kControls[] = {
    {"seed", "Seed", 334, 0, 999999, 1},
    {"size", "Size", 1, 0.2, 3, 0.01},
    {"detail", "Detail", 0.65, 0, 1, 0.01},
    {"density", "Density", 1, 0.4, 1.6, 0.01},
    {"shape", "Shape", 1, 0.5, 1.5, 0.01},
    {"hollowWidth", "Hollow width", 1, 0.7, 1.4, 0.01, 54},
    {"rootFlare", "Root flare", 1, 0.75, 1.28, 0.01, 54},
    {"crownBreak", "Broken crown height", 1, 0.2, 1.5, 0.01, 54},
    {"barkRelief", "Bark relief", 1, 0.3, 1.5, 0.01, 54},
    {"limbReach", "Branch reach", 1, 0.8, 1.3, 0.01, 54},
    {"blossomSize", "Blossom size", 1, 0.62, 1.35, 0.01, 45},
    {"petalCup", "Petal curl", 1, 0.35, 1.7, 0.01, 45},
    {"maturity", "Start maturity", 1, 0, 1, 0.01},
    {"growSeconds", "Grow time (s)", 0, 0, 600, 1},
    {"yearSeconds", "Year length (s)", 0, 0, 3600, 1},
    {"pixels", "Pixel resolution", 96, 32, 256, 1},
    {"influence", "Style influence", 0.8, 0, 1, 0.01}
};

bool StyleValid(const Json& style)
{
    if (!style.is_object() || !style.contains("palette") || !style["palette"].is_array() ||
        style["palette"].empty() || style["palette"].size() > kStylePaletteSize)
        return false;
    if (style.contains("name") && (!style["name"].is_string() || style["name"].get_ref<const std::string&>().size() > 1024))
        return false;
    for (const auto& c : style["palette"])
        if (!c.is_number_integer() || c < 0 || c > 0xffffff)
            return false;
    for (auto key : {"detail", "contrast"})
        if (!style.contains(key) || !style[key].is_number() || style[key] < 0 || style[key] > 1)
            return false;
    return true;
}

bool Normalize(Json& j, std::string& error)
{
    error.clear();
    if (!j.is_object() || !j.contains("specimen") || !j["specimen"].is_number_integer() ||
        j["specimen"] < 0 || j["specimen"] >= kNames.size())
    {
        error = "Choose a specimen from a vegetation habitat.";
        return false;
    }
    j["asset"] = "stylized";
    j["kind"] = "stylized";
    j["species"] = SpecimenName(j["specimen"].get<int>());
    if (!j.contains("output"))
        j["output"] = "model";
    if (j["output"] != "painted" && j["output"] != "pixel" && j["output"] != "model")
    {
        error = "Choose Painted 2D, Pixel art 2D, or 3D model.";
        return false;
    }
    if (!j.contains("season"))
        j["season"] = "original";
    if (!j["season"].is_string() ||
        std::ranges::find(kPlantSeasons, j["season"].get<std::string>()) == kPlantSeasons.end())
    {
        error = "Choose a season from the list.";
        return false;
    }
    for (const auto& field : kControls)
    {
        if (field.Specimen >= 0 && field.Specimen != j["specimen"])
            continue;
        auto& value = j[field.Key];
        if (value.is_null())
            value = field.Default;
        if (!value.is_number() || !std::isfinite(value.get<double>()))
        {
            error = std::string("Enter a number for ") + field.Label + ".";
            return false;
        }
        const double clamped = std::clamp(value.get<double>(), field.Min, field.Max);
        if (field.Step == 1)
            value = static_cast<int>(std::round(clamped));
        else
            value = clamped;
    }
    if (j.contains("style") && !StyleValid(j["style"]))
    {
        error = "Choose the reference image again to rebuild its style.";
        return false;
    }
    return true;
}
}

namespace
{
constexpr int kPlantSlots = kSpecimensPerHabitat - 1;
constexpr int kFirstRock = kHabitatCount * kPlantSlots;
}

int SpecimenIndex(int habitat, int slot)
{
    if (habitat < 0 || habitat >= kHabitatCount || slot < 0 || slot >= kSpecimensPerHabitat)
        return -1;
    return slot == kPlantSlots ? kFirstRock + habitat : habitat * kPlantSlots + slot;
}

int SpecimenHabitat(int index)
{
    if (SpecimenName(index).empty())
        return -1;
    return index >= kFirstRock ? index - kFirstRock : index / kPlantSlots;
}

int SpecimenSlot(int index)
{
    if (SpecimenName(index).empty())
        return -1;
    return index >= kFirstRock ? kPlantSlots : index % kPlantSlots;
}

bool HasRigidTrunk(int index)
{
    // Cavern canopies are fungi. Bamboo and banana have flexible stems.
    const int slot = SpecimenSlot(index);
    return slot >= 0 && slot < 4 && SpecimenHabitat(index) != 7 &&
           index != SpecimenIndex(5, 1) && index != SpecimenIndex(1, 3);
}

std::string_view HabitatName(int index)
{
    return index >= 0 && index < kHabitatCount ? kHabitats[index] : std::string_view{};
}

std::string_view SpecimenName(int index)
{
    return index >= 0 && index < static_cast<int>(kNames.size()) ? kNames[index] : std::string_view{};
}

std::string VegetationRecipe(int index)
{
    Json recipe{{"specimen", index}};
    std::string error;
    return Normalize(recipe, error) ? recipe.dump() : std::string{};
}

bool IsVegetationRecipe(std::string_view recipe)
{
    if (recipe.find("stylized") == std::string_view::npos)
        return false;
    const auto j = Json::parse(recipe, nullptr, false);
    return (j.contains("kind") && j["kind"] == "stylized") || (j.contains("asset") && j["asset"] == "stylized");
}

bool ResolveVegetation(std::string_view recipe, std::string& resolved, std::string& error)
{
    auto j = Json::parse(recipe, nullptr, false);
    if (!Normalize(j, error))
        return false;
    resolved = j.dump();
    return true;
}

bool DescribeVegetation(std::string_view recipe, InspectorDescriptor& descriptor, std::string& error)
{
    auto j = Json::parse(recipe, nullptr, false);
    if (!Normalize(j, error))
        return false;
    descriptor = {};
    descriptor.Species = j.at("species").get<std::string>();
    descriptor.Seed = j.at("seed").get<int>();
    descriptor.Kind = "stylized";
    descriptor.RecipeJson = j.dump();
    InspectorSection section;
    section.Id = "stylized";
    section.Title = HabitatName(SpecimenHabitat(j["specimen"].get<int>()));
    auto& output = section.Fields.emplace_back();
    output.Type = "choice";
    output.Key = "output";
    output.Label = "Output";
    output.StringValue = j["output"].get<std::string>();
    output.Options = {{"painted", "Painted 2D"}, {"pixel", "Pixel art 2D"}, {"model", "3D model"}};
    for (const auto& field : kControls)
    {
        if (field.Specimen >= 0 && field.Specimen != j["specimen"])
            continue;
        const std::string_view key = field.Key;
        if (key == "yearSeconds")
        {
            auto& season = section.Fields.emplace_back();
            season.Type = "choice";
            season.Key = "season";
            season.Label = "Start season";
            season.StringValue = j["season"].get<std::string>();
            season.Options = {{"original","Original"}, {"spring","Spring"}, {"summer","Summer"},
                              {"autumn","Autumn"}, {"winter","Winter"}};
        }
        if (key == "seed" || (key == "pixels" && j["output"] != "pixel") ||
            (key == "influence" && !j.contains("style")))
            continue;
        auto& f = section.Fields.emplace_back();
        f.Key = field.Key;
        f.Type = field.Step == 1 ? "int" : "slider";
        f.Label = field.Label;
        f.NumberValue = j[field.Key].get<double>();
        f.Min = field.Min;
        f.Max = field.Max;
        f.Step = field.Step;
    }
    descriptor.Tabs.push_back({"shape", "Shape", {std::move(section)}});
    return true;
}

PlantCycle ReadPlantCycle(const Json& recipe)
{
    PlantCycle cycle;
    const int specimen = recipe.at("specimen");
    if (SpecimenSlot(specimen) != kPlantSlots)
    {
        cycle.Maturity = recipe.value("maturity", 1.0f);
        cycle.GrowSeconds = recipe.value("growSeconds", 0.0f);
    }
    cycle.YearSeconds = recipe.value("yearSeconds", 0.0f);
    const auto season = recipe.value("season", std::string("original"));
    const auto found = std::ranges::find(kPlantSeasons, season);
    if (found != kPlantSeasons.end())
        cycle.Season = static_cast<int>(found - kPlantSeasons.begin());
    if (cycle.YearSeconds > 0 && !cycle.Season)
        cycle.Season = 2;
    const int habitat = SpecimenHabitat(specimen);
    cycle.Evergreen = specimen == 1 || specimen == 36 || specimen == 38 || habitat == 1 ||
                      habitat == 2 || habitat == 3 || habitat == 6 || habitat == 7 || habitat == 8;
    return cycle;
}

PlantPose PlantCycle::At(double seconds) const
{
    PlantPose pose;
    const float t = GrowSeconds > 0 ? static_cast<float>(std::clamp(seconds / GrowSeconds, 0.0, 1.0)) : 0;
    const float age = std::lerp(Maturity, 1.0f, t * t * (3 - 2 * t));
    // Shoots lengthen before the crown fills out. Keep the seedling visible at zero.
    pose.Height = 0.09f + age * (1.36f - 0.45f * age);
    pose.Spread = 0.035f + age * (0.50f + 0.465f * age);
    if (age >= 1)
        pose.Height = pose.Spread = 1;
    if (Season == 0)
        return pose;
    constexpr float palettes[4][4] = {
        {0.72f, 1.31f, 0.17f, 0.36f}, {0.17f, 0.92f, 0.11f, 0.38f},
        {1.62f, 0.36f, 0.025f, 0.13f}, {0.72f, 1.04f, 1.46f, 0.12f}
    };
    const float phase = YearSeconds > 0 ? static_cast<float>(std::fmod(std::max(seconds, 0.0), YearSeconds)
                                                              * 4 / YearSeconds) : 0;
    const int from = (Season - 1 + int(phase)) % 4;
    const float u = phase - int(phase);
    for (int i = 0; i < 4; ++i)
        pose.Palette[i] = std::lerp(palettes[from][i], palettes[(from + 1) % 4][i], u * u * (3 - 2 * u));
    if (Evergreen)
        pose.Palette[3] = std::lerp(pose.Palette[3], 1.0f, 0.65f);
    return pose;
}

namespace
{
// PNG and portable models capture the authored starting pose. Scene instances instead
// animate the mature shared mesh with their own transform and material payload.
void ApplyStartingPose(GeneratedAsset& asset, const PlantPose& pose)
{
    const auto& tint = pose.Palette;
    auto& colors = asset.Foliage.Color0;
    if (tint[3] < 1)
    {
        constexpr float ice[] = {0.35f, 0.51f, 0.68f};
        for (size_t i = 0; i < colors.size(); i += 4)
        {
            const float value = std::max({colors[i], colors[i + 1], colors[i + 2]});
            const float frost = std::max(tint[2] - 0.5f, 0.0f) * std::sqrt(value);
            for (int c = 0; c < 3; ++c)
                colors[i + c] = std::lerp(value * tint[c] + ice[c] * frost, colors[i + c], tint[3]);
        }
    }
    if (pose.Height == 1)
        return;
    for (auto* mesh : {&asset.Wood, &asset.Foliage})
        for (auto& vertex : mesh->Vertices)
        {
            vertex.Position[0] *= pose.Spread;
            vertex.Position[1] *= pose.Height;
            vertex.Position[2] *= pose.Spread;
            auto& n = vertex.Normal;
            const auto normal = Mathematics::Vector3{n[0], n[1] * pose.Spread / pose.Height, n[2]}.NormalizeOr({0,1,0});
            for (int c = 0; c < 3; ++c)
                n[c] = normal[c];
        }
    for (auto& collider : asset.Colliders)
    {
        for (auto* end : {&collider.Start, &collider.End})
        {
            end->x *= pose.Spread;
            end->y *= pose.Height;
            end->z *= pose.Spread;
        }
        collider.Radius *= pose.Spread;
    }
}
}

bool GrowVegetation(const Json& recipe, const GenerationOptions& options, GeneratedAsset& asset, std::string& error)
{
    auto j = recipe;
    if (!Normalize(j, error))
        return false;
    asset = {};
    asset.Kind = "stylized";
    asset.Species = j["species"].get<std::string>();
    asset.RecipeJson = j.dump();
    asset.Backend = "native";
    asset.Wood.Name = "Stems";
    asset.Foliage.Name = "Foliage";
    const auto index = j["specimen"].get<int>();
    const int habitat = SpecimenHabitat(index);
    const int slot = SpecimenSlot(index);
    VegetationPaint paint(j);
    PlantBuilder builder(asset, paint, j);
    if (slot < 4)
        GrowCanopy(builder, habitat, slot);
    else if (slot == kPlantSlots)
        GrowRock(builder, habitat);
    else
        GrowUnderstory(builder, habitat, slot - 4);
    builder.FinishCollars();
    if (!FinishPlant(asset, index, builder.Shape))
    {
        error = "The vegetation recipe produced an empty silhouette.";
        return false;
    }
    if (!options.GenerateColliders || j["output"] != "model")
        asset.Colliders.clear();

    const PlantCycle cycle = ReadPlantCycle(j);
    if (!options.AnimatePlantCycle || !cycle.Animated())
        ApplyStartingPose(asset, cycle.At(0));

    auto& material = asset.MatParams;
    material.HasVertexColorsWood = true;
    material.HasVertexColorsFoliage = true;
    material.BarkDepth = 0;
    const bool tree = HasRigidTrunk(index);
    material.FixedBase = slot == kPlantSlots || tree || index == 6;
    material.Unlit = tree;
    material.CustomPalette = (j.contains("style") && j["influence"] > 0) || cycle.Season != 0;
    material.LeafTransmission = 0.35f;
    material.BothFaces = true;
    if (j["output"] != "model")
    {
        const bool pixel = j["output"] == "pixel";
        const int resolution = builder.Detail < 0.33f ? 256 : builder.Detail > 0.8f ? 768 : 512;
        PlantIllustration illustration(asset, pixel ? j["pixels"].get<int>() : resolution, pixel, index);
        GeneratedTextureSet surfaces;
        if (options.GenerateMaps)
            paint.Generate(surfaces, pixel, &asset);
        illustration.PaintLayers(asset, surfaces.Albedo);
        if (!illustration.MakeLayers(asset, options.GenerateMaps, builder.Detail, error))
            return false;
        material.Unlit = true;
        material.IsCard = true;
        material.HasVertexColorsFoliage = false;
        material.HasVertexColorsWood = false;
        material.PixelArt = pixel;
    }
    else
    {
        if (options.GenerateMaps)
        {
            paint.Generate(asset.LeafMaps, false);
            if (!asset.Wood.Vertices.empty())
                asset.BarkMaps = asset.LeafMaps;
        }
        for (auto* mesh : {&asset.Wood, &asset.Foliage})
            if (!mesh->Vertices.empty())
                GenerateMeshTangents(*mesh);
    }
    asset.PbrFinished = options.GenerateMaps;
    return true;
}
}
