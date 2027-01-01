#include "VegetationPage.h"

#include "Core/Engine.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Platform/Shell.h"
#include "ProcThreeTreeGlbExporter.h"
#include "ProcThreeTreeRuntime.h"
#include "Stylized/Vegetation.h"
#include "Types/PathUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/FloatField.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"
#include "UI/UiPostHandle.h"

#include <algorithm>
#include <random>
#include <utility>
#include <vector>

namespace GameEngine::ProcThreeTreeEditor
{
namespace
{

constexpr int kMaxSeed = 999999;
constexpr int kCanopyCount = 4;

bool ExportAnimatedGlb(std::string_view recipe, const std::filesystem::path& path, std::string& error)
{
    ProcThreeTree::GenerationOptions options{};
    options.GenerateLODs = false;
    options.GenerateMaps = true;
    options.GenerateColliders = false;
    ProcThreeTree::GeneratedAsset asset;
    return ProcThreeTree::ProcThreeTreeRuntime::Get().GenerateAsset(recipe, options, asset, error) &&
           ProcThreeTree::ExportGeneratedAssetToGlb(asset, path, &error);
}

void ShowRow(UIElement& panel, StringId id, bool visible)
{
    if (auto* row = panel.FindById(id))
    {
        if (visible)
            row->RemoveClass("ptt-hidden");
        else
            row->AddClass("ptt-hidden");
    }
}

} // namespace

VegetationPage::VegetationPage(UIElement& panel)
    : m_Panel(panel), m_Draft(nlohmann::json::parse(ProcThreeTree::VegetationRecipe(0)))
{
}

std::string VegetationPage::Recipe() const
{
    return m_Draft.dump();
}

std::string VegetationPage::Species() const
{
    return m_Draft.at("species").get<std::string>();
}

void VegetationPage::SetStatus(const std::string& message)
{
    if (auto* label = m_Panel.FindById<Label>("ptt-veg-status"_sid).Get())
        label->SetText(message);
}

void VegetationPage::Load(std::string_view recipe)
{
    std::string resolved;
    std::string error;
    if (!ProcThreeTree::ResolveVegetation(recipe, resolved, error))
    {
        SetStatus(error);
        return;
    }
    ++m_ReferenceRequest;
    m_PendingReference.clear();
    m_Draft = nlohmann::json::parse(resolved);
    Bind();
    SetStatus("Loaded " + Species() + ".");
}

void VegetationPage::Bind()
{
    // Older presets may have no animation fields. Never replace existing timing edits.
    m_Draft.emplace("maturity", 1.0);
    m_Draft.emplace("growSeconds", 0);
    m_Draft.emplace("season", "original");
    m_Draft.emplace("yearSeconds", 0);
    const int specimen = m_Draft.at("specimen");
    const int habitat = ProcThreeTree::SpecimenHabitat(specimen);
    if (auto* field = m_Panel.FindById<Dropdown>("ptt-veg-habitat"_sid).Get())
    {
        std::vector<std::string> habitats;
        for (int i = 0; i < ProcThreeTree::kHabitatCount; ++i)
            habitats.emplace_back(ProcThreeTree::HabitatName(i));
        field->SetOnValueChanged({});
        field->SetOptionsFromLabels(habitats, habitat);
        field->SetOnValueChanged([this, field](const std::string&) {
            const int slot = ProcThreeTree::SpecimenSlot(m_Draft.at("specimen").get<int>());
            BindSpecimens(field->GetSelectedIndex(), slot);
        });
    }
    BindSpecimens(habitat, ProcThreeTree::SpecimenSlot(specimen));

    if (auto* field = m_Panel.FindById<Dropdown>("ptt-veg-output"_sid).Get())
    {
        field->SetOnValueChanged({});
        field->SetOptions({{"painted", "Painted 2D"}, {"pixel", "Pixel art 2D"}, {"model", "3D model"}});
        field->SetSelectedValue(m_Draft.at("output").get<std::string>());
        ShowRow(m_Panel, "ptt-veg-pixels-row"_sid, field->GetSelectedValue() == "pixel");
        field->SetOnValueChanged([this](const std::string& output) {
            m_Draft["output"] = output;
            ShowRow(m_Panel, "ptt-veg-pixels-row"_sid, output == "pixel");
        });
    }

    BindInteger("seed", 0, kMaxSeed);
    BindInteger("pixels", 32, 256);
    BindScale("size");
    BindScale("detail");
    BindScale("density");
    BindScale("shape");
    BindScale("influence");
    BindScale("maturity");
    BindInteger("growSeconds", 0, 600);
    BindInteger("yearSeconds", 0, 3600);
    if (auto* field = m_Panel.FindById<Dropdown>("ptt-veg-season"_sid).Get())
    {
        field->SetOnValueChanged({});
        field->SetOptions({{"original", "Original"}, {"spring", "Spring"}, {"summer", "Summer"},
                           {"autumn", "Autumn"}, {"winter", "Winter"}});
        field->SetSelectedValue(m_Draft.at("season").get<std::string>());
        field->SetOnValueChanged([this](const std::string& season) {
            m_Draft["season"] = season;
            ShowTiming(m_Draft.at("maturity").get<float>());
        });
    }
    if (auto* button = m_Panel.FindById<Button>("ptt-veg-shuffle"_sid).Get())
        button->SetOnClick([this](UIEvent&) {
            static std::mt19937 generator{std::random_device{}()};
            const int seed = std::uniform_int_distribution<int>(0, kMaxSeed)(generator);
            m_Draft["seed"] = seed;
            if (auto* field = m_Panel.FindById<IntField>("ptt-veg-seed"_sid).Get())
                field->SetValueWithoutNotify(seed);
        });
    if (auto* button = m_Panel.FindById<Button>("ptt-veg-reference"_sid).Get())
        button->SetOnClick([this](UIEvent&) { ChooseReference(); });
    if (auto* button = m_Panel.FindById<Button>("ptt-veg-clear"_sid).Get())
        button->SetOnClick([this](UIEvent&) {
            ++m_ReferenceRequest;
            m_PendingReference.clear();
            m_Draft.erase("style");
            ShowReference();
            SetStatus("Restored the habitat palette.");
        });
    if (auto* button = m_Panel.FindById<Button>("ptt-veg-export"_sid).Get())
        button->SetOnClick([this](UIEvent&) { Export(ExportFormat::Sheet); });
    if (auto* button = m_Panel.FindById<Button>("ptt-veg-export-glb"_sid).Get())
        button->SetOnClick([this](UIEvent&) { Export(ExportFormat::AnimatedGlb); });
    BindTextureExport();
    ShowReference();
}

void VegetationPage::BindTextureExport()
{
    // The full atlas precedes the 16 tiles in Paint order. Preserve the export choice on Load.
    if (auto* field = m_Panel.FindById<Dropdown>("ptt-veg-surface"_sid).Get())
    {
        field->SetOptions({
            {"atlas", "All materials"},
            {"bark", "Bark"}, {"leaf", "Leaf"}, {"petal", "Petal"}, {"moss", "Moss"},
            {"spots", "Spotted cap"}, {"gills", "Gills"}, {"grass", "Grass"}, {"stone", "Stone"},
            {"pine", "Pine"}, {"stem", "Stem"}, {"fruit", "Fruit"}, {"cap", "Cap"},
            {"birch", "Birch"}, {"cactus", "Cactus"}, {"rings", "Growth rings"}, {"snow", "Snow"}
        }, std::max(0, field->GetSelectedIndex()));
    }
    if (auto* field = m_Panel.FindById<Dropdown>("ptt-veg-channel"_sid).Get())
    {
        field->SetOptions({
            {"color", "Color"}, {"normal", "Normal"},
            {"ormh", "Occlusion / roughness / metallic / height"}, {"scatter", "Scatter"}
        }, std::max(0, field->GetSelectedIndex()));
    }
    if (auto* button = m_Panel.FindById<Button>("ptt-veg-export-texture"_sid).Get())
        button->SetOnClick([this](UIEvent&) { Export(ExportFormat::Texture); });
}

void VegetationPage::BindSpecimens(int habitat, int slot)
{
    const auto select = [this, habitat](int slotIndex) {
        const int index = ProcThreeTree::SpecimenIndex(habitat, slotIndex);
        m_Draft["specimen"] = index;
        m_Draft["species"] = std::string(ProcThreeTree::SpecimenName(index));
        ShowTiming(m_Draft.at("maturity").get<float>());
    };
    select(slot);
    auto* field = m_Panel.FindById<Dropdown>("ptt-veg-specimen"_sid).Get();
    if (!field)
        return;

    std::vector<Dropdown::Option> specimens;
    for (int i = 0; i < ProcThreeTree::kSpecimensPerHabitat; ++i)
    {
        Dropdown::Option option{};
        option.value = std::to_string(i);
        option.label = std::string(ProcThreeTree::SpecimenName(ProcThreeTree::SpecimenIndex(habitat, i)));
        option.separatorBefore = i == kCanopyCount || i == ProcThreeTree::kSpecimensPerHabitat - 1;
        specimens.push_back(std::move(option));
    }
    field->SetOnValueChanged({});
    field->SetOptions(specimens, slot);
    field->SetOnValueChanged([field, select](const std::string&) { select(field->GetSelectedIndex()); });
}

void VegetationPage::BindInteger(const std::string& key, int minimum, int maximum)
{
    if (auto* field = m_Panel.FindById<IntField>(HashStringId("ptt-veg-" + key)).Get())
    {
        field->SetRange(minimum, maximum);
        field->SetValueWithoutNotify(m_Draft.at(key).get<int>());
        field->SetOnValueChanged([this, key](int value) {
            m_Draft[key] = value;
            if (key == "growSeconds" || key == "yearSeconds")
                ShowTiming(m_Draft.at("maturity").get<float>());
        });
    }
}

void VegetationPage::BindScale(const std::string& key)
{
    const std::string id = "ptt-veg-" + key;
    const auto slider = m_Panel.FindById<Slider>(HashStringId(id));
    const auto field = m_Panel.FindById<FloatField>(HashStringId(id + "-value"));
    if (!slider.Get() || !field.Get())
        return;

    const float initial = m_Draft.at(key).get<float>();
    slider.Get()->SetValueWithoutNotify(initial);
    field.Get()->SetValueRange(slider.Get()->GetMin(), slider.Get()->GetMax());
    field.Get()->SetValueWithoutNotify(initial);
    const auto showValue = [this, field, key](float value) {
        if (auto* number = field.Get())
            number->SetValueWithoutNotify(value);
        if (key == "maturity")
            ShowTiming(value);
    };
    slider.Get()->SetOnValueChanging(showValue);
    slider.Get()->SetOnCancel([slider, showValue]() {
        if (auto* track = slider.Get())
            showValue(track->GetValue());
    });
    slider.Get()->SetOnValueChanged([this, key, showValue](float value) {
        showValue(value);
        m_Draft[key] = value;
    });
    field.Get()->SetOnValueChanged([this, key, slider](float value) {
        if (auto* track = slider.Get())
            track->SetValueWithoutNotify(value);
        m_Draft[key] = value;
        if (key == "maturity")
            ShowTiming(value);
    });
}

void VegetationPage::ShowTiming(float maturity)
{
    if (auto* hint = m_Panel.FindById<Label>("ptt-veg-growth-hint"_sid).Get())
    {
        const auto slot = ProcThreeTree::SpecimenSlot(m_Draft.at("specimen").get<int>());
        if (slot == ProcThreeTree::kSpecimensPerHabitat - 1)
            hint->SetText("Rock stays full size.");
        else if (m_Draft.at("growSeconds") == 0)
            hint->SetText("0 holds the starting stage.");
        else
            hint->SetText(maturity >= 1 ? "Start below 1 to grow." : "Grows once to full size.");
    }
    if (auto* hint = m_Panel.FindById<Label>("ptt-veg-year-hint"_sid).Get())
    {
        if (m_Draft.at("yearSeconds") == 0)
            hint->SetText("0 holds the chosen season.");
        else
            hint->SetText(m_Draft.at("season") == "original" ? "Cycles from summer." : "Repeats all four seasons.");
    }
}

void VegetationPage::ShowReference()
{
    const auto style = m_Draft.find("style");
    const bool present = style != m_Draft.end() && style->is_object();
    const bool sampling = !m_PendingReference.empty();
    if (auto* label = m_Panel.FindById<Label>("ptt-veg-reference-name"_sid).Get())
    {
        const std::string name = present ? style->value("name", "Embedded palette") : "Habitat palette";
        label->SetText(sampling ? "Sampling " + m_PendingReference + "…" : name);
    }
    if (auto* button = m_Panel.FindById<Button>("ptt-veg-clear"_sid).Get())
        button->SetEnabled(present || sampling);
    // No action may consume the previous palette while a new one is being decoded.
    for (const StringId id : {"ptt-veg-apply"_sid, "ptt-veg-spawn"_sid, "ptt-veg-preview"_sid,
                              "ptt-veg-save"_sid, "ptt-veg-export"_sid, "ptt-veg-export-glb"_sid,
                              "ptt-veg-export-texture"_sid})
        if (auto* button = m_Panel.FindById<Button>(id).Get())
            button->SetEnabled(!sampling);
    ShowRow(m_Panel, "ptt-veg-influence-row"_sid, present);
}

void VegetationPage::ChooseReference()
{
    const auto path = Platform::SelectFile({}, "Reference image", "*.png;*.jpg;*.jpeg");
    if (path.empty())
        return;

    m_PendingReference = PathToUtf8(path.filename());
    SetStatus({});
    ShowReference();
    EngineCore::GetInstance().GetJobSystem().EnqueueWork(
        [this, post = m_Panel.GetPostHandle(), request = ++m_ReferenceRequest, path, recipe = Recipe()]() mutable {
            std::string error;
            const bool ok = ProcThreeTree::ApplyStyleReference(path, recipe, error);
            Platform::ReleaseTransientFiles({path});
            post.Post([this, request, ok, error, recipe = std::move(recipe)] {
                if (request != m_ReferenceRequest)
                    return;
                m_PendingReference.clear();
                if (!ok)
                {
                    ShowReference();
                    SetStatus(error);
                    return;
                }
                // Keep any specimen and seed edits made while decoding the reference.
                m_Draft["style"] = nlohmann::json::parse(recipe).at("style");
                ShowReference();
                SetStatus("Reference palette embedded.");
            });
        },
        JobSystem::JobPriority::Background);
}

void VegetationPage::Export(ExportFormat format)
{
    const bool glb = format == ExportFormat::AnimatedGlb;
    const int habitat = ProcThreeTree::SpecimenHabitat(m_Draft.at("specimen").get<int>());
    const std::string extension = glb ? ".glb" : ".png";
    std::string name = glb ? Species() : std::string(ProcThreeTree::HabitatName(habitat));
    const char* label = glb ? "Animated GLB" : "Vegetation sheet";
    int surface = -1;
    int channel = 0;
    if (format == ExportFormat::Texture)
    {
        auto* material = m_Panel.FindById<Dropdown>("ptt-veg-surface"_sid).Get();
        auto* map = m_Panel.FindById<Dropdown>("ptt-veg-channel"_sid).Get();
        if (!material || !map || material->GetSelectedIndex() < 0 || map->GetSelectedIndex() < 0)
        {
            SetStatus("Choose a material and a texture channel.");
            return;
        }
        surface = material->GetSelectedIndex() - 1;
        channel = map->GetSelectedIndex();
        name += "-" + material->GetSelectedValue() + "-" + map->GetSelectedValue();
        label = "Vegetation texture";
    }
    const auto path = Platform::SaveFile(name + extension, label, glb ? "*.glb" : "*.png");
    if (path.empty())
        return;
    if (LowerCaseExtension(path) != extension)
    {
        SetStatus("Choose a filename ending in " + extension + ".");
        return;
    }

    SetStatus("Exporting " + PathToUtf8(path.filename()) + "…");
    EngineCore::GetInstance().GetJobSystem().EnqueueWork(
        [this, post = m_Panel.GetPostHandle(), path, recipe = Recipe(), format, surface, channel] {
            std::string error;
            bool ok = false;
            switch (format)
            {
            case ExportFormat::Sheet:
                ok = ProcThreeTree::ExportVegetationSheet(recipe, path, error);
                break;
            case ExportFormat::Texture:
                ok = ProcThreeTree::ExportVegetationTexture(recipe, surface, channel, path, error);
                break;
            case ExportFormat::AnimatedGlb:
                ok = ExportAnimatedGlb(recipe, path, error);
                break;
            }
            post.Post([this, ok, error, path] {
                SetStatus(ok ? "Saved " + PathToUtf8(path) : "Export failed. " + error);
            });
        },
        JobSystem::JobPriority::Background);
}

} // namespace GameEngine::ProcThreeTreeEditor
