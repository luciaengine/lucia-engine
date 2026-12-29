#include "Terrain/TerrainMaterialDropModal.h"

#include "Assets/AssetManager.h"
#include "Assets/MaterialAsset.h"
#include "Assets/TerrainMaterialLibraryAsset.h"
#include "Components/Terrain/Terrain.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "EditorChangeNotifications.h"
#include "Input/KeyCodes.h"
#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Logger/Logger.h"
#include "Terrain/TerrainLayers.h"
#include "Terrain/TerrainMaterialLibraryInspector.h"
#include "Terrain/TerrainMaterialLibraryMint.h"
#include "Terrain/TerrainMaterialRecord.h"
#include "Terrain/TerrainRoleMaterials.h"
#include "UI/ControlLayoutLoader.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/StyleProperties.h"
#include "UI/UIEvents.h"
#include "UI/UIManager.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace GameEngine
{
namespace
{

constexpr const char* kLayoutAssetPath =
    "UI/controls/TerrainMaterialDropModal/TerrainMaterialDropModal.uxml";
constexpr std::array<std::string_view, 4> kRequiredIds = {
    "terrain-material-drop-title",
    "terrain-material-drop-message",
    "terrain-material-drop-layers",
    "terrain-material-drop-cancel",
};

GUID ResolveMaterialTextureGuid(AssetManager& assets,
                                const MaterialDocument& doc,
                                const char* primarySlot,
                                const char* fallbackSlot = nullptr)
{
    auto lookup = [&](const char* slot) -> GUID {
        if (!slot)
            return GUID::Null();
        if (auto it = doc.textures.find(slot); it != doc.textures.end() && !it->second.empty())
        {
            const GUID g(it->second);
            if (!g.IsNull())
                return g;
        }
        if (auto pit = doc.texturePaths.find(slot); pit != doc.texturePaths.end() && !pit->second.empty())
        {
            const std::filesystem::path p(pit->second);
            const GUID g = assets.ResolveAssetGuid(p);
            if (!g.IsNull())
                return g;
        }
        return GUID::Null();
    };
    const GUID primary = lookup(primarySlot);
    if (!primary.IsNull())
        return primary;
    return lookup(fallbackSlot);
}

bool TryReadFloatProperty(const MaterialDocument& doc, const char* key, float& outValue)
{
    auto it = doc.properties.find(key);
    if (it == doc.properties.end())
        return false;
    if (const auto* f = std::get_if<float>(&it->second))
    {
        outValue = *f;
        return std::isfinite(*f);
    }
    return false;
}

bool TryReadColorProperty(const MaterialDocument& doc, const char* key, float& r, float& g, float& b)
{
    auto it = doc.properties.find(key);
    if (it == doc.properties.end())
        return false;
    if (const auto* vec = std::get_if<std::vector<float>>(&it->second); vec && vec->size() >= 3u)
    {
        r = (*vec)[0];
        g = (*vec)[1];
        b = (*vec)[2];
        return std::isfinite(r) && std::isfinite(g) && std::isfinite(b);
    }
    return false;
}

void NotifyTerrainChanged(Editor::EditorChangeNotifications* notifications,
                          ECS::World& world,
                          ECS::EntityHandle entity)
{
    if (!notifications || !entity.IsValid() || !world.IsValid(entity))
        return;
    Editor::EditorChangeNotifications::ComponentChangedEvent ev{};
    ev.world = &world;
    ev.entity = entity;
    ev.componentType = ECS::GetComponentTypeId<Components::Terrain>();
    ev.kind = Editor::EditorChangeNotifications::ChangeKind::Commit;
    notifications->NotifyComponentChanged(ev);
}

void ApplyMaterialDocToEntry(TerrainMaterialEntry& entry,
                             const std::string& displayName,
                             const MaterialDocument& doc,
                             AssetManager& assets)
{
    if (!displayName.empty())
        entry.Name = displayName;

    const GUID albedoGuid = ResolveMaterialTextureGuid(assets, doc, "albedoMap", "baseColorMap");
    const GUID normalGuid = ResolveMaterialTextureGuid(assets, doc, "normalMap");
    const GUID ormGuid = ResolveMaterialTextureGuid(assets, doc, "ormMap");

    entry.AlbedoTexture = albedoGuid;
    entry.AlbedoTexturePath.clear();
    entry.NormalTexture = normalGuid;
    entry.NormalTexturePath.clear();
    entry.OrmTexture = ormGuid;
    entry.OrmTexturePath.clear();

    float r = 1.0f, g = 1.0f, b = 1.0f;
    if (TryReadColorProperty(doc, "baseColor", r, g, b))
    {
        entry.AlbedoR = std::clamp(r, 0.0f, 1.0f);
        entry.AlbedoG = std::clamp(g, 0.0f, 1.0f);
        entry.AlbedoB = std::clamp(b, 0.0f, 1.0f);
    }
    else if (!albedoGuid.IsNull())
    {
        entry.AlbedoR = 1.0f;
        entry.AlbedoG = 1.0f;
        entry.AlbedoB = 1.0f;
    }

    float roughness = entry.Roughness;
    if (TryReadFloatProperty(doc, "roughness", roughness))
        entry.Roughness = std::clamp(roughness, 0.04f, 1.0f);

    float normalStrength = entry.NormalStrength;
    if (TryReadFloatProperty(doc, "normalStrength", normalStrength))
        entry.NormalStrength = std::clamp(normalStrength, 0.0f, 4.0f);
}

} // namespace

bool ApplyAssetToTerrainLayer(ECS::World& world,
                              ECS::EntityHandle terrainEntity,
                              uint32_t role,
                              const std::filesystem::path& assetPath,
                              AssetType assetType,
                              Editor::UndoRedoService* undo,
                              Editor::EditorChangeNotifications* notifications,
                              const std::function<void()>& onDirty)
{
    if (!terrainEntity.IsValid() || !world.IsValid(terrainEntity) ||
        role >= Terrain::kTerrainLayerRoleCount)
        return false;
    if (assetType != AssetType::Material && assetType != AssetType::Texture)
        return false;

    const auto* terrain = world.GetComponent<Components::Terrain>(terrainEntity);
    if (!terrain)
        return false;

    auto& engine = EngineCore::GetInstance();
    if (!engine.IsInitialized())
        return false;
    AssetManager& assets = engine.GetAssetManager();
    const GUID assetGuid = assets.ResolveAssetGuid(assetPath);
    if (assetGuid.IsNull())
        return false;

    TerrainMaterialLibraryAsset* library = Editor::TerrainRoleMaterials::ResolveLibrary(*terrain);
    if (assetType == AssetType::Material && !library && !engine.GetResolvedAssetRoot().empty())
    {
        (void)Editor::MintTerrainMaterialLibraryFor(
            world, terrainEntity, engine.GetResolvedAssetRoot(), "Terrain Materials", assets, undo);
        terrain = world.GetComponent<Components::Terrain>(terrainEntity);
        if (!terrain)
            return false;
        library = Editor::TerrainRoleMaterials::ResolveLibrary(*terrain);
    }

    if (assetType == AssetType::Texture)
    {
        if (library)
        {
            const uint8_t slotId = terrain->LayerRoleSlot[role];
            const std::string label =
                std::string("Assign Terrain Layer Texture (") + TerrainLayers::kNames[role] + ")";
            Editor::TerrainRoleMaterials::EditLibraryUndoable(
                library, undo, label, onDirty,
                [slotId, role, assetGuid](std::vector<TerrainMaterialEntry>& entries) {
                    TerrainMaterialEntry* entry = FindTerrainMaterialBySlotIdMutable(entries, slotId);
                    if (!entry)
                    {
                        TerrainMaterialEntry created{};
                        created.SlotId = slotId;
                        created.Name = TerrainLayers::kNames[role];
                        entries.push_back(std::move(created));
                        entry = &entries.back();
                    }
                    const bool hadTexture = !entry->AlbedoTexture.IsNull() || !entry->AlbedoTexturePath.empty();
                    entry->AlbedoTexture = assetGuid;
                    entry->AlbedoTexturePath.clear();
                    if (!hadTexture)
                    {
                        entry->AlbedoR = 1.0f;
                        entry->AlbedoG = 1.0f;
                        entry->AlbedoB = 1.0f;
                    }
                });
        }
        else
        {
            InspectorDrag::CommitComponentWithUndo<Components::Terrain>(
                &world, terrainEntity, notifications, undo, "Assign Terrain Layer Texture",
                [role, assetGuid](Components::Terrain& u) { TerrainLayers::SetAlbedo(u, role, assetGuid); });
            if (onDirty)
                onDirty();
        }
        NotifyTerrainChanged(notifications, world, terrainEntity);
        return true;
    }

    // Material drop
    SharedPtr<Asset> loaded = assets.GetAsset(assetGuid);
    if (!loaded)
        loaded = assets.LoadAssetAsync(assetGuid, AssetLoadPriority::High).get();
    auto* matAsset = dynamic_cast<MaterialAsset*>(loaded.get());
    if (!matAsset)
    {
        Logger::Log::Warning("TerrainMaterialDropModal: '{}' did not load as a MaterialAsset",
                             assetPath.string());
        return false;
    }
    const MaterialDocument doc = matAsset->GetDocument();
    const std::string matName = assetPath.stem().string();

    if (library)
    {
        const uint8_t slotId = terrain->LayerRoleSlot[role];
        const std::string label =
            std::string("Assign Terrain Layer Material (") + TerrainLayers::kNames[role] + ")";
        Editor::TerrainRoleMaterials::EditLibraryUndoable(
            library, undo, label, onDirty,
            [slotId, role, &matName, &doc, &assets](std::vector<TerrainMaterialEntry>& entries) {
                TerrainMaterialEntry* entry = FindTerrainMaterialBySlotIdMutable(entries, slotId);
                if (!entry)
                {
                    TerrainMaterialEntry created{};
                    created.SlotId = slotId;
                    created.Name = TerrainLayers::kNames[role];
                    entries.push_back(std::move(created));
                    entry = &entries.back();
                }
                ApplyMaterialDocToEntry(*entry, matName, doc, assets);
            });
    }
    else
    {
        const GUID albedoGuid = ResolveMaterialTextureGuid(assets, doc, "albedoMap", "baseColorMap");
        InspectorDrag::CommitComponentWithUndo<Components::Terrain>(
            &world, terrainEntity, notifications, undo, "Assign Terrain Layer Material",
            [role, albedoGuid](Components::Terrain& u) { TerrainLayers::SetAlbedo(u, role, albedoGuid); });
        if (onDirty)
            onDirty();
    }
    NotifyTerrainChanged(notifications, world, terrainEntity);
    return true;
}

std::vector<TerrainMaterialDropModal::LayerOption> TerrainMaterialDropModal::BuildLayerOptions(
    const ECS::World& world,
    ECS::EntityHandle terrainEntity)
{
    std::vector<LayerOption> options;
    const auto* terrain = world.GetComponent<Components::Terrain>(terrainEntity);
    if (!terrain)
        return options;

    TerrainMaterialLibraryAsset* library = Editor::TerrainRoleMaterials::ResolveLibrary(*terrain);
    options.reserve(Terrain::kTerrainLayerRoleCount);
    for (uint32_t role = 0u; role < Terrain::kTerrainLayerRoleCount; ++role)
    {
        LayerOption opt{};
        opt.Role = role;
        const std::string baseName = TerrainLayers::kNames[role];
        const std::string roleLabel = Editor::TerrainRoleMaterials::RoleLabel(*terrain, library, role);
        opt.Label = std::to_string(role + 1u) + ". " + baseName;
        if (!roleLabel.empty() && roleLabel != baseName)
            opt.Label += " (" + roleLabel + ")";

        if (library)
        {
            if (const TerrainMaterialEntry* entry = library->FindBySlotId(terrain->LayerRoleSlot[role]))
                opt.SwatchArgb = TerrainMaterialTintToSwatchArgb(*entry);
            else
                opt.SwatchArgb = TerrainLayers::FallbackTintSwatchArgb(role);
        }
        else
        {
            opt.SwatchArgb = TerrainLayers::FallbackTintSwatchArgb(role);
        }
        options.push_back(std::move(opt));
    }
    return options;
}

TerrainMaterialDropModal* TerrainMaterialDropModal::FindOrCreate(UIElement& root, const char* id)
{
    if (auto* existing = root.FindById(HashStringId(id)))
        return dynamic_cast<TerrainMaterialDropModal*>(existing);
    auto modal = std::make_unique<TerrainMaterialDropModal>();
    modal->SetId(id);
    const auto attached = UIElement::MakeWeakRef(modal.get());
    root.AddChild(std::move(modal));
    return attached.Get();
}

TerrainMaterialDropModal::TerrainMaterialDropModal()
{
    AddClass("modal-overlay");
    SetOverlayLayer(OverlayLayer::BlockingDialog);

    std::unique_ptr<UIElement> backdrop = Editor::ControlLayoutLoader::Load(kLayoutAssetPath, kRequiredIds);
    if (!backdrop)
        return;
    m_Backdrop = backdrop.get();
    m_Backdrop->SetFocusable(true);
    m_Title = dynamic_cast<Label*>(m_Backdrop->FindById("terrain-material-drop-title"_sid));
    m_Message = dynamic_cast<Label*>(m_Backdrop->FindById("terrain-material-drop-message"_sid));
    m_LayersContainer = m_Backdrop->FindById("terrain-material-drop-layers"_sid);
    m_CancelBtn = dynamic_cast<Button*>(m_Backdrop->FindById("terrain-material-drop-cancel"_sid));
    if (m_CancelBtn)
        m_CancelBtn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { Hide(); });

    m_Backdrop->RegisterEventHandler(kEventKeyDown, [this](UIEvent& e) {
        if (!m_Visible)
            return;
        if (e.Key == Input::kKeyCode_Escape)
        {
            e.Handled = true;
            Hide();
            return;
        }
        int digitIndex = -1;
        if (e.Key >= Input::kKeyCode_1 && e.Key <= Input::kKeyCode_4)
            digitIndex = e.Key - Input::kKeyCode_1;
        else if (e.Key >= Input::kKeyCode_NumPad1 && e.Key <= Input::kKeyCode_NumPad4)
            digitIndex = e.Key - Input::kKeyCode_NumPad1;
        if (digitIndex >= 0 && static_cast<size_t>(digitIndex) < m_RoleOrder.size())
        {
            e.Handled = true;
            ChooseRole(m_RoleOrder[static_cast<size_t>(digitIndex)]);
        }
    });

    AddChild(std::move(backdrop));
}

void TerrainMaterialDropModal::Show(const std::string& assetDisplayName,
                                    AssetType assetType,
                                    const std::vector<LayerOption>& layers,
                                    std::function<void(uint32_t role)> onSelect)
{
    if (!m_Backdrop || !m_LayersContainer)
        return;
    m_OnSelect = std::move(onSelect);
    m_RoleOrder.clear();
    m_LayersContainer->RemoveAllChildren();

    const char* kindWord = (assetType == AssetType::Material) ? "material" : "texture";
    if (m_Title)
        m_Title->SetText(std::string("Assign ") + (assetType == AssetType::Material ? "Material" : "Texture") +
                         " to Terrain Layer");
    if (m_Message)
        m_Message->SetText("Choose which terrain layer receives \"" + assetDisplayName + "\" (" + kindWord + "):");

    for (const LayerOption& layer : layers)
    {
        m_RoleOrder.push_back(layer.Role);
        auto btn = std::make_unique<Button>();
        btn->SetId("terrain-material-drop-role-" + std::to_string(layer.Role));
        btn->AddClass("secondary");
        btn->SetText(layer.Label);
        btn->Style()
            .Set(Style::FlexDir, FlexDirection::Row)
            .Set(Style::AlignItems, AlignItems::Center)
            .Set(Style::JustifyContent, JustifyContent::FlexStart)
            .Set(Style::PaddingLeft, StyleLength::Px(10.0f))
            .Set(Style::PaddingRight, StyleLength::Px(10.0f))
            .Set(Style::MarginBottom, StyleLength::Px(4.0f));

        auto swatch = std::make_unique<UIElement>();
        swatch->Style()
            .Set(Style::Width, StyleLength::Px(16.0f))
            .Set(Style::Height, StyleLength::Px(16.0f))
            .Set(Style::MarginRight, StyleLength::Px(8.0f))
            .Set(Style::BorderRadius, CornerRadiiTLTRBRBL(3.0f, 3.0f, 3.0f, 3.0f))
            .Set(Style::BackgroundColor, layer.SwatchArgb);
        btn->AddChild(std::move(swatch));

        const uint32_t role = layer.Role;
        btn->RegisterEventHandler(kEventButtonClick, [this, role](UIEvent&) { ChooseRole(role); });
        m_LayersContainer->AddChild(std::move(btn));
    }

    m_Visible = true;
    AddClass("visible");
    if (GetOwnerManager() && m_Backdrop)
    {
        UIElement* target = m_Backdrop;
        target->PostSafeAction([target]() {
            if (UIManager* manager = target->GetOwnerManager())
                manager->FocusElement(target);
        });
    }
}

void TerrainMaterialDropModal::Hide()
{
    m_Visible = false;
    m_OnSelect = nullptr;
    RemoveClass("visible");
}

void TerrainMaterialDropModal::ChooseRole(uint32_t role)
{
    auto callback = std::move(m_OnSelect);
    Hide();
    if (callback)
        callback(role);
}

} // namespace GameEngine
