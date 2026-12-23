#include "UI/SharedAssetHighlight.h"

#include "AssetCore/GUID.h"
#include "UI/AssetField.h"
#include "UI/UIElement.h"

#include <unordered_map>
#include <vector>

namespace GameEngine::Editor
{
namespace
{

void CollectAssetFields(UIElement* node, std::vector<AssetField*>& out)
{
    if (!node)
        return;
    if (auto* field = dynamic_cast<AssetField*>(node))
        out.push_back(field);
    for (const auto& child : node->GetChildren())
        CollectAssetFields(child.get(), out);
}

} // namespace

UIElement* FindSharedAssetHighlightScope(UIElement* field)
{
    if (!field)
        return nullptr;
    UIElement* highest = field;
    for (UIElement* cur = field->GetParent(); cur != nullptr; cur = cur->GetParent())
    {
        highest = cur;
        if (cur->HasClass(kSharedAssetHighlightScopeClass))
            return cur;
    }
    return highest;
}

uint32_t RefreshSharedAssetHighlights(UIElement* root)
{
    if (!root)
        return 0;

    std::vector<AssetField*> fields;
    CollectAssetFields(root, fields);
    if (fields.empty())
        return 0;

    std::unordered_map<GUID, uint32_t> counts;
    counts.reserve(fields.size());
    for (AssetField* field : fields)
    {
        const GUID& guid = field->GetValue();
        if (!guid.IsNull())
            ++counts[guid];
    }

    uint32_t highlighted = 0;
    for (AssetField* field : fields)
    {
        const GUID& guid = field->GetValue();
        uint32_t count = 0;
        if (!guid.IsNull())
        {
            if (auto it = counts.find(guid); it != counts.end())
                count = it->second;
        }
        const bool shared = count >= 2u;
        field->SetSharedAssetHighlight(shared, shared ? count : 0u);
        if (!shared)
            field->SetSharedPeerHovered(false);
        else
            ++highlighted;
    }

    return highlighted;
}

uint32_t SetSharedAssetPeerHover(UIElement* root, const AssetField* hoveredField, bool hovered)
{
    if (!root)
        return 0;

    std::vector<AssetField*> fields;
    CollectAssetFields(root, fields);

    const bool active =
        hovered && hoveredField != nullptr && hoveredField->IsSharedAssetHighlighted() &&
        !hoveredField->GetValue().IsNull();
    const GUID targetGuid = active ? hoveredField->GetValue() : GUID::Null();

    uint32_t peerCount = 0;
    for (AssetField* field : fields)
    {
        const bool isPeer = active && field != hoveredField && field->GetValue() == targetGuid;
        field->SetSharedPeerHovered(isPeer);
        if (isPeer)
            ++peerCount;
    }
    return peerCount;
}

} // namespace GameEngine::Editor
