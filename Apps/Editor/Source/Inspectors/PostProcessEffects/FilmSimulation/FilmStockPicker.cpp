#include "Inspectors/PostProcessEffects/FilmSimulation/FilmStockPicker.h"

#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Components/Rendering/PostProcessEffects/CubeLutEffect.h"
#include "Components/Rendering/PostProcessEffects/FilmSimulationEffect.h"
#include "Core/Engine.h"
#include "Editor/Entities/EditorECSHelpers.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Mathematics/Interpolation.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <string_view>

namespace GameEngine
{
namespace
{
using Film = Components::FilmSimulationEffect;

struct FilmPrint
{
    GUID Guid;
    String Stock;
    String Process;
    int Priority = 0;
};

struct StockFolder
{
    std::filesystem::path Folder;
    int Priority = 0;
};

bool PrintComesFirst(const FilmPrint& left, const FilmPrint& right)
{
    if (left.Stock != right.Stock)
        return left.Stock < right.Stock;
    if (left.Process == right.Process)
        return false;
    if (left.Process == "Lab Scan" || right.Process == "Lab Scan")
        return left.Process == "Lab Scan";
    return left.Process < right.Process;
}

// Collect one display-referred LUT per stock and process from every registered source
// (project Assets and enabled packages such as film-stocks). Higher-priority sources win
// on duplicate (stock, process) pairs so project LUTs override package LUTs.
// Split only the first spaced plus sign so process names can include a push value.
Vector<FilmPrint> ProjectPrints(const AssetRegistry& registry)
{
    constexpr std::string_view kSeparator = " + ";
    Vector<StockFolder> folders;
    for (const AssetSourceDesc& source : registry.GetRegisteredSources())
    {
        if (!source.Root.empty())
            folders.push_back({FoldPathCaseForCompare(source.Root / "Film Stocks"), source.Priority});
    }
    if (folders.empty())
        folders.push_back({FoldPathCaseForCompare(registry.GetAssetRoot() / "Film Stocks"), 100});

    Vector<FilmPrint> prints;
    for (const GUID& guid : registry.GetAssetsByType(AssetType::CubeLut))
    {
        AssetMetadata asset{};
        if (!registry.TryGetAssetMetadata(guid, asset))
            continue;
        const auto parent = FoldPathCaseForCompare(asset.Path.parent_path());
        const auto folderIt = std::ranges::find(folders, parent, &StockFolder::Folder);
        if (folderIt == folders.end())
            continue;
        const auto split = asset.Name.find(kSeparator);
        if (split == String::npos)
            continue;
        const auto stock = TrimWhitespace(asset.Name.substr(0, split));
        const auto process = TrimWhitespace(asset.Name.substr(split + kSeparator.size()));
        if (stock.empty() || process.empty() || stock == "Original")
            continue;

        const auto existing = std::ranges::find_if(prints, [&](const FilmPrint& p) {
            return p.Stock == stock && p.Process == process;
        });
        if (existing == prints.end())
            prints.push_back({guid, stock, process, folderIt->Priority});
        else if (folderIt->Priority > existing->Priority)
            *existing = {guid, stock, process, folderIt->Priority};
    }
    std::ranges::sort(prints, PrintComesFirst);
    return prints;
}

void BindSelection(const InspectorContext& context, Dropdown& dropdown, const char* command)
{
    dropdown.SetOnValueChanged([world = context.World, entity = context.Entity,
                                notify = context.ChangeNotifications, undo = context.Undo, command](const String& value)
    {
        const GUID guid = value.empty() ? GUID::Null() : GUID(value);
        InspectorDrag::CommitComponentWithUndo<Film>(world, entity, notify, undo, command,
            [guid](Film& film) { film.FilmStock.Set(guid); });
        InspectorDrag::RequestInspectorRebuild<Film>(world, entity, notify);
    });
}
} // namespace

FilmStockPicker::FilmStockPicker(const Film& film)
    : m_StockMix(film.StockIntensity)
{
    const auto* assets = EngineCore::GetInstance().TryGetAssetManager();
    const auto* registry = assets ? &assets->GetRegistry() : nullptr;
    const auto prints = registry ? ProjectPrints(*registry) : Vector<FilmPrint>{};
    const GUID guid = film.FilmStock.ToGuid();
    const auto current = std::ranges::find(prints, registry ? registry->ResolveRecordGuid(guid) : guid, &FilmPrint::Guid);
    m_Stocks.push_back({.value = "", .label = "Original"});
    for (const FilmPrint& print : prints)
    {
        // Use the same process on a different stock if it exists. Otherwise use the first print.
        if (m_Stocks.back().label != print.Stock)
            m_Stocks.push_back({.value = print.Guid.ToString(), .label = print.Stock});
        if (current == prints.end())
            continue;
        if (print.Process == current->Process)
            m_Stocks.back().value = print.Guid.ToString();
        if (print.Stock == current->Stock)
        {
            m_SelectedStock = static_cast<int>(m_Stocks.size()) - 1;
            if (print.Guid == current->Guid)
                m_SelectedProcess = static_cast<int>(m_Processes.size());
            m_Processes.push_back({.value = print.Guid.ToString(), .label = print.Process});
        }
    }

    if (!guid.IsNull() && current == prints.end())
    {
        m_SelectedStock = static_cast<int>(m_Stocks.size());
        AssetMetadata asset{};
        const bool available = registry && registry->TryGetAssetMetadata(guid, asset) && asset.Type == AssetType::CubeLut;
        m_Stocks.push_back({.value = guid.ToString(), .label = available ? asset.Name : "Missing stock"});
    }
}

void FilmStockPicker::AddRows(const InspectorContext& context) const
{
    auto* stock = InspectorUI::AddDropdownRow(context.Parent, "Film Stock", m_Stocks, m_SelectedStock,
        "Original keeps the current look. Enable the Film Stocks package or add LUTs to Assets/Film Stocks as Stock + Process.cube.");
    stock->SetEnabled(m_Stocks.size() > 1);
    BindSelection(context, *stock, "Change Film Stock");
    if (m_SelectedStock == 0)
        return;

    if (!m_Processes.empty())
    {
        auto* process = InspectorUI::AddDropdownRow(context.Parent, "Process", m_Processes, m_SelectedProcess,
            "Choose a scan or print for this film stock.");
        BindSelection(context, *process, "Change Film Process");
    }

    InspectorDrag::AddComponentFloatRowWithDrag<Film>(
        context.Parent, "Stock Mix", m_StockMix,
        context.World, context.Entity, context.ChangeNotifications, context.Undo, "Change Stock Mix",
        [](Film& target, float value) { target.StockIntensity = Math::Clamp01(value); },
        1.0f, "Set the amount of the film grade. Zero restores the original look.", {}, 0.0f, 1.0f);

    const auto* lut = context.World->GetComponent<Components::CubeLutEffect>(context.Entity);
    if (lut && lut->Enabled && !lut->LutAssetGuid.IsNull())
        InspectorUI::AddNotice(context.Parent,
            "This volume uses its separate LUT when you choose Original or set Stock Mix to zero.",
            EditorUI::InspectorNotice::Kind::Information);
}
} // namespace GameEngine
