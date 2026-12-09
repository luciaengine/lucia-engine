#include "Editor/Settings/Physics/PhysicsSettingsPage.h"
#include "PhysicsECS/Systems/PhysicsWorldBootstrapSystem.h"

#include "Core/Engine.h"
#include "Editor/Settings/EditorSettingsRegistry.h"
#include "Editor/Settings/PhysicsProjectSettings.h"

namespace GameEngine::Editor
{
namespace
{
using Settings = Physics::PhysicsWorldSettings;
using Backend = Physics::PhysicsBackend;

const std::filesystem::path& ProjectRoot()
{
    return EngineCore::GetInstance().GetWorkspaceRoot();
}

Settings ReadSettings()
{
    return PhysicsProjectSettings::Load(ProjectRoot());
}

void SaveBackend(const std::string& value)
{
    Backend selected{};
    if (!Physics::TryParsePhysicsBackend(value, selected))
        return;
    auto settings = ReadSettings();
    const auto saved = settings.backend == Backend::ProjectDefault ? Physics::DefaultPhysicsBackend() : settings.backend;
    if (selected == saved)
        return;
    settings.backend = selected;
    if (PhysicsProjectSettings::SaveSimulationSettings(ProjectRoot(), settings))
        PhysicsECS::PhysicsWorldBootstrapSystem::SetProjectSettings(settings);
}

SettingsFieldDescriptor BackendRow()
{
    SettingsFieldDescriptor row;
    row.Label = "Physics Backend";
    row.Tooltip = "Solver for the next Play session and exported games. A scene can override this setting.";
    row.InfoCard = "Box3D simulates 3D rigid bodies. Box2D simulates on the XY plane. Choose Jolt for character controllers, terrain, or mesh colliders.";
    row.SearchKeywords = "physics solver box3d box2d jolt";
    SettingsFieldDescriptor::DropdownField dropdown;
    for (auto backend : {Backend::Box3D, Backend::Box2D, Backend::Jolt})
        if (Physics::IsPhysicsBackendAvailable(backend))
            dropdown.Options.emplace_back(Physics::PhysicsBackendName(backend));
    dropdown.DefaultValue = Physics::PhysicsBackendName(Physics::DefaultPhysicsBackend());
    dropdown.Get = [] {
        const auto backend = ReadSettings().backend;
        return std::string(Physics::PhysicsBackendName(backend == Backend::ProjectDefault ? Physics::DefaultPhysicsBackend() : backend));
    };
    dropdown.Set = SaveBackend;
    row.Control = std::move(dropdown);
    return row;
}

template<class Field, class Access, class Value>
SettingsFieldDescriptor NumericRow(const char* label, const char* section, Value minimum, Value maximum, Access access)
{
    SettingsFieldDescriptor row;
    row.Label = label;
    row.SectionHeader = section;
    row.SearchKeywords = "physics gravity simulation stepping";
    Field field;
    Settings defaults;
    field.DefaultValue = access(defaults);
    field.MinValue = minimum;
    field.MaxValue = maximum;
    field.Get = [access] { auto settings = ReadSettings(); return access(settings); };
    field.Set = [access](Value value) {
        auto settings = ReadSettings();
        access(settings) = value;
        PhysicsProjectSettings::SaveSimulationSettings(ProjectRoot(), settings);
    };
    row.Control = std::move(field);
    return row;
}
}

void RegisterPhysicsSettingsCategory()
{
    SettingsCategoryDescriptor page;
    page.CategoryId = "physics";
    page.Title = "Physics";
    page.TreeRowClass = "physics-row";
    page.Group = SettingsCategoryGroup::ProjectSettings;
    page.Fields.push_back(BackendRow());
    using Number = SettingsFieldDescriptor::NumberField;
    using Integer = SettingsFieldDescriptor::IntegerField;
    page.Fields.push_back(NumericRow<Number>("X", "Gravity", -1000.f, 1000.f, [](Settings& settings) -> auto& { return settings.gravity.x; }));
    page.Fields.push_back(NumericRow<Number>("Y", "", -1000.f, 1000.f, [](Settings& settings) -> auto& { return settings.gravity.y; }));
    page.Fields.push_back(NumericRow<Number>("Z", "", -1000.f, 1000.f, [](Settings& settings) -> auto& { return settings.gravity.z; }));
    page.Fields.push_back(NumericRow<Number>("Fixed Time Step", "Simulation", 0.0001f, 1.f, [](Settings& settings) -> auto& { return settings.fixedTimeStep; }));
    page.Fields.push_back(NumericRow<Integer>("Max Sub Steps", "", 1, 128, [](Settings& settings) -> auto& { return settings.maxSubSteps; }));
    page.Fields.push_back(NumericRow<Integer>("Collision Steps", "", 1, 128, [](Settings& settings) -> auto& { return settings.collisionSteps; }));
    EditorSettingsRegistry::Get().RegisterCategory(std::move(page));
}
}
