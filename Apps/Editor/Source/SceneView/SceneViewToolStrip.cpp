#include "SceneView/SceneViewToolStrip.h"

#include "SceneView/SceneViewToolStripRegistry.h"
#include "Types/StringUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Interaction/ContextMenuManipulator.h"
#include "UI/Layout/ElementOverrideHelpers.h"
#include "UI/UIEvents.h"

#include <algorithm>
#include <cctype>
#include <memory>

namespace GameEngine::Editor
{

namespace
{
constexpr std::size_t kLargestShownCount = 99;
constexpr StringId kHiddenClassId = HashStringId("hidden");

std::string_view IdPrefix(ToolStripPlacement placement)
{
    if (placement == ToolStripPlacement::Pinned)
        return "PinnedToolStrip.";
    return placement == ToolStripPlacement::Floating ? "ToolStrip." : "InlineToolStrip.";
}

// The entry's menu, rebuilt from the entry registered under `entryId` on every show.
std::shared_ptr<ContextMenuManipulator> MakeEntryMenu(const SceneViewToolStripRegistry& registry,
                                                      const std::string& entryId,
                                                      const RegisteredToolStripActions& actions)
{
    auto menu = ContextMenuManipulator::Create(
        [&registry, entryId, colorPicker = actions.ColorPicker]() -> std::vector<ContextMenuManipulator::Item> {
            const SceneViewToolStripEntry* current = registry.Find(entryId);
            if (!current || !current->ContextMenuItems)
                return {};
            return current->ContextMenuItems(colorPicker ? colorPicker() : OpenColorPickerWindowFn{});
        });
    if (actions.MenuAnchor)
        menu->SetAnchor(actions.MenuAnchor);
    return menu;
}

// Shows or hides one of an entry's buttons; true when that changed it.
bool ShowEntryButton(Button* button, bool shown)
{
    if (!button)
        return false;
    if (!shown)
        button->RemoveClass("icon-active");
    return UI::Layout::SetElementHidden(*button, !shown);
}

std::string HumanizeToolId(std::string_view id)
{
    std::string result;
    result.reserve(id.size() + 4);
    bool capitalizeNext = true;
    for (std::size_t i = 0; i < id.size(); ++i)
    {
        const char c = id[i];
        if (c == '_' || c == '-')
        {
            if (!result.empty() && result.back() != ' ')
                result.push_back(' ');
            capitalizeNext = true;
            continue;
        }
        if (i > 0 && std::isupper(static_cast<unsigned char>(c)) &&
            std::islower(static_cast<unsigned char>(id[i - 1])) &&
            !result.empty() && result.back() != ' ')
        {
            result.push_back(' ');
            result.push_back(c);
            capitalizeNext = false;
            continue;
        }
        result.push_back(capitalizeNext
                             ? static_cast<char>(std::toupper(static_cast<unsigned char>(c)))
                             : c);
        capitalizeNext = false;
    }
    return result;
}

} // namespace

std::string SceneViewToolDisplayName(const SceneViewToolStripEntry& entry)
{
    if (!entry.DisplayName.empty())
        return entry.DisplayName;

    if (!entry.Tooltip.empty())
    {
        std::string_view prefix = entry.Tooltip;
        std::size_t cut = std::string_view::npos;
        for (const char delim : {':', '(', '.'})
        {
            const std::size_t pos = prefix.find(delim);
            if (pos != std::string_view::npos)
                cut = std::min(cut, pos);
        }
        const std::size_t emDashPos = prefix.find("\xE2\x80\x94");
        if (emDashPos != std::string_view::npos)
            cut = std::min(cut, emDashPos);
        if (cut != std::string_view::npos)
            prefix = prefix.substr(0, cut);
        prefix = TrimWhitespaceView(prefix);
        if (!prefix.empty() && prefix.size() <= 36 && !StartsWithIgnoreCase(prefix, "Toggle "))
            return std::string(prefix);
    }

    return HumanizeToolId(entry.Id);
}

std::string RegisteredToolButtonId(ToolStripPlacement placement, std::string_view entryId)
{
    return std::string(IdPrefix(placement)) + std::string(entryId);
}

std::string RegisteredToolBadgeButtonId(ToolStripPlacement placement, std::string_view entryId)
{
    return std::string(IdPrefix(placement)) + std::string(entryId) + ".Badge";
}

std::string RegisteredToolBadgeCountId(ToolStripPlacement placement, std::string_view entryId)
{
    return std::string(IdPrefix(placement)) + std::string(entryId) + ".BadgeCount";
}

void RegisteredToolStrip::Populate(UIElement& strip, ToolStripPlacement placement,
                                   const SceneViewToolStripRegistry& registry,
                                   const RegisteredToolStripActions& actions)
{
    if (m_Strip.Get() != &strip || m_Registry != &registry)
    {
        m_Entries.clear();
        m_ToolInsertionIndex = placement == ToolStripPlacement::Pinned ? 0 : strip.GetChildren().size();
    }
    m_Strip = UIElement::MakeWeakRef(&strip);
    m_Registry = &registry;

    const bool floating = placement == ToolStripPlacement::Floating;
    const std::vector<SceneViewToolStripEntry>& entries = registry.Entries();
    for (std::size_t index = m_Entries.size(); index < entries.size(); ++index)
    {
        const SceneViewToolStripEntry& entry = entries[index];
        Entry& kept = m_Entries.emplace_back();
        kept.RegistryIndex = index;
        kept.UserHidden = m_UserHiddenIds.Contains(entry.Id);
        if (entry.PinToToolbar != (placement == ToolStripPlacement::Pinned))
            continue;

        // An entry with a badge button is a group of its own, its tool beside the panel the
        // badge opens: a divider sets the pair apart from the tools before it.
        if (entry.OnBadgeButton)
        {
            auto divider = std::make_unique<UIElement>();
            divider->AddClass("scene-tool-divider");
            kept.DividerRef = UIElement::MakeWeakRef(divider.get());
            strip.AddChild(std::move(divider));
        }

        auto button = std::make_unique<Button>();
        button->SetId(RegisteredToolButtonId(placement, entry.Id));
        if (placement == ToolStripPlacement::Pinned)
        {
            button->AddClass("small");
            button->AddClass("secondary");
            button->AddClass("icon-button");
        }
        else
        {
            button->AddClass("scene-tool-btn");
        }
        if (!entry.ButtonClass.empty())
            button->AddClass(entry.ButtonClass);
        if (actions.SetIcon && !entry.Icon.empty())
            actions.SetIcon(*button, entry.Icon);
        button->SetTooltip(entry.Tooltip);
        if (floating)
            button->SetTooltipPlacement(UIElement::TooltipPlacement::Right);
        button->RegisterEventHandler(kEventButtonClick, [toggle = actions.ToggleTool, id = entry.Id](UIEvent&) {
            if (toggle)
                toggle(id);
        });
        if (entry.ContextMenuItems)
            button->AddManipulator(MakeEntryMenu(registry, entry.Id, actions));
        kept.ButtonRef = UIElement::MakeWeakRef(button.get());
        if (entry.OnBadgeButton)
            strip.AddChild(std::move(button));
        else
            strip.InsertChild(m_ToolInsertionIndex++, std::move(button));

        if (!entry.OnBadgeButton)
        {
            if (kept.UserHidden)
                ApplyEntryVisibility(kept);
            continue;
        }
        // The count is the button's sibling in a host, not its child, so it does not take
        // the resting button's dimmed opacity.
        auto host = std::make_unique<UIElement>();
        host->AddClass("scene-tool-badge-host");
        kept.BadgeHostRef = UIElement::MakeWeakRef(host.get());
        auto badgeButton = std::make_unique<Button>();
        Button* badgeButtonPtr = badgeButton.get();
        badgeButton->SetId(RegisteredToolBadgeButtonId(placement, entry.Id));
        badgeButton->AddClass("scene-tool-btn");
        if (actions.SetIcon)
            actions.SetIcon(*badgeButton, entry.BadgeButtonIcon);
        badgeButton->SetTooltip(entry.BadgeButtonTooltip);
        if (floating)
            badgeButton->SetTooltipPlacement(UIElement::TooltipPlacement::Right);
        badgeButton->RegisterEventHandler(kEventButtonClick, [&registry, id = entry.Id, badgeButtonPtr](UIEvent&) {
            if (const SceneViewToolStripEntry* current = registry.Find(id); current && current->OnBadgeButton)
                current->OnBadgeButton(*badgeButtonPtr);
        });
        auto count = std::make_unique<Label>();
        count->SetId(RegisteredToolBadgeCountId(placement, entry.Id));
        count->AddClass("scene-tool-badge");
        count->AddClass("hidden");
        kept.CountRef = UIElement::MakeWeakRef(count.get());
        kept.BadgeButtonRef = UIElement::MakeWeakRef(badgeButtonPtr);
        host->AddChild(std::move(badgeButton));
        host->AddChild(std::move(count));
        strip.AddChild(std::move(host));
        if (kept.UserHidden)
            ApplyEntryVisibility(kept);
    }
}

void RegisteredToolStrip::SetActiveEntry(std::string_view activeEntryId)
{
    m_ActiveEntryId = activeEntryId;
    if (!m_Registry)
        return;
    const std::vector<SceneViewToolStripEntry>& entries = m_Registry->Entries();
    for (const Entry& kept : m_Entries)
    {
        Button* button = kept.ButtonRef.Get();
        if (!button || kept.RegistryIndex >= entries.size())
            continue;
        if (kept.Available && !kept.UserHidden && entries[kept.RegistryIndex].Id == activeEntryId)
            button->AddClass("icon-active");
        else
            button->RemoveClass("icon-active");
    }
}

void RegisteredToolStrip::Refresh(ECS::World* world)
{
    UIElement* strip = m_Strip.Get();
    if (!strip || !m_Registry || strip->HasClass(kHiddenClassId))
        return;
    const std::vector<SceneViewToolStripEntry>& entries = m_Registry->Entries();
    bool shownChanged = false;
    for (Entry& kept : m_Entries)
    {
        if (!kept.ButtonRef.Get() || kept.RegistryIndex >= entries.size())
            continue;
        const SceneViewToolStripEntry& entry = entries[kept.RegistryIndex];
        if (entry.IsAvailable)
            shownChanged |= ShowAvailability(kept, entry.IsAvailable(world));
        if (entry.BadgeCount)
            ShowCount(kept, entry.BadgeCount());
    }
    // The strips are content-sized: a shown or hidden button changes their extent in
    // either orientation.
    if (shownChanged)
        strip->RequestRelayout();
}

void RegisteredToolStrip::SetEntryUserHidden(std::string_view entryId, bool hidden)
{
    const std::string key(entryId);
    if (hidden)
        m_UserHiddenIds.Insert(key);
    else
        m_UserHiddenIds.Erase(key);

    if (!m_Registry)
        return;

    const std::vector<SceneViewToolStripEntry>& entries = m_Registry->Entries();
    bool changed = false;
    for (Entry& kept : m_Entries)
    {
        if (kept.RegistryIndex >= entries.size() || entries[kept.RegistryIndex].Id != entryId)
            continue;
        if (kept.UserHidden == hidden)
            continue;
        kept.UserHidden = hidden;
        changed |= ApplyEntryVisibility(kept);
    }

    if (changed)
    {
        if (UIElement* strip = m_Strip.Get())
        {
            strip->RequestRelayout();
            strip->MarkDirty(UIElement::LayoutDirty | UIElement::VisualDirty);
        }
    }
}

bool RegisteredToolStrip::IsEntryUserHidden(std::string_view entryId) const
{
    return m_UserHiddenIds.Contains(std::string(entryId));
}

void RegisteredToolStrip::ClearAllUserHidden()
{
    m_UserHiddenIds.Clear();
    bool changed = false;
    for (Entry& kept : m_Entries)
    {
        if (!kept.UserHidden)
            continue;
        kept.UserHidden = false;
        changed |= ApplyEntryVisibility(kept);
    }

    if (changed)
    {
        if (UIElement* strip = m_Strip.Get())
        {
            strip->RequestRelayout();
            strip->MarkDirty(UIElement::LayoutDirty | UIElement::VisualDirty);
        }
    }
}

bool RegisteredToolStrip::ApplyEntryVisibility(Entry& entry)
{
    const bool shown = entry.Available && !entry.UserHidden;
    bool changed = ShowEntryButton(entry.ButtonRef.Get(), shown);
    if (Button* button = entry.ButtonRef.Get(); shown && button && m_Registry &&
                                                 entry.RegistryIndex < m_Registry->Entries().size() &&
                                                 m_Registry->Entries()[entry.RegistryIndex].Id == m_ActiveEntryId)
        button->AddClass("icon-active");
    changed |= ShowEntryButton(entry.BadgeButtonRef.Get(), shown);
    if (UIElement* badgeHost = entry.BadgeHostRef.Get())
        changed |= UI::Layout::SetElementHidden(*badgeHost, !shown);
    if (UIElement* divider = entry.DividerRef.Get())
        changed |= UI::Layout::SetElementHidden(*divider, !shown);
    return changed;
}

bool RegisteredToolStrip::ShowAvailability(Entry& entry, bool available)
{
    if (available == entry.Available)
        return false;
    entry.Available = available;
    return ApplyEntryVisibility(entry);
}

void RegisteredToolStrip::ShowCount(Entry& entry, std::size_t count)
{
    if (entry.CountShown && count == entry.ShownCount)
        return;
    Label* label = entry.CountRef.Get();
    if (!label)
        return;
    entry.ShownCount = count;
    entry.CountShown = true;
    if (count == 0)
    {
        label->AddClass("hidden");
        return;
    }
    label->RemoveClass("hidden");
    label->SetText(count > kLargestShownCount ? std::string("99+") : std::to_string(count));
}

} // namespace GameEngine::Editor
