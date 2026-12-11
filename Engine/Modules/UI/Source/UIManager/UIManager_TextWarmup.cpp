#include "UI/UIManager.h"
#include "UIManager/UIManager_Internal.h"

#include "Rendering/Text/FontAtlas.h"
#include "UI/UITextureRegistry.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace GameEngine
{
UIManager::TextWarmupStatus UIManager::PrepareTextSubtree(UIElement* root)
{
    if (!root || root->GetOwnerManager() != this) return TextWarmupStatus::Failed;
    if (!m_SdfTextureRegistry || m_FontResolvedDirty)
        return TextWarmupStatus::Pending;
    struct WarmupNode
    {
        UIElement* Element;
        std::pmr::vector<StylesheetHandle> Sheets;
        bool HiddenAncestor;
    };
    std::vector<UIElement*> ancestors;
    for (auto* parent = root->GetDfsParent(); parent; parent = parent->GetDfsParent())
        ancestors.push_back(parent);
    std::pmr::vector<StylesheetHandle> inheritedSheets(m_GlobalStylesheets.begin(), m_GlobalStylesheets.end());
    bool hiddenAncestor = false;
    for (auto it = ancestors.rbegin(); it != ancestors.rend(); ++it)
    {
        if ((*it)->IsDirty(UIElement::StyleDirty)) return TextWarmupStatus::Pending;
        MergeSheetsHandles(inheritedSheets, (*it)->GetStylesheets());
        hiddenAncestor |= (*it)->GetResolvedStyle().Layout.DisplayMode == DisplayMode::None;
    }
    std::vector<WarmupNode> pending{{root, std::move(inheritedSheets), hiddenAncestor}};
    bool waiting = false;
    while (!pending.empty())
    {
        auto node = std::move(pending.back());
        pending.pop_back();
        auto* element = node.Element;
        MergeSheetsHandles(node.Sheets, element->GetStylesheets());
        // A clean root does not imply that descendant classes or inherited
        // font styles have been resolved. Never certify an old descendant face.
        if (element->IsDirty(UIElement::StyleDirty) || element->Style().NeedsCascadeRerun())
        {
            if (!node.HiddenAncestor) return TextWarmupStatus::Pending;
            std::vector<const Stylesheet*> sheets;
            std::vector<const StylesheetRuleIndex*> indices;
            for (const auto& sheet : node.Sheets)
            {
                sheets.push_back(sheet.get());
                indices.push_back(GetOrBuildRuleIndex(sheet.get()));
            }
            auto* parent = element->GetDfsParent();
            const auto* parentStyle = parent ? &parent->GetResolvedStyle() : nullptr;
            // Hidden descendants may never have entered the layout cascade.
            element->m_RuleCacheValid = false;
            TransitionRegistration transition = TransitionRegistration::None;
            ResolveCascadeForElement(element, sheets, indices, parentStyle, nullptr, transition);
            ApplyTransitionRegistration(element, transition);
            FinalizeElementStyle(element);
            ResolveFontSize(element->GetMutableResolvedStyle().Visual,
                parentStyle ? parentStyle->Visual.FontSize : kInitialFontSizePx);
            element->MarkDirty(UIElement::LayoutDirty | UIElement::VisualDirty);
        }
        const bool hidden = node.HiddenAncestor ||
            element->GetResolvedStyle().Layout.DisplayMode == DisplayMode::None;
        if (!element->GetTextContent().empty())
        {
            const auto& style = element->GetResolvedStyle();
            auto* font = ResolveFontForStyle(style);
            if (!font) return TextWarmupStatus::Failed;
            // Resolution can request a preferred family and temporarily return
            // the default face. Do not certify that transient face as ready.
            if (!m_FontFamilyInFlight.empty()) waiting = true;
            // Shaping a run that already passed the page check adds no glyphs and yields the same
            // pages, so a memo hit repeats only the page check (HUD labels are re-warmed whenever
            // a game's warm-up signature changes; re-shaping them all is the cost).
            const float pixelSize = std::max(1.0f, style.Visual.FontSize * m_ContentScale);
            const float spacing = style.Visual.LetterSpacing * m_ContentScale;
            const void* fontId = font;
            const uint64_t revision = font->GetLayoutRevision();
            std::string key(sizeof(fontId) + sizeof(revision) + 2 * sizeof(float), '\0');
            char* cursor = key.data();
            std::memcpy(cursor, &fontId, sizeof(fontId));
            cursor += sizeof(fontId);
            std::memcpy(cursor, &revision, sizeof(revision));
            cursor += sizeof(revision);
            std::memcpy(cursor, &pixelSize, sizeof(float));
            cursor += sizeof(float);
            std::memcpy(cursor, &spacing, sizeof(float));
            key += element->GetTextContent();
            const auto known = m_TextWarmupMemo.find(key);
            TextWarmupMemoEntry fresh;
            if (known == m_TextWarmupMemo.end())
            {
                Rendering::Text::FontAtlas::ShapeResult shaped;
                font->ShapeText(element->GetTextContent(), pixelSize, shaped, 0xffffffff, spacing);
                for (const auto& glyph : shaped.glyphs)
                {
                    const TextWarmupMemoEntry::GlyphPage page{glyph.isColor,
                        glyph.isColor ? glyph.atlasPageIndex : uint32_t{glyph.pageIndex}};
                    if (std::find(fresh.Pages.begin(), fresh.Pages.end(), page) == fresh.Pages.end())
                        fresh.Pages.push_back(page);
                }
            }
            const auto& glyphPages = known != m_TextWarmupMemo.end() ? known->second.Pages : fresh.Pages;
            const auto& pages = m_SdfTextureRegistry->RegisterSlugTextures(*font);
            for (const auto& page : glyphPages)
            {
                if (page.Color)
                {
                    if (m_SdfTextureRegistry->RegisterColorAtlasPage(*font, page.Page) == 0)
                        return TextWarmupStatus::Failed;
                }
                else if (page.Page >= pages.size() || pages[page.Page].CurveTexIdx == 0 ||
                         pages[page.Page].BandTexIdx == 0)
                    return TextWarmupStatus::Failed;
            }
            if (known == m_TextWarmupMemo.end())
            {
                if (m_TextWarmupMemo.size() >= kTextWarmupMemoLimit)
                    m_TextWarmupMemo.clear();
                m_TextWarmupMemo.emplace(std::move(key), std::move(fresh));
            }
        }
        for (const auto& child : element->GetChildren())
            if (child->GetDfsParent() == element) pending.push_back({child.get(), node.Sheets, hidden});
        if (auto* mount = element->GetMountTarget(); mount && mount->GetDfsParent() == element)
            pending.push_back({mount, node.Sheets, hidden});
    }
    return waiting ? TextWarmupStatus::Pending : TextWarmupStatus::Ready;
}
} // namespace GameEngine
