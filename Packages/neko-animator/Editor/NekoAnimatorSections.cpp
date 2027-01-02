#include "NekoAnimatorSections.h"

#include "Assets/AssetManager.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "NekoAnimator.h"
#include "NekoAnimatorDemoRig.h"
#include "NekoAnimatorRuntimeBridge.h"
#include "NekoLimbIK.h"
#include "Types/FormatNumber.h"
#include "Types/StringUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/SearchFieldWithFilter.h"
#include "UI/Controls/TextField.h"
#include "UI/Controls/Toggle.h"
#include "UI/UIManager.h"
#include "UI/UIManagerRef.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::NekoAnimator
{
namespace
{

using Comp = Components::NekoAnimator;
using Animation::HumanBone;
using Mathematics::Vector3;

bool& SectionExpandedFlag(std::string_view key, bool expandedByDefault)
{
    static std::map<std::string, bool, std::less<>> s_Flags;
    if (auto it = s_Flags.find(key); it != s_Flags.end())
        return it->second;
    return s_Flags.emplace(std::string(key), expandedByDefault).first->second;
}

Foldout* AddNekoSection(UIElement* parent,
                        std::string_view prefix,
                        std::string_view key,
                        std::string_view title,
                        bool expandedByDefault)
{
    if (!parent)
        return nullptr;
    const std::string fullKey = std::string(prefix) + "/" + std::string(key);
    bool& expanded = SectionExpandedFlag(fullKey, expandedByDefault);
    auto section = std::make_unique<Foldout>();
    Foldout* raw = section.get();
    raw->SetTitle(std::string(title));
    raw->AddClass("rp-foldout");
    raw->AddClass("inspector-component-section");
    if (key == "character") raw->SetIconClass("neko-sec-icon-character");
    else if (key == "hands_and_feet") raw->SetIconClass("neko-sec-icon-hands");
    else if (key == "bones") raw->SetIconClass("neko-sec-icon-bones");
    else if (key == "selected_joint") raw->SetIconClass("neko-sec-icon-joint");
    else if (key == "hand_shapes") raw->SetIconClass("neko-sec-icon-hands");
    else if (key == "springs_helpers") raw->SetIconClass("neko-sec-icon-springs");
    else if (key == "action_tools") raw->SetIconClass("neko-sec-icon-action");
    else if (key == "weights_reference") raw->SetIconClass("neko-sec-icon-weights");
    else if (key == "clip_timeline") raw->SetIconClass("neko-sec-icon-clip");
    if (UIElement* titleEl = InspectorDrag::FindChildByClass(raw->GetHeader(), "foldout-title"))
        titleEl->AddClass("inspector-component-section-title");
    raw->SetExpanded(expanded);
    raw->SetOnExpandedChanged([&expanded](Foldout&, bool nowExpanded) { expanded = nowExpanded; });
    parent->AddChild(std::move(section));
    return raw;
}

void AddNekoActionButtons(UIElement* parent,
                          const char* rowClass,
                          std::vector<InspectorUI::ActionButtonSpec> buttons)
{
    UIElement* cell = InspectorUI::AddActionRowButtons(parent, rowClass, std::move(buttons));
    if (!cell)
        return;
    cell->AddClass("neko-button-wrap");
    for (const auto& ch : cell->GetChildren())
        ch->AddClass("neko-action-btn");
}

int ParseIntSafe(const std::string& value, int fallback = 0)
{
    try
    {
        return std::stoi(value);
    }
    catch (...)
    {
        return fallback;
    }
}

std::filesystem::path GetExportsDirectory()
{
    auto& am = EngineCore::GetInstance().GetAssetManager();
    return am.GetAssetRoot() / "Exports" / "NekoAnimator";
}

struct BoneRowWidgets
{
    UIElement* Row = nullptr;
    Button* SelectBtn = nullptr;
    Label* BadgeIk = nullptr;
    Label* BadgePin = nullptr;
    Label* BadgeSpr = nullptr;
    Label* BadgeHlp = nullptr;
};

struct SectionState
{
    NekoSectionHost Host;
    std::shared_ptr<bool> Alive = std::make_shared<bool>(true);

    // Hands & feet readouts and custom IK status.
    std::array<Label*, 4> LimbMissedReadouts{};
    Label* CustomIkReadout = nullptr;

    // Bones section widgets.
    std::array<BoneRowWidgets, kNekoCanonicalBoneCount> BoneRows{};
    std::string BoneSearchQuery;

    // Selected Joint & Limits widgets synced when bone selection changes.
    Label* SelectedBoneReadout = nullptr;
    InspectorDrag::SliderWithFloatValueRow JointEulerX{};
    InspectorDrag::SliderWithFloatValueRow JointEulerY{};
    InspectorDrag::SliderWithFloatValueRow JointEulerZ{};
    InspectorDrag::SliderWithFloatValueRow HipsOffsetX{};
    InspectorDrag::SliderWithFloatValueRow HipsOffsetY{};
    InspectorDrag::SliderWithFloatValueRow HipsOffsetZ{};
    Toggle* BoneLimitToggle = nullptr;
    InspectorDrag::SliderWithFloatValueRow LimitMinX{};
    InspectorDrag::SliderWithFloatValueRow LimitMaxX{};
    InspectorDrag::SliderWithFloatValueRow LimitMinY{};
    InspectorDrag::SliderWithFloatValueRow LimitMaxY{};
    InspectorDrag::SliderWithFloatValueRow LimitMinZ{};
    InspectorDrag::SliderWithFloatValueRow LimitMaxZ{};

    // Springs & Helper Bones widgets for selected bone.
    Label* SpringBoneReadout = nullptr;
    Toggle* SpringEnabledToggle = nullptr;
    InspectorDrag::SliderWithFloatValueRow SpringStiffness{};
    InspectorDrag::SliderWithFloatValueRow SpringDamping{};
    InspectorDrag::SliderWithFloatValueRow SpringGravity{};
    InspectorDrag::SliderWithFloatValueRow SpringDrag{};
    Toggle* HelperEnabledToggle = nullptr;
    InspectorDrag::SliderWithFloatValueRow HelperTwistRatio{};
    InspectorDrag::SliderWithFloatValueRow HelperSwingRatio{};
    Label* HelperSummaryReadout = nullptr;

    // Action Tools readout.
    Label* ActionResultReadout = nullptr;

    // Reference picture text field.
    TextField* ReferencePathField = nullptr;

    // Clip & Timeline live readouts.
    Label* FrameReadout = nullptr;
    Label* DurationReadout = nullptr;
    Label* KeyframesReadout = nullptr;
    Label* PinTrackReadout = nullptr;
    Label* MappedBonesReadout = nullptr;
    Label* ClipboardReadout = nullptr;
    InspectorDrag::SliderWithFloatValueRow ScrubSlider{};
};

void SetSliderSilent(const InspectorDrag::SliderWithFloatValueRow& row, float val)
{
    if (row.Slider)
        row.Slider->SetValueWithoutNotify(val);
    if (row.ValueField)
        row.ValueField->SetValueWithoutNotify(val);
}

void FilterBoneRows(SectionState& st, const std::string& rawQuery)
{
    st.BoneSearchQuery = rawQuery;
    const std::string_view needle = TrimWhitespaceView(st.BoneSearchQuery);
    const auto& table = GetNekoBoneTable();
    for (std::size_t i = 0; i < table.size(); ++i)
    {
        UIElement* row = st.BoneRows[i].Row;
        if (!row)
            continue;
        const bool visible =
            needle.empty() ||
            ContainsIgnoreCase(table[i].Label, needle) ||
            ContainsIgnoreCase(table[i].Group, needle);
        if (visible)
            row->RemoveClass("neko-hidden");
        else
            row->AddClass("neko-hidden");
    }
}

void SyncSelectedBoneWidgets(SectionState& st)
{
    const Comp comp = st.Host.ReadComponent();
    const int selIdx = std::clamp(
        static_cast<int>(comp.SelectedBoneIndex), 0, static_cast<int>(kNekoCanonicalBoneCount) - 1);
    const auto& table = GetNekoBoneTable();
    const HumanBone selBone = table[static_cast<std::size_t>(selIdx)].Bone;

    if (st.SelectedBoneReadout)
        st.SelectedBoneReadout->SetText(table[static_cast<std::size_t>(selIdx)].Label);
    if (st.SpringBoneReadout)
        st.SpringBoneReadout->SetText(table[static_cast<std::size_t>(selIdx)].Label);

    for (std::size_t i = 0; i < st.BoneRows.size(); ++i)
    {
        if (!st.BoneRows[i].Row)
            continue;
        if (static_cast<int>(i) == selIdx)
            st.BoneRows[i].Row->AddClass("neko-bone-row-selected");
        else
            st.BoneRows[i].Row->RemoveClass("neko-bone-row-selected");
    }

    ECS::World* world = st.Host.ResolveWorld ? st.Host.ResolveWorld() : nullptr;
    const ECS::EntityHandle entity = (world && st.Host.ResolveEntity) ? st.Host.ResolveEntity(world) : ECS::EntityHandle{};
    const auto* api = ResolveNekoRuntimeApi(world, entity);

    Vector3 eulerDeg{0.0f, 0.0f, 0.0f};
    Vector3 hipsOff{0.0f, 0.0f, 0.0f};
    NekoJointLimit limit = GetDefaultJointLimit(selBone);
    NekoSpringConfig spring{};
    NekoHelperBoneConfig helper = BuildDefaultHelperConfigs(false)[static_cast<std::size_t>(selIdx)];

    if (api && world && entity.IsValid())
    {
        const std::uint64_t wid = world->GetWorldId();
        if (api->GetBoneLocalEulerDegrees)
            api->GetBoneLocalEulerDegrees(wid, entity, selBone, &eulerDeg);
        NekoEntityReadoutPod pod{};
        if (api->GetReadoutPod && api->GetReadoutPod(wid, entity, &pod))
        {
            hipsOff = pod.HipsOffsetMeters;
            if (st.ReferencePathField && pod.ReferencePicturePath[0] != '\0')
                st.ReferencePathField->SetValueWithoutNotify(pod.ReferencePicturePath);
        }
        if (api->GetJointLimit)
            api->GetJointLimit(wid, entity, selBone, &limit);
        if (api->GetBoneSpring)
            api->GetBoneSpring(wid, entity, selBone, &spring);
        if (api->GetBoneHelper)
            api->GetBoneHelper(wid, entity, selBone, &helper);
    }

    SetSliderSilent(st.JointEulerX, eulerDeg.x);
    SetSliderSilent(st.JointEulerY, eulerDeg.y);
    SetSliderSilent(st.JointEulerZ, eulerDeg.z);
    SetSliderSilent(st.HipsOffsetX, hipsOff.x);
    SetSliderSilent(st.HipsOffsetY, hipsOff.y);
    SetSliderSilent(st.HipsOffsetZ, hipsOff.z);

    if (st.BoneLimitToggle)
        st.BoneLimitToggle->SetValueWithoutNotify(limit.Enabled);
    SetSliderSilent(st.LimitMinX, limit.MinDeg.x);
    SetSliderSilent(st.LimitMaxX, limit.MaxDeg.x);
    SetSliderSilent(st.LimitMinY, limit.MinDeg.y);
    SetSliderSilent(st.LimitMaxY, limit.MaxDeg.y);
    SetSliderSilent(st.LimitMinZ, limit.MinDeg.z);
    SetSliderSilent(st.LimitMaxZ, limit.MaxDeg.z);

    if (st.SpringEnabledToggle)
        st.SpringEnabledToggle->SetValueWithoutNotify(spring.Enabled);
    SetSliderSilent(st.SpringStiffness, spring.Stiffness);
    SetSliderSilent(st.SpringDamping, spring.Damping);
    SetSliderSilent(st.SpringGravity, spring.Gravity);
    SetSliderSilent(st.SpringDrag, spring.Drag);

    if (st.HelperEnabledToggle)
        st.HelperEnabledToggle->SetValueWithoutNotify(helper.Enabled);
    SetSliderSilent(st.HelperTwistRatio, helper.TwistRatio);
    SetSliderSilent(st.HelperSwingRatio, helper.SwingRatio);
}

void RefreshLiveReadouts(SectionState& st)
{
    const Comp comp = st.Host.ReadComponent();
    ECS::World* world = st.Host.ResolveWorld ? st.Host.ResolveWorld() : nullptr;
    const ECS::EntityHandle entity = (world && st.Host.ResolveEntity) ? st.Host.ResolveEntity(world) : ECS::EntityHandle{};

    NekoEntityReadoutPod pod{};
    bool hasPod = false;
    if (const auto* api = ResolveNekoRuntimeApi(world, entity); api && api->GetReadoutPod && world && entity.IsValid())
        hasPod = api->GetReadoutPod(world->GetWorldId(), entity, &pod);

    if (!hasPod)
    {
        pod.CurrentTime = comp.ScrubTimeSeconds;
        pod.FrameRate = comp.FrameRate;
        pod.TotalFrames = comp.ClipLengthFrames;
        pod.Duration = (comp.FrameRate > 1.0f) ? (static_cast<float>(comp.ClipLengthFrames) / comp.FrameRate) : 0.0f;
        pod.CurrentFrame = static_cast<int>(std::lround(comp.ScrubTimeSeconds * comp.FrameRate));
        pod.LimbIkEnabled = {comp.IkLeftHand, comp.IkRightHand, comp.IkLeftFoot, comp.IkRightFoot};
        pod.LimbPinned = {comp.PinLeftHand, comp.PinRightHand, comp.PinLeftFoot, comp.PinRightFoot};
        pod.LimbPinLockRot = {comp.PinLockRotLeftHand, comp.PinLockRotRightHand, comp.PinLockRotLeftFoot, comp.PinLockRotRightFoot};
    }

    // Limb missed / reached status readouts.
    for (std::size_t li = 0; li < 4u; ++li)
    {
        Label* lbl = st.LimbMissedReadouts[li];
        if (!lbl)
            continue;
        lbl->RemoveClass("neko-badge-missed");
        lbl->RemoveClass("neko-badge-reached");
        if (!pod.LimbIkEnabled[li])
        {
            lbl->SetText("IK Off");
        }
        else if (pod.LimbMissed[li])
        {
            lbl->AddClass("neko-badge-missed");
            lbl->SetText("Missed (" + FormatFixed(pod.LimbReachErrorMeters[li] * 1000.0f, 1) + " mm)");
        }
        else if (pod.LimbPinned[li])
        {
            lbl->AddClass("neko-badge-reached");
            lbl->SetText(pod.LimbPinLockRot[li] ? "Pinned + Angle" : "Pinned");
        }
        else
        {
            lbl->AddClass("neko-badge-reached");
            lbl->SetText("IK Ready");
        }
    }

    if (st.CustomIkReadout)
    {
        if (pod.CustomIkEnabled && pod.CustomIkCanonicalBone >= 0 &&
            static_cast<std::size_t>(pod.CustomIkCanonicalBone) < kNekoCanonicalBoneCount)
        {
            st.CustomIkReadout->SetText(
                std::string("Active on ") + GetNekoBoneTable()[static_cast<std::size_t>(pod.CustomIkCanonicalBone)].Label);
        }
        else
        {
            st.CustomIkReadout->SetText("Off");
        }
    }

    // Bone list IK / PIN / SPR / HLP badges.
    constexpr std::array<int, 4> kLimbEndBoneIdx = {9, 13, 16, 20};
    for (std::size_t i = 0; i < kNekoCanonicalBoneCount; ++i)
    {
        const auto& rw = st.BoneRows[i];
        bool hasIk = (pod.CustomIkEnabled && pod.CustomIkCanonicalBone == static_cast<int>(i));
        bool hasPin = false;
        for (std::size_t li = 0; li < 4u; ++li)
        {
            if (kLimbEndBoneIdx[li] == static_cast<int>(i))
            {
                if (pod.LimbIkEnabled[li]) hasIk = true;
                if (pod.LimbPinned[li]) hasPin = true;
            }
        }
        const bool hasSpr = (pod.SpringCanonicalMask & (1u << static_cast<std::uint32_t>(i))) != 0u;
        const bool hasHlp = (pod.HelperCanonicalMask & (1u << static_cast<std::uint32_t>(i))) != 0u;

        auto setVis = [](Label* l, bool show) {
            if (!l) return;
            if (show) l->RemoveClass("neko-hidden");
            else l->AddClass("neko-hidden");
        };
        setVis(rw.BadgeIk, hasIk);
        setVis(rw.BadgePin, hasPin);
        setVis(rw.BadgeSpr, hasSpr);
        setVis(rw.BadgeHlp, hasHlp);
    }

    if (st.HelperSummaryReadout)
    {
        int activeHelpers = 0;
        for (std::uint32_t b = 0; b < 22u; ++b)
            activeHelpers += ((pod.HelperCanonicalMask & (1u << b)) != 0u) ? 1 : 0;
        st.HelperSummaryReadout->SetText(std::to_string(activeHelpers) + " active helper twist bone(s)");
    }

    if (st.FrameReadout)
    {
        st.FrameReadout->SetText(
            std::to_string(pod.CurrentFrame) + " / " + std::to_string(pod.TotalFrames) +
            " (" + FormatFixed(pod.CurrentTime, 2) + " s)");
    }
    if (st.DurationReadout)
    {
        st.DurationReadout->SetText(
            FormatFixed(pod.Duration, 2) + " s @ " + FormatFixed(pod.FrameRate, 0) + " fps");
    }
    if (st.KeyframesReadout)
    {
        std::string ks = std::to_string(pod.KeyframeCount) + " key(s)";
        if (pod.KeyframeFrameCount > 0u)
        {
            ks += " [";
            const std::uint32_t showMax = std::min(pod.KeyframeFrameCount, 8u);
            for (std::uint32_t k = 0; k < showMax; ++k)
            {
                if (k > 0u) ks += ", ";
                ks += std::to_string(pod.KeyframeFrames[k]);
            }
            if (pod.KeyframeFrameCount > showMax)
                ks += ", ...";
            ks += "]";
        }
        st.KeyframesReadout->SetText(ks);
    }
    if (st.PinTrackReadout)
    {
        static constexpr std::array<const char*, 4> kShortLimb = {"LH", "RH", "LF", "RF"};
        std::string pins;
        for (std::size_t li = 0; li < 4u; ++li)
        {
            if (pod.LimbPinned[li])
            {
                if (!pins.empty()) pins += ", ";
                pins += kShortLimb[li];
                if (pod.LimbMissed[li]) pins += "(miss)";
            }
        }
        if (pins.empty())
            pins = "None";
        else
            pins += " · max err " + FormatFixed(pod.MaxPinErrorMeters * 1000.0f, 1) + " mm";
        st.PinTrackReadout->SetText(pins);
    }
    if (st.MappedBonesReadout)
        st.MappedBonesReadout->SetText(std::to_string(pod.MappedBones) + " / 22 mapped");
    if (st.ClipboardReadout)
        st.ClipboardReadout->SetText(pod.HasCopiedPose ? "Pose ready to paste" : "Empty");
}

class NekoLiveRefreshSentinel final : public UIElement
{
  public:
    explicit NekoLiveRefreshSentinel(std::shared_ptr<SectionState> state, UIElement* parent)
        : m_State(std::move(state))
    {
        AddClass("neko-hidden");
        if (UIManager* mgr = parent ? parent->GetOwnerManager() : nullptr)
        {
            m_Manager = UIManagerRef(mgr);
            std::weak_ptr<SectionState> weakState = m_State;
            m_Token = mgr->RegisterPeriodicRefresh([weakState]() {
                if (auto locked = weakState.lock(); locked && locked->Alive && *locked->Alive)
                    RefreshLiveReadouts(*locked);
            });
        }
    }

    ~NekoLiveRefreshSentinel() override
    {
        if (m_State && m_State->Alive)
            *m_State->Alive = false;
        if (UIManager* mgr = m_Manager.Get(); mgr && m_Token != 0u)
            mgr->UnregisterPeriodicRefresh(m_Token);
    }

  private:
    std::shared_ptr<SectionState> m_State;
    UIManagerRef m_Manager;
    std::uint64_t m_Token = 0u;
};

} // namespace

void BuildNekoAnimatorSections(UIElement* parent, const NekoSectionHost& host)
{
    if (!parent)
        return;

    auto st = std::make_shared<SectionState>();
    st->Host = host;
    const Comp comp = host.ReadComponent();
    const std::string& pfx = host.SectionKeyPrefix;

    auto addCompSlider = [st](UIElement* body,
                              const char* label,
                              float initial,
                              float minVal,
                              float maxVal,
                              float defVal,
                              const char* unit,
                              const char* tip,
                              std::function<void(Comp&, float)> setter) -> InspectorDrag::SliderWithFloatValueRow
    {
        const auto row = InspectorDrag::AddFloatSliderRow(
            body, label, initial, minVal, maxVal,
            [st, label, setter](float v) {
                st->Host.ApplyEdit(std::string("Change ") + label, [setter, v](Comp& c) { setter(c, v); }, false);
            },
            [st, label, setter](float v) {
                st->Host.ApplyEdit(std::string("Change ") + label, [setter, v](Comp& c) { setter(c, v); }, true);
                RefreshLiveReadouts(*st);
            },
            tip, unit);
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defVal);
        return row;
    };

    auto invokeRuntime = [st](const std::function<void(const NekoAnimatorRuntimeVTable&, std::uint64_t, ECS::EntityHandle)>& fn,
                              const char* unavailableMsg = "Spawn or tick a Neko Animator rig first.") -> bool
    {
        ECS::World* world = st->Host.ResolveWorld ? st->Host.ResolveWorld() : nullptr;
        const ECS::EntityHandle entity = (world && st->Host.ResolveEntity) ? st->Host.ResolveEntity(world) : ECS::EntityHandle{};
        const auto* api = ResolveNekoRuntimeApi(world, entity);
        if (!api || !world || !entity.IsValid())
        {
            if (st->Host.ReportStatus && unavailableMsg)
                st->Host.ReportStatus(unavailableMsg);
            return false;
        }
        fn(*api, world->GetWorldId(), entity);
        return true;
    };

    // -------------------------------------------------------------------------
    // 1. Character, Props & Posture
    // -------------------------------------------------------------------------
    if (Foldout* sec = AddNekoSection(parent, pfx, "character", "Character, Props & Posture", true))
    {
        UIElement* body = sec->GetContentContainer();

        const std::vector<Dropdown::Option> charOptions = {
            {"0", "Mannequin"}, {"1", "Ninja"}, {"2", "Pumpkin"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Character Preset", charOptions, static_cast<int>(comp.CharacterPreset),
                "Switch the articulated clean-room character archetype."))
        {
            dd->SetOnValueChanged([st](const std::string& val) {
                const auto preset = static_cast<Components::NekoCharacterPreset>(std::clamp(ParseIntSafe(val, 0), 0, 2));
                const Comp cur = st->Host.ReadComponent();
                st->Host.ApplyEdit("Change Character Preset", [preset](Comp& c) { c.CharacterPreset = preset; }, true);
                if (ECS::World* world = st->Host.ResolveWorld ? st->Host.ResolveWorld() : nullptr)
                {
                    const ECS::EntityHandle entity = st->Host.ResolveEntity ? st->Host.ResolveEntity(world) : ECS::EntityHandle{};
                    if (entity.IsValid() && world->IsValid(entity))
                    {
                        const NekoDemoSpawnReport rep = SwitchNekoCharacterRig(*world, entity, preset, cur.PropPreset);
                        if (rep.RootEntity.IsValid() && st->Host.OnRigReplaced)
                            st->Host.OnRigReplaced(rep.RootEntity);
                        if (st->Host.ReportStatus)
                            st->Host.ReportStatus(rep.Message);
                    }
                }
            });
        }

        const std::vector<Dropdown::Option> propOptions = {
            {"0", "None"}, {"1", "Sword (Right Hand)"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Hand Prop", propOptions, static_cast<int>(comp.PropPreset),
                "Attach or detach a hand-held prop skinned to the right hand."))
        {
            dd->SetOnValueChanged([st](const std::string& val) {
                const auto prop = static_cast<Components::NekoPropPreset>(std::clamp(ParseIntSafe(val, 0), 0, 1));
                const Comp cur = st->Host.ReadComponent();
                st->Host.ApplyEdit("Change Hand Prop", [prop](Comp& c) { c.PropPreset = prop; }, true);
                if (ECS::World* world = st->Host.ResolveWorld ? st->Host.ResolveWorld() : nullptr)
                {
                    const ECS::EntityHandle entity = st->Host.ResolveEntity ? st->Host.ResolveEntity(world) : ECS::EntityHandle{};
                    if (entity.IsValid() && world->IsValid(entity))
                    {
                        const NekoDemoSpawnReport rep = SwitchNekoCharacterRig(*world, entity, cur.CharacterPreset, prop);
                        if (rep.RootEntity.IsValid() && st->Host.OnRigReplaced)
                            st->Host.OnRigReplaced(rep.RootEntity);
                        if (st->Host.ReportStatus)
                            st->Host.ReportStatus(rep.Message);
                    }
                }
            });
        }

        const std::vector<Dropdown::Option> stateOptions = {
            {"0", "Idle"}, {"1", "Alert"}, {"2", "Wave"}, {"3", "Crouch"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "State Preset", stateOptions, static_cast<int>(comp.StatePreset),
                "Cross-faded base posture blended with timeline keyframes."))
        {
            dd->SetOnValueChanged([st](const std::string& val) {
                const auto preset = static_cast<Components::NekoAnimatorStatePreset>(std::clamp(ParseIntSafe(val, 0), 0, 3));
                st->Host.ApplyEdit("Change State Preset", [preset](Comp& c) { c.StatePreset = preset; }, true);
                RefreshLiveReadouts(*st);
            });
        }

        addCompSlider(body, "Cross-Fade", comp.CrossFadeDuration, 0.0f, 1.5f, 0.25f, "s",
                      "Blend duration when switching state presets.", [](Comp& c, float v) { c.CrossFadeDuration = v; });
        addCompSlider(body, "Breathing Amp", comp.BreathingAmplitudeDegrees, 0.0f, 12.0f, 2.4f, "deg",
                      "Chest breathing rotation amplitude.", [](Comp& c, float v) { c.BreathingAmplitudeDegrees = v; });
        addCompSlider(body, "Breathing Rate", comp.BreathingFrequencyHz, 0.0f, 1.5f, 0.30f, "Hz",
                      "Chest breathing cycle frequency.", [](Comp& c, float v) { c.BreathingFrequencyHz = v; });
        addCompSlider(body, "Head Yaw", comp.HeadYawDegrees, -70.0f, 70.0f, 0.0f, "deg",
                      "Procedural head-look yaw angle.", [](Comp& c, float v) { c.HeadYawDegrees = v; });
        addCompSlider(body, "Head Pitch", comp.HeadPitchDegrees, -45.0f, 45.0f, 0.0f, "deg",
                      "Procedural head-look pitch angle.", [](Comp& c, float v) { c.HeadPitchDegrees = v; });
        addCompSlider(body, "Spine Lean", comp.SpineLeanDegrees, -30.0f, 30.0f, 0.0f, "deg",
                      "Additive spine pitch lean.", [](Comp& c, float v) { c.SpineLeanDegrees = v; });
    }

    // -------------------------------------------------------------------------
    // 2. Hands and feet (IK + Spatial Pins + Custom Bone IK Chain)
    // -------------------------------------------------------------------------
    if (Foldout* sec = AddNekoSection(parent, pfx, "hands_and_feet", "Hands and feet", true))
    {
        UIElement* body = sec->GetContentContainer();

        InspectorDrag::AddToggleRow(
            body, "Keep angle while dragging", comp.KeepAngleWhileDragging,
            [st](bool v) {
                st->Host.ApplyEdit("Toggle Keep Angle While Dragging", [v](Comp& c) { c.KeepAngleWhileDragging = v; }, true);
            },
            "Keep hand or foot orientation steady while dragging IK offsets.");

        struct LimbSpec
        {
            const char* Title;
            NekoLimbId Id;
            std::uint8_t EndBoneIdx;
            bool IkInit;
            bool PinInit;
            bool LockRotInit;
            std::uint8_t EaseInit;
        };
        const std::array<LimbSpec, 4> limbs = {{
            {"Left Hand",  NekoLimbId::LeftArm,  9u,  comp.IkLeftHand,  comp.PinLeftHand,  comp.PinLockRotLeftHand,  comp.PinEaseFramesLeftHand},
            {"Right Hand", NekoLimbId::RightArm, 13u, comp.IkRightHand, comp.PinRightHand, comp.PinLockRotRightHand, comp.PinEaseFramesRightHand},
            {"Left Foot",  NekoLimbId::LeftLeg,  16u, comp.IkLeftFoot,  comp.PinLeftFoot,  comp.PinLockRotLeftFoot,  comp.PinEaseFramesLeftFoot},
            {"Right Foot", NekoLimbId::RightLeg, 20u, comp.IkRightFoot, comp.PinRightFoot, comp.PinLockRotRightFoot, comp.PinEaseFramesRightFoot},
        }};

        // Upstream-style compact IK & Pin quick cards with colored left accents.
        auto quickList = std::make_unique<UIElement>();
        quickList->AddClass("neko-limb-quick-list");
        for (std::size_t li = 0; li < limbs.size(); ++li)
        {
            const LimbSpec& spec = limbs[li];
            auto qrow = std::make_unique<UIElement>();
            qrow->AddClass("neko-limb-quick-row");
            qrow->AddClass((li == 0u || li == 2u) ? "neko-limb-accent-left" : "neko-limb-accent-right");

            auto qlbl = std::make_unique<Label>();
            qlbl->SetText(spec.Title);
            qlbl->AddClass("neko-limb-quick-label");
            qrow->AddChild(std::move(qlbl));

            auto ikBtn = std::make_unique<Button>();
            Button* ikRaw = ikBtn.get();
            ikBtn->AddClass("small");
            ikBtn->AddClass("secondary");
            ikBtn->AddClass("neko-action-btn");
            if (spec.IkInit) ikBtn->AddClass("neko-btn-active");
            ikBtn->SetText("IK");
            ikBtn->SetTooltip(std::string("Toggle analytical IK for ") + spec.Title);
            ikBtn->SetOnClick([st, li, ikRaw](UIEvent&) {
                bool nextVal = true;
                st->Host.ApplyEdit("Toggle Limb IK", [li, &nextVal](Comp& c) {
                    if (li == 0u) nextVal = (c.IkLeftHand = !c.IkLeftHand);
                    else if (li == 1u) nextVal = (c.IkRightHand = !c.IkRightHand);
                    else if (li == 2u) nextVal = (c.IkLeftFoot = !c.IkLeftFoot);
                    else nextVal = (c.IkRightFoot = !c.IkRightFoot);
                }, true);
                if (ikRaw)
                {
                    if (nextVal) ikRaw->AddClass("neko-btn-active");
                    else ikRaw->RemoveClass("neko-btn-active");
                }
                RefreshLiveReadouts(*st);
            });
            qrow->AddChild(std::move(ikBtn));

            auto pinBtn = std::make_unique<Button>();
            Button* pinRaw = pinBtn.get();
            pinBtn->AddClass("small");
            pinBtn->AddClass("secondary");
            pinBtn->AddClass("neko-action-btn");
            if (spec.PinInit) pinBtn->AddClass("neko-btn-active");
            pinBtn->SetText(spec.PinInit ? "Pinned" : "Pin");
            pinBtn->SetTooltip(std::string("Pin or unpin ") + spec.Title + " in world space");
            pinBtn->SetOnClick([st, li, pinRaw](UIEvent&) {
                bool nextVal = false;
                st->Host.ApplyEdit("Toggle Limb Pin", [li, &nextVal](Comp& c) {
                    if (li == 0u) nextVal = (c.PinLeftHand = !c.PinLeftHand);
                    else if (li == 1u) nextVal = (c.PinRightHand = !c.PinRightHand);
                    else if (li == 2u) nextVal = (c.PinLeftFoot = !c.PinLeftFoot);
                    else nextVal = (c.PinRightFoot = !c.PinRightFoot);
                }, true);
                if (pinRaw)
                {
                    pinRaw->SetText(nextVal ? "Pinned" : "Pin");
                    if (nextVal) pinRaw->AddClass("neko-btn-active");
                    else pinRaw->RemoveClass("neko-btn-active");
                }
                RefreshLiveReadouts(*st);
            });
            qrow->AddChild(std::move(pinBtn));

            quickList->AddChild(std::move(qrow));
        }
        body->AddChild(std::move(quickList));

        for (std::size_t li = 0; li < limbs.size(); ++li)
        {
            const LimbSpec& spec = limbs[li];
            InspectorUI::AddTextBlock(body, spec.Title, "neko-limb-subheader");

            st->LimbMissedReadouts[li] = InspectorUI::AddReadoutRow(
                body, "Status", "IK reach and spatial pin status.", "IK Ready", nullptr);

            InspectorDrag::AddToggleRow(
                body, "IK Enabled", spec.IkInit,
                [st, li](bool v) {
                    st->Host.ApplyEdit("Toggle Limb IK", [li, v](Comp& c) {
                        if (li == 0u) c.IkLeftHand = v;
                        else if (li == 1u) c.IkRightHand = v;
                        else if (li == 2u) c.IkLeftFoot = v;
                        else c.IkRightFoot = v;
                    }, true);
                    RefreshLiveReadouts(*st);
                },
                "Enable analytical 2-bone IK solving for this limb.");

            InspectorDrag::AddToggleRow(
                body, "Pin", spec.PinInit,
                [st, li](bool v) {
                    st->Host.ApplyEdit("Toggle Limb Pin", [li, v](Comp& c) {
                        if (li == 0u) c.PinLeftHand = v;
                        else if (li == 1u) c.PinRightHand = v;
                        else if (li == 2u) c.PinLeftFoot = v;
                        else c.PinRightFoot = v;
                    }, true);
                    RefreshLiveReadouts(*st);
                },
                "Lock this end-effector to its world-space anchor.");

            InspectorDrag::AddToggleRow(
                body, "Hold angle too", spec.LockRotInit,
                [st, li](bool v) {
                    st->Host.ApplyEdit("Toggle Pin Hold Angle", [li, v](Comp& c) {
                        if (li == 0u) c.PinLockRotLeftHand = v;
                        else if (li == 1u) c.PinLockRotRightHand = v;
                        else if (li == 2u) c.PinLockRotLeftFoot = v;
                        else c.PinLockRotRightFoot = v;
                    }, true);
                    RefreshLiveReadouts(*st);
                },
                "Lock world orientation along with world position while pinned.");

            addCompSlider(body, "Ease frames", static_cast<float>(spec.EaseInit), 0.0f, 60.0f, 6.0f, "f",
                          "Frames used to blend the spatial pin in and out.",
                          [li](Comp& c, float v) {
                              const auto ease = static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(v)), 0, 60));
                              if (li == 0u) c.PinEaseFramesLeftHand = ease;
                              else if (li == 1u) c.PinEaseFramesRightHand = ease;
                              else if (li == 2u) c.PinEaseFramesLeftFoot = ease;
                              else c.PinEaseFramesRightFoot = ease;
                          });

            AddNekoActionButtons(body, "neko-limb-actions", {
                {"Select Bone", "Select this limb's end-effector bone.", [st, endIdx = spec.EndBoneIdx]() {
                    st->Host.ApplyEdit("Select Limb Bone", [endIdx](Comp& c) { c.SelectedBoneIndex = endIdx; }, true);
                    SyncSelectedBoneWidgets(*st);
                }},
                {"Remove Pin", "Remove this spatial pin and clear its anchor immediately.", [st, li, id = spec.Id, invokeRuntime]() {
                    st->Host.ApplyEdit("Remove Limb Pin", [li](Comp& c) {
                        if (li == 0u) c.PinLeftHand = false;
                        else if (li == 1u) c.PinRightHand = false;
                        else if (li == 2u) c.PinLeftFoot = false;
                        else c.PinRightFoot = false;
                    }, true);
                    invokeRuntime([id](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                        if (api.RemoveLimbPin) api.RemoveLimbPin(wid, e, id);
                    }, nullptr);
                    RefreshLiveReadouts(*st);
                }},
            });
        }

        addCompSlider(body, "Pin Blend Rate", comp.PinBlendRate, 1.0f, 30.0f, 12.0f, "1/s",
                      "Fallback pin blend rate when ease frames is small.", [](Comp& c, float v) { c.PinBlendRate = v; });

        st->CustomIkReadout = InspectorUI::AddReadoutRow(
            body, "Custom IK Chain", "Optional 2-bone IK chain rooted two joints above the selected bone.", "Off", nullptr);
        AddNekoActionButtons(body, "neko-custom-ik-row", {
            {"Toggle Custom IK Limb", "Make or remove a 2-bone IK chain ending at the currently selected bone.",
             [st, invokeRuntime]() {
                 const Comp cur = st->Host.ReadComponent();
                 const HumanBone bone = NekoHumanBoneFromIndex(static_cast<int>(cur.SelectedBoneIndex));
                 invokeRuntime([st, bone](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                     if (!api.ToggleCustomIkChain)
                         return;
                     const bool active = api.ToggleCustomIkChain(wid, e, bone);
                     if (st->Host.ReportStatus)
                     {
                         st->Host.ReportStatus(active
                             ? std::string("Enabled custom 2-bone IK chain on ") + Animation::HumanBoneToString(bone) + "."
                             : "Disabled custom 2-bone IK chain (or selected bone lacks two ancestors).");
                     }
                 });
                 RefreshLiveReadouts(*st);
             }},
        });
    }

    // -------------------------------------------------------------------------
    // 3. Bones (SearchFieldWithFilter + 22 canonical bones with IK/PIN/SPR/HLP badges)
    // -------------------------------------------------------------------------
    if (Foldout* sec = AddNekoSection(parent, pfx, "bones", "Bones", true))
    {
        UIElement* body = sec->GetContentContainer();

        auto searchOwned = std::make_unique<SearchFieldWithFilter>();
        SearchFieldWithFilter* search = searchOwned.get();
        search->AddClass("neko-search-bar");
        search->SetPlaceholder("Find a bone...");
        search->SetOnQueryChanging([st](const std::string& q) { FilterBoneRows(*st, q); });
        search->SetOnQueryChanged([st](const std::string& q) { FilterBoneRows(*st, q); });
        body->AddChild(std::move(searchOwned));

        auto listOwned = std::make_unique<UIElement>();
        listOwned->AddClass("neko-bone-list");
        UIElement* list = listOwned.get();

        const auto& table = GetNekoBoneTable();
        for (std::size_t i = 0; i < table.size(); ++i)
        {
            const auto& meta = table[i];
            auto rowOwned = std::make_unique<UIElement>();
            UIElement* row = rowOwned.get();
            row->AddClass("neko-bone-row");
            const int depthClamped = std::clamp(meta.Depth, 0, 7);
            row->AddClass("neko-bone-depth-" + std::to_string(depthClamped));
            if (static_cast<int>(comp.SelectedBoneIndex) == static_cast<int>(i))
                row->AddClass("neko-bone-row-selected");

            auto boneIcon = std::make_unique<UIElement>();
            boneIcon->AddClass("neko-bone-icon");
            row->AddChild(std::move(boneIcon));

            auto btnOwned = std::make_unique<Button>();
            Button* btn = btnOwned.get();
            btn->AddClass("small");
            btn->AddClass("secondary");
            btn->AddClass("neko-bone-btn");
            btn->SetText(meta.Label);
            btn->SetTooltip(std::string("Select ") + meta.Label + " (" + meta.Group + ")");
            btn->SetOnClick([st, idx = static_cast<std::uint8_t>(i)](UIEvent&) {
                st->Host.ApplyEdit("Select Bone", [idx](Comp& c) { c.SelectedBoneIndex = idx; }, true);
                SyncSelectedBoneWidgets(*st);
            });
            row->AddChild(std::move(btnOwned));

            auto badgesOwned = std::make_unique<UIElement>();
            badgesOwned->AddClass("neko-bone-badges");
            auto makeBadge = [&](const char* text, const char* cssClass) -> Label* {
                auto lbl = std::make_unique<Label>();
                lbl->SetText(text);
                lbl->AddClass(cssClass);
                lbl->AddClass("neko-hidden");
                Label* raw = lbl.get();
                badgesOwned->AddChild(std::move(lbl));
                return raw;
            };
            st->BoneRows[i].Row = row;
            st->BoneRows[i].SelectBtn = btn;
            st->BoneRows[i].BadgeIk = makeBadge("IK", "neko-badge-ik");
            st->BoneRows[i].BadgePin = makeBadge("PIN", "neko-badge-pin");
            st->BoneRows[i].BadgeSpr = makeBadge("SPR", "neko-badge-spr");
            st->BoneRows[i].BadgeHlp = makeBadge("HLP", "neko-badge-hlp");

            row->AddChild(std::move(badgesOwned));
            list->AddChild(std::move(rowOwned));
        }

        body->AddChild(std::move(listOwned));
    }

    // -------------------------------------------------------------------------
    // 4. Selected Joint & Limits
    // -------------------------------------------------------------------------
    if (Foldout* sec = AddNekoSection(parent, pfx, "selected_joint", "Selected Joint & Limits", true))
    {
        UIElement* body = sec->GetContentContainer();
        st->SelectedBoneReadout = InspectorUI::AddReadoutRow(body, "Selected Bone", nullptr, "Hips", nullptr);

        auto writeEulerFromSliders = [st, invokeRuntime](bool commit) {
            const Comp cur = st->Host.ReadComponent();
            const HumanBone bone = NekoHumanBoneFromIndex(static_cast<int>(cur.SelectedBoneIndex));
            const Vector3 deg(
                st->JointEulerX.Slider ? st->JointEulerX.Slider->GetValue() : 0.0f,
                st->JointEulerY.Slider ? st->JointEulerY.Slider->GetValue() : 0.0f,
                st->JointEulerZ.Slider ? st->JointEulerZ.Slider->GetValue() : 0.0f);
            invokeRuntime([bone, deg, autoKey = (commit && cur.AutoKey)](
                              const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                if (api.SetBoneLocalEulerDegrees)
                    api.SetBoneLocalEulerDegrees(wid, e, bone, deg, autoKey);
            }, nullptr);
        };

        st->JointEulerX = InspectorDrag::AddFloatSliderRow(
            body, "Rotate X", 0.0f, -180.0f, 180.0f,
            [writeEulerFromSliders](float) { writeEulerFromSliders(false); },
            [writeEulerFromSliders](float) { writeEulerFromSliders(true); },
            "Selected bone local X pitch rotation.", "deg");
        InspectorDrag::SetupLabelDragSlider(st->JointEulerX.Label, st->JointEulerX.Slider, nullptr, nullptr, 0.0f);

        st->JointEulerY = InspectorDrag::AddFloatSliderRow(
            body, "Rotate Y", 0.0f, -180.0f, 180.0f,
            [writeEulerFromSliders](float) { writeEulerFromSliders(false); },
            [writeEulerFromSliders](float) { writeEulerFromSliders(true); },
            "Selected bone local Y yaw rotation.", "deg");
        InspectorDrag::SetupLabelDragSlider(st->JointEulerY.Label, st->JointEulerY.Slider, nullptr, nullptr, 0.0f);

        st->JointEulerZ = InspectorDrag::AddFloatSliderRow(
            body, "Rotate Z", 0.0f, -180.0f, 180.0f,
            [writeEulerFromSliders](float) { writeEulerFromSliders(false); },
            [writeEulerFromSliders](float) { writeEulerFromSliders(true); },
            "Selected bone local Z roll rotation.", "deg");
        InspectorDrag::SetupLabelDragSlider(st->JointEulerZ.Label, st->JointEulerZ.Slider, nullptr, nullptr, 0.0f);

        auto writeHipsOffset = [st, invokeRuntime](bool commit) {
            const Comp cur = st->Host.ReadComponent();
            const Vector3 off(
                st->HipsOffsetX.Slider ? st->HipsOffsetX.Slider->GetValue() : 0.0f,
                st->HipsOffsetY.Slider ? st->HipsOffsetY.Slider->GetValue() : 0.0f,
                st->HipsOffsetZ.Slider ? st->HipsOffsetZ.Slider->GetValue() : 0.0f);
            invokeRuntime([off, autoKey = (commit && cur.AutoKey)](
                              const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                if (api.SetHipsOffset)
                    api.SetHipsOffset(wid, e, off, autoKey);
            }, nullptr);
        };

        st->HipsOffsetX = InspectorDrag::AddFloatSliderRow(
            body, "Hips Offset X", 0.0f, -2.0f, 2.0f,
            [writeHipsOffset](float) { writeHipsOffset(false); },
            [writeHipsOffset](float) { writeHipsOffset(true); },
            "Root hips lateral translation offset.", "m");
        InspectorDrag::SetupLabelDragSlider(st->HipsOffsetX.Label, st->HipsOffsetX.Slider, nullptr, nullptr, 0.0f);

        st->HipsOffsetY = InspectorDrag::AddFloatSliderRow(
            body, "Hips Offset Y", 0.0f, -1.0f, 1.5f,
            [writeHipsOffset](float) { writeHipsOffset(false); },
            [writeHipsOffset](float) { writeHipsOffset(true); },
            "Root hips vertical translation offset.", "m");
        InspectorDrag::SetupLabelDragSlider(st->HipsOffsetY.Label, st->HipsOffsetY.Slider, nullptr, nullptr, 0.0f);

        st->HipsOffsetZ = InspectorDrag::AddFloatSliderRow(
            body, "Hips Offset Z", 0.0f, -2.0f, 2.0f,
            [writeHipsOffset](float) { writeHipsOffset(false); },
            [writeHipsOffset](float) { writeHipsOffset(true); },
            "Root hips forward translation offset.", "m");
        InspectorDrag::SetupLabelDragSlider(st->HipsOffsetZ.Label, st->HipsOffsetZ.Slider, nullptr, nullptr, 0.0f);

        AddNekoActionButtons(body, "neko-pose-actions", {
            {"Reset Bone", "Reset the selected bone rotation to rest.", [st, invokeRuntime]() {
                const Comp cur = st->Host.ReadComponent();
                const HumanBone bone = NekoHumanBoneFromIndex(static_cast<int>(cur.SelectedBoneIndex));
                invokeRuntime([bone](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                    if (api.ResetBone) api.ResetBone(wid, e, bone);
                });
                SyncSelectedBoneWidgets(*st);
            }},
            {"Reset Pose", "Reset all manual bone rotations and hips offset.", [st, invokeRuntime]() {
                invokeRuntime([](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                    if (api.ResetPose) api.ResetPose(wid, e);
                });
                SyncSelectedBoneWidgets(*st);
            }},
            {"Mirror L -> R", "Mirror left-side bone rotations onto the right side.", [st, invokeRuntime]() {
                invokeRuntime([](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                    if (api.MirrorPose) api.MirrorPose(wid, e, NekoMirrorMode::LeftToRight);
                });
                SyncSelectedBoneWidgets(*st);
            }},
            {"Mirror R -> L", "Mirror right-side bone rotations onto the left side.", [st, invokeRuntime]() {
                invokeRuntime([](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                    if (api.MirrorPose) api.MirrorPose(wid, e, NekoMirrorMode::RightToLeft);
                });
                SyncSelectedBoneWidgets(*st);
            }},
            {"Flip Pose", "Swap left and right across the sagittal mirror plane.", [st, invokeRuntime]() {
                invokeRuntime([](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                    if (api.MirrorPose) api.MirrorPose(wid, e, NekoMirrorMode::FlipPose);
                });
                SyncSelectedBoneWidgets(*st);
            }},
        });

        InspectorDrag::AddToggleRow(
            body, "Keep joints natural", comp.JointLimitsEnabled,
            [st](bool v) {
                st->Host.ApplyEdit("Toggle Joint Limits", [v](Comp& c) { c.JointLimitsEnabled = v; }, true);
            },
            "Enforce per-bone min/max angular joint limits.");

        auto pushBoneLimit = [st, invokeRuntime]() {
            const Comp cur = st->Host.ReadComponent();
            const HumanBone bone = NekoHumanBoneFromIndex(static_cast<int>(cur.SelectedBoneIndex));
            NekoJointLimit lim;
            lim.Enabled = st->BoneLimitToggle ? st->BoneLimitToggle->GetValue() : true;
            lim.MinDeg = Vector3(
                st->LimitMinX.Slider ? st->LimitMinX.Slider->GetValue() : -180.0f,
                st->LimitMinY.Slider ? st->LimitMinY.Slider->GetValue() : -180.0f,
                st->LimitMinZ.Slider ? st->LimitMinZ.Slider->GetValue() : -180.0f);
            lim.MaxDeg = Vector3(
                st->LimitMaxX.Slider ? st->LimitMaxX.Slider->GetValue() : 180.0f,
                st->LimitMaxY.Slider ? st->LimitMaxY.Slider->GetValue() : 180.0f,
                st->LimitMaxZ.Slider ? st->LimitMaxZ.Slider->GetValue() : 180.0f);
            invokeRuntime([bone, lim](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                if (api.SetJointLimit) api.SetJointLimit(wid, e, bone, lim);
            }, nullptr);
        };

        st->BoneLimitToggle = InspectorDrag::AddToggleRow(
            body, "Clamp Selected Bone", true,
            [pushBoneLimit](bool) { pushBoneLimit(); },
            "Enable angular clamping on the currently selected bone.");

        auto addLimitSlider = [&](const char* label, float defVal, InspectorDrag::SliderWithFloatValueRow& outRow) {
            outRow = InspectorDrag::AddFloatSliderRow(
                body, label, defVal, -180.0f, 180.0f,
                [pushBoneLimit](float) { pushBoneLimit(); },
                [pushBoneLimit](float) { pushBoneLimit(); },
                "Joint angle limit bound in degrees.", "deg");
            InspectorDrag::SetupLabelDragSlider(outRow.Label, outRow.Slider, nullptr, nullptr, defVal);
        };
        addLimitSlider("Min X", -90.0f, st->LimitMinX);
        addLimitSlider("Max X", 90.0f, st->LimitMaxX);
        addLimitSlider("Min Y", -90.0f, st->LimitMinY);
        addLimitSlider("Max Y", 90.0f, st->LimitMaxY);
        addLimitSlider("Min Z", -90.0f, st->LimitMinZ);
        addLimitSlider("Max Z", 90.0f, st->LimitMaxZ);
    }

    // -------------------------------------------------------------------------
    // 5. Hand Shapes
    // -------------------------------------------------------------------------
    if (Foldout* sec = AddNekoSection(parent, pfx, "hand_shapes", "Hand Shapes", false))
    {
        UIElement* body = sec->GetContentContainer();
        const std::vector<Dropdown::Option> shapes = {
            {"0", "Relaxed"}, {"1", "Fist"}, {"2", "Open"}, {"3", "Point"},
            {"4", "Grip"}, {"5", "Peace"}, {"6", "Pinch"},
        };

        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Left Hand Shape", shapes, static_cast<int>(comp.LeftHandShape),
                "Preset finger posture for the left hand."))
        {
            dd->SetOnValueChanged([st](const std::string& val) {
                const auto preset = static_cast<Components::NekoHandShapePreset>(std::clamp(ParseIntSafe(val, 0), 0, 6));
                const NekoHandPresetParams p = GetHandShapeParams(preset);
                st->Host.ApplyEdit("Change Left Hand Shape", [preset, p](Comp& c) {
                    c.LeftHandShape = preset;
                    c.LeftHandCurl = p.Curl;
                    c.LeftHandSpread = p.Spread;
                }, true);
            });
        }
        addCompSlider(body, "Left Curl", comp.LeftHandCurl, 0.0f, 1.0f, 0.25f, "",
                      "Overall left-hand finger curl.", [](Comp& c, float v) { c.LeftHandCurl = v; });
        addCompSlider(body, "Left Spread", comp.LeftHandSpread, -1.0f, 1.0f, 0.0f, "",
                      "Overall left-hand finger spread.", [](Comp& c, float v) { c.LeftHandSpread = v; });

        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Right Hand Shape", shapes, static_cast<int>(comp.RightHandShape),
                "Preset finger posture for the right hand."))
        {
            dd->SetOnValueChanged([st](const std::string& val) {
                const auto preset = static_cast<Components::NekoHandShapePreset>(std::clamp(ParseIntSafe(val, 0), 0, 6));
                const NekoHandPresetParams p = GetHandShapeParams(preset);
                st->Host.ApplyEdit("Change Right Hand Shape", [preset, p](Comp& c) {
                    c.RightHandShape = preset;
                    c.RightHandCurl = p.Curl;
                    c.RightHandSpread = p.Spread;
                }, true);
            });
        }
        addCompSlider(body, "Right Curl", comp.RightHandCurl, 0.0f, 1.0f, 0.25f, "",
                      "Overall right-hand finger curl.", [](Comp& c, float v) { c.RightHandCurl = v; });
        addCompSlider(body, "Right Spread", comp.RightHandSpread, -1.0f, 1.0f, 0.0f, "",
                      "Overall right-hand finger spread.", [](Comp& c, float v) { c.RightHandSpread = v; });
    }

    // -------------------------------------------------------------------------
    // 6. Springs & Helper Bones
    // -------------------------------------------------------------------------
    if (Foldout* sec = AddNekoSection(parent, pfx, "springs_helpers", "Springs & Helper Bones", false))
    {
        UIElement* body = sec->GetContentContainer();
        st->SpringBoneReadout = InspectorUI::AddReadoutRow(body, "Target Bone", nullptr, "Hips", nullptr);

        auto pushSpring = [st, invokeRuntime]() {
            const Comp cur = st->Host.ReadComponent();
            const HumanBone bone = NekoHumanBoneFromIndex(static_cast<int>(cur.SelectedBoneIndex));
            NekoSpringConfig cfg;
            cfg.Enabled = st->SpringEnabledToggle ? st->SpringEnabledToggle->GetValue() : false;
            cfg.Stiffness = st->SpringStiffness.Slider ? st->SpringStiffness.Slider->GetValue() : 45.0f;
            cfg.Damping = st->SpringDamping.Slider ? st->SpringDamping.Slider->GetValue() : 6.0f;
            cfg.Gravity = st->SpringGravity.Slider ? st->SpringGravity.Slider->GetValue() : 0.0f;
            cfg.Drag = st->SpringDrag.Slider ? st->SpringDrag.Slider->GetValue() : 0.15f;
            invokeRuntime([bone, cfg](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                if (api.SetBoneSpring) api.SetBoneSpring(wid, e, bone, cfg);
            }, nullptr);
            RefreshLiveReadouts(*st);
        };

        st->SpringEnabledToggle = InspectorDrag::AddToggleRow(
            body, "Spring Enabled", false,
            [pushSpring](bool) { pushSpring(); },
            "Enable deterministic secondary-motion spring dynamics on the selected bone.");

        st->SpringStiffness = InspectorDrag::AddFloatSliderRow(
            body, "Stiffness", 45.0f, 1.0f, 200.0f,
            [pushSpring](float) { pushSpring(); },
            [pushSpring](float) { pushSpring(); },
            "Restoring angular spring stiffness.", "");
        InspectorDrag::SetupLabelDragSlider(st->SpringStiffness.Label, st->SpringStiffness.Slider, nullptr, nullptr, 45.0f);

        st->SpringDamping = InspectorDrag::AddFloatSliderRow(
            body, "Damping", 6.0f, 0.1f, 40.0f,
            [pushSpring](float) { pushSpring(); },
            [pushSpring](float) { pushSpring(); },
            "Velocity damping rate preventing runaway oscillation.", "");
        InspectorDrag::SetupLabelDragSlider(st->SpringDamping.Label, st->SpringDamping.Slider, nullptr, nullptr, 6.0f);

        st->SpringGravity = InspectorDrag::AddFloatSliderRow(
            body, "Gravity", 0.0f, -20.0f, 20.0f,
            [pushSpring](float) { pushSpring(); },
            [pushSpring](float) { pushSpring(); },
            "Gravity droop torque applied to the spring bone.", "m/s2");
        InspectorDrag::SetupLabelDragSlider(st->SpringGravity.Label, st->SpringGravity.Slider, nullptr, nullptr, 0.0f);

        st->SpringDrag = InspectorDrag::AddFloatSliderRow(
            body, "Drag", 0.15f, 0.0f, 1.0f,
            [pushSpring](float) { pushSpring(); },
            [pushSpring](float) { pushSpring(); },
            "Air drag attenuation applied per step.", "");
        InspectorDrag::SetupLabelDragSlider(st->SpringDrag.Label, st->SpringDrag.Slider, nullptr, nullptr, 0.15f);

        AddNekoActionButtons(body, "neko-spring-actions", {
            {"Reset Springs", "Zero spring velocity and displacement across all bones.", [st, invokeRuntime]() {
                invokeRuntime([](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                    if (api.ResetBoneSprings) api.ResetBoneSprings(wid, e);
                });
            }},
        });

        auto pushHelper = [st, invokeRuntime]() {
            const Comp cur = st->Host.ReadComponent();
            const int idx = std::clamp(static_cast<int>(cur.SelectedBoneIndex), 0, static_cast<int>(kNekoCanonicalBoneCount) - 1);
            const HumanBone bone = NekoHumanBoneFromIndex(idx);
            NekoHelperBoneConfig cfg = BuildDefaultHelperConfigs(false)[static_cast<std::size_t>(idx)];
            cfg.Enabled = st->HelperEnabledToggle ? st->HelperEnabledToggle->GetValue() : false;
            cfg.TwistRatio = st->HelperTwistRatio.Slider ? st->HelperTwistRatio.Slider->GetValue() : 0.5f;
            cfg.SwingRatio = st->HelperSwingRatio.Slider ? st->HelperSwingRatio.Slider->GetValue() : 0.0f;
            if (cfg.DriverBone == HumanBone::None && idx + 1 < static_cast<int>(kNekoCanonicalBoneCount))
                cfg.DriverBone = NekoHumanBoneFromIndex(idx + 1);
            invokeRuntime([bone, cfg](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                if (api.SetBoneHelper) api.SetBoneHelper(wid, e, bone, cfg);
            }, nullptr);
            RefreshLiveReadouts(*st);
        };

        st->HelperEnabledToggle = InspectorDrag::AddToggleRow(
            body, "Helper / Twist Enabled", false,
            [pushHelper](bool) { pushHelper(); },
            "Drive this bone with partial swing/twist from its child joint.");

        st->HelperTwistRatio = InspectorDrag::AddFloatSliderRow(
            body, "Twist Ratio", 0.5f, 0.0f, 1.0f,
            [pushHelper](float) { pushHelper(); },
            [pushHelper](float) { pushHelper(); },
            "Fraction of child axial twist transferred to this bone.", "");
        InspectorDrag::SetupLabelDragSlider(st->HelperTwistRatio.Label, st->HelperTwistRatio.Slider, nullptr, nullptr, 0.5f);

        st->HelperSwingRatio = InspectorDrag::AddFloatSliderRow(
            body, "Swing Ratio", 0.0f, 0.0f, 1.0f,
            [pushHelper](float) { pushHelper(); },
            [pushHelper](float) { pushHelper(); },
            "Fraction of child swing transferred to this bone.", "");
        InspectorDrag::SetupLabelDragSlider(st->HelperSwingRatio.Label, st->HelperSwingRatio.Slider, nullptr, nullptr, 0.0f);

        st->HelperSummaryReadout = InspectorUI::AddReadoutRow(body, "Active Helpers", nullptr, "0 active helper twist bone(s)", nullptr);
        AddNekoActionButtons(body, "neko-helper-actions", {
            {"Enable Default Helpers", "Enable anatomical forearm, upper-arm, and thigh twist helpers.", [st, invokeRuntime]() {
                invokeRuntime([](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                    if (api.ApplyDefaultHelperBones) api.ApplyDefaultHelperBones(wid, e, true);
                });
                SyncSelectedBoneWidgets(*st);
                RefreshLiveReadouts(*st);
            }},
            {"Disable Helpers", "Turn off all helper twist drives.", [st, invokeRuntime]() {
                invokeRuntime([](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                    if (api.ApplyDefaultHelperBones) api.ApplyDefaultHelperBones(wid, e, false);
                });
                SyncSelectedBoneWidgets(*st);
                RefreshLiveReadouts(*st);
            }},
        });
    }

    // -------------------------------------------------------------------------
    // 7. Action Tools (All 10 upstream clip range tools)
    // -------------------------------------------------------------------------
    if (Foldout* sec = AddNekoSection(parent, pfx, "action_tools", "Action Tools", false))
    {
        UIElement* body = sec->GetContentContainer();

        const std::vector<Dropdown::Option> toolOptions = {
            {"0", "Spin or flip"},
            {"1", "Speed"},
            {"2", "Pause on a hit"},
            {"3", "Cut out"},
            {"4", "Travel"},
            {"5", "Face another way"},
            {"6", "Borrow from another"},
            {"7", "Join another"},
            {"8", "Hold still"},
            {"9", "Find the fastest moment"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Action Tool", toolOptions, static_cast<int>(comp.ActiveActionTool),
                "Clip range operation applied across [Range Start, Range End]."))
        {
            dd->SetOnValueChanged([st](const std::string& val) {
                const auto tool = static_cast<Components::NekoActionTool>(std::clamp(ParseIntSafe(val, 0), 0, 9));
                st->Host.ApplyEdit("Select Action Tool", [tool](Comp& c) { c.ActiveActionTool = tool; }, true);
            });
        }

        const std::vector<Dropdown::Option> partOptions = {
            {"0", "Whole Body"}, {"1", "Upper"}, {"2", "Lower"},
            {"3", "Left Arm"}, {"4", "Right Arm"}, {"5", "Head"}, {"6", "Legs"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Body Part", partOptions, static_cast<int>(comp.ActionBodyPart),
                "Anatomical region affected by Borrow from another and Hold still."))
        {
            dd->SetOnValueChanged([st](const std::string& val) {
                const auto part = static_cast<Components::NekoBodyPart>(std::clamp(ParseIntSafe(val, 0), 0, 6));
                st->Host.ApplyEdit("Select Action Body Part", [part](Comp& c) { c.ActionBodyPart = part; }, true);
            });
        }

        addCompSlider(body, "Range Start", static_cast<float>(comp.RangeStartFrame), 0.0f, 300.0f, 0.0f, "f",
                      "First frame of the action range.",
                      [](Comp& c, float v) { c.RangeStartFrame = std::max(0, static_cast<int>(std::lround(v))); });
        addCompSlider(body, "Range End", static_cast<float>(comp.RangeEndFrame), 0.0f, 300.0f, 72.0f, "f",
                      "Last frame of the action range.",
                      [](Comp& c, float v) { c.RangeEndFrame = std::max(0, static_cast<int>(std::lround(v))); });
        addCompSlider(body, "Amount", comp.ActionAmount, -4.0f, 12.0f, 1.0f, "",
                      "Tool parameter: turns (Spin), multiplier (Speed/Travel), frames (Pause), or quarter-turns (Face).",
                      [](Comp& c, float v) { c.ActionAmount = v; });

        st->ActionResultReadout = InspectorUI::AddReadoutRow(body, "Result", nullptr, "Ready", nullptr);
        AddNekoActionButtons(body, "neko-action-apply", {
            {"Apply Action Tool", "Execute the selected action tool across the configured frame range.",
             [st, invokeRuntime]() {
                 const Comp cur = st->Host.ReadComponent();
                 NekoActionRequestPod req{};
                 req.Tool = cur.ActiveActionTool;
                 req.BodyPart = cur.ActionBodyPart;
                 req.RangeStartFrame = cur.RangeStartFrame;
                 req.RangeEndFrame = cur.RangeEndFrame;
                 req.Amount = cur.ActionAmount;
                 req.SpinAxis = 1;
                 req.TrackBone = NekoHumanBoneFromIndex(static_cast<int>(cur.SelectedBoneIndex));
                 if (req.TrackBone == HumanBone::None)
                     req.TrackBone = HumanBone::RightHand;

                 invokeRuntime([st, req](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                     if (!api.ApplyActionTool)
                         return;
                     int resultFrame = -1;
                     float peakSpeed = 0.0f;
                     char msg[256]{};
                     api.ApplyActionTool(wid, e, &req, &resultFrame, &peakSpeed, msg, sizeof(msg));
                     if (st->ActionResultReadout)
                         st->ActionResultReadout->SetText(msg[0] != '\0' ? msg : "Done");
                     if (st->Host.ReportStatus && msg[0] != '\0')
                         st->Host.ReportStatus(msg);
                 });
                 RefreshLiveReadouts(*st);
             }},
        });
    }

    // -------------------------------------------------------------------------
    // 8. Skin Weights & Reference
    // -------------------------------------------------------------------------
    if (Foldout* sec = AddNekoSection(parent, pfx, "weights_reference", "Skin Weights & Reference", false))
    {
        UIElement* body = sec->GetContentContainer();
        addCompSlider(body, "Smooth Radius", comp.SkinWeightSmoothRadiusCm, 0.5f, 6.0f, 1.5f, "cm",
                      "Skin weight smoothing radius around joints.",
                      [](Comp& c, float v) { c.SkinWeightSmoothRadiusCm = v; });
        InspectorDrag::AddToggleRow(
            body, "Keep hard parts rigid", comp.KeepHardPartsRigid,
            [st](bool v) {
                st->Host.ApplyEdit("Toggle Rigid Hard Parts", [v](Comp& c) { c.KeepHardPartsRigid = v; }, true);
            },
            "Preserve stiff weighting on armor, soles, and rigid props.");

        st->ReferencePathField = InspectorUI::AddTextRow(
            body, "Reference Picture", "", "Path to a pose reference image or OpenPose skeleton JSON.");
        if (st->ReferencePathField)
        {
            st->ReferencePathField->SetOnValueChanged([st, invokeRuntime](const std::string& val) {
                const std::string trimmed = TrimWhitespace(val);
                invokeRuntime([trimmed](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                    if (api.SetReferencePicturePath)
                        api.SetReferencePicturePath(wid, e, trimmed.c_str());
                }, nullptr);
            });
        }
        addCompSlider(body, "Reference Opacity", comp.ReferencePictureOpacity, 0.0f, 1.0f, 0.5f, "",
                      "Overlay opacity metadata for the pose reference picture.",
                      [](Comp& c, float v) { c.ReferencePictureOpacity = v; });
    }

    // -------------------------------------------------------------------------
    // 9. Clip & Timeline (Transport, Easing, Clipboard, Track Summary, BVH/JSON IO)
    // -------------------------------------------------------------------------
    if (Foldout* sec = AddNekoSection(parent, pfx, "clip_timeline", "Clip & Timeline", true))
    {
        UIElement* body = sec->GetContentContainer();

        AddNekoActionButtons(body, "neko-timeline-transport", {
            {"First", "Jump to frame 0.", [st, invokeRuntime]() {
                st->Host.ApplyEdit("Pause for First Frame", [](Comp& c) { c.Playing = false; }, true);
                invokeRuntime([](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                    if (api.JumpFirstFrame) api.JumpFirstFrame(wid, e);
                });
                RefreshLiveReadouts(*st);
            }},
            {"Prev Key", "Jump to previous keyframe.", [st, invokeRuntime]() {
                st->Host.ApplyEdit("Pause for Prev Key", [](Comp& c) { c.Playing = false; }, true);
                invokeRuntime([](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                    if (api.JumpPrevKey) api.JumpPrevKey(wid, e);
                });
                RefreshLiveReadouts(*st);
            }},
            {"Prev", "Step back one frame.", [st, invokeRuntime]() {
                const bool steppedDirect = invokeRuntime([](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                    if (api.StepFrames) api.StepFrames(wid, e, -1);
                }, nullptr);
                st->Host.ApplyEdit("Step Prev Frame", [steppedDirect](Comp& c) {
                    c.Playing = false;
                    if (!steppedDirect)
                    {
                        c.StepFramesDelta = -1;
                        ++c.StepSerial;
                    }
                }, true);
                RefreshLiveReadouts(*st);
            }},
            {"Play / Pause", "Toggle timeline playback.", [st]() {
                const bool next = !st->Host.ReadComponent().Playing;
                st->Host.ApplyEdit("Toggle Playback", [next](Comp& c) { c.Playing = next; }, true);
                if (st->Host.ReportStatus)
                    st->Host.ReportStatus(next ? "Timeline playing." : "Timeline paused.");
                RefreshLiveReadouts(*st);
            }},
            {"Next", "Step forward one frame.", [st, invokeRuntime]() {
                const bool steppedDirect = invokeRuntime([](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                    if (api.StepFrames) api.StepFrames(wid, e, 1);
                }, nullptr);
                st->Host.ApplyEdit("Step Next Frame", [steppedDirect](Comp& c) {
                    c.Playing = false;
                    if (!steppedDirect)
                    {
                        c.StepFramesDelta = 1;
                        ++c.StepSerial;
                    }
                }, true);
                RefreshLiveReadouts(*st);
            }},
            {"Next Key", "Jump to next keyframe.", [st, invokeRuntime]() {
                st->Host.ApplyEdit("Pause for Next Key", [](Comp& c) { c.Playing = false; }, true);
                invokeRuntime([](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                    if (api.JumpNextKey) api.JumpNextKey(wid, e);
                });
                RefreshLiveReadouts(*st);
            }},
            {"Last", "Jump to final frame.", [st, invokeRuntime]() {
                st->Host.ApplyEdit("Pause for Last Frame", [](Comp& c) { c.Playing = false; }, true);
                invokeRuntime([](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                    if (api.JumpLastFrame) api.JumpLastFrame(wid, e);
                });
                RefreshLiveReadouts(*st);
            }},
        });

        AddNekoActionButtons(body, "neko-timeline-keys", {
            {"Add Key", "Insert or overwrite a pose keyframe at the current frame.", [st]() {
                st->Host.ApplyEdit("Add Keyframe", [](Comp& c) { ++c.AddKeyframeSerial; }, true);
                RefreshLiveReadouts(*st);
            }},
            {"Delete Key", "Delete the keyframe nearest the current frame.", [st]() {
                st->Host.ApplyEdit("Delete Keyframe", [](Comp& c) { ++c.DeleteKeyframeSerial; }, true);
                RefreshLiveReadouts(*st);
            }},
            {"Copy Pose", "Copy the current evaluated pose into the pose clipboard.", [st, invokeRuntime]() {
                invokeRuntime([st](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                    if (api.CopyCurrentPose && api.CopyCurrentPose(wid, e) && st->Host.ReportStatus)
                        st->Host.ReportStatus("Copied current pose to clipboard.");
                });
                RefreshLiveReadouts(*st);
            }},
            {"Paste Pose", "Paste the copied pose onto the current frame.", [st, invokeRuntime]() {
                const bool autoKey = st->Host.ReadComponent().AutoKey;
                invokeRuntime([st, autoKey](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                    if (api.PasteCopiedPose && api.PasteCopiedPose(wid, e, autoKey) && st->Host.ReportStatus)
                        st->Host.ReportStatus("Pasted pose onto current frame.");
                });
                SyncSelectedBoneWidgets(*st);
                RefreshLiveReadouts(*st);
            }},
            {"Reset Clip", "Restore the default 4-keyframe loop.", [st, invokeRuntime]() {
                invokeRuntime([st](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                    if (api.ResetTimeline) api.ResetTimeline(wid, e);
                    if (st->Host.ReportStatus) st->Host.ReportStatus("Restored default loop keyframes.");
                });
                SyncSelectedBoneWidgets(*st);
                RefreshLiveReadouts(*st);
            }},
        });

        InspectorDrag::AddToggleRow(
            body, "Auto-Key", comp.AutoKey,
            [st](bool v) { st->Host.ApplyEdit("Toggle Auto-Key", [v](Comp& c) { c.AutoKey = v; }, true); },
            "Automatically insert keyframes on joint and pose edits.");
        InspectorDrag::AddToggleRow(
            body, "Looping", comp.Looping,
            [st](bool v) { st->Host.ApplyEdit("Toggle Looping", [v](Comp& c) { c.Looping = v; }, true); },
            "Loop timeline playback seamlessly.");

        const std::vector<Dropdown::Option> easingOptions = {
            {"0", "Linear"}, {"1", "EaseIn"}, {"2", "EaseOut"}, {"3", "EaseInOut"}, {"4", "Step"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Easing Curve", easingOptions, static_cast<int>(comp.EasingMode),
                "Interpolation curve applied between timeline keyframes."))
        {
            dd->SetOnValueChanged([st, invokeRuntime](const std::string& val) {
                const auto mode = static_cast<Components::NekoEasingMode>(std::clamp(ParseIntSafe(val, 3), 0, 4));
                st->Host.ApplyEdit("Change Easing Curve", [mode](Comp& c) { c.EasingMode = mode; }, true);
                invokeRuntime([mode](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                    if (api.SetEasingMode) api.SetEasingMode(wid, e, mode);
                }, nullptr);
            });
        }

        const float maxScrub = std::max(0.5f, static_cast<float>(comp.ClipLengthFrames) / std::max(1.0f, comp.FrameRate));
        st->ScrubSlider = InspectorDrag::AddFloatSliderRow(
            body, "Scrub Time", comp.ScrubTimeSeconds, 0.0f, maxScrub,
            [st](float v) {
                st->Host.ApplyEdit("Scrub Timeline", [v](Comp& c) {
                    c.ScrubTimeSeconds = v;
                    ++c.ScrubSerial;
                }, false);
            },
            [st](float v) {
                st->Host.ApplyEdit("Scrub Timeline", [v](Comp& c) {
                    c.Playing = false;
                    c.ScrubTimeSeconds = v;
                    ++c.ScrubSerial;
                }, true);
                RefreshLiveReadouts(*st);
            },
            "Scrub timeline playback cursor.", "s");
        InspectorDrag::SetupLabelDragSlider(st->ScrubSlider.Label, st->ScrubSlider.Slider, nullptr, nullptr, 0.0f);

        addCompSlider(body, "Speed", comp.TimelineSpeed, 0.0f, 3.0f, 1.0f, "x",
                      "Playback speed multiplier.", [](Comp& c, float v) { c.TimelineSpeed = v; });
        addCompSlider(body, "FPS", comp.FrameRate, 12.0f, 120.0f, 30.0f, "fps",
                      "Timeline frame rate (12..120 fps).", [](Comp& c, float v) { c.FrameRate = v; });
        addCompSlider(body, "Length", static_cast<float>(comp.ClipLengthFrames), 6.0f, 600.0f, 72.0f, "f",
                      "Clip duration in frames.",
                      [](Comp& c, float v) { c.ClipLengthFrames = std::clamp(static_cast<int>(std::lround(v)), 6, 600); });

        st->FrameReadout = InspectorUI::AddReadoutRow(body, "Frame", nullptr, "0 / 72 (0.00 s)", nullptr);
        st->DurationReadout = InspectorUI::AddReadoutRow(body, "Duration", nullptr, "2.40 s @ 30 fps", nullptr);
        st->KeyframesReadout = InspectorUI::AddReadoutRow(body, "Keyframes", nullptr, "4 key(s)", nullptr);
        st->PinTrackReadout = InspectorUI::AddReadoutRow(body, "Pin Track", nullptr, "LF, RF", nullptr);
        st->MappedBonesReadout = InspectorUI::AddReadoutRow(body, "Skeleton", nullptr, "0 / 22 mapped", nullptr);
        st->ClipboardReadout = InspectorUI::AddReadoutRow(body, "Pose Clipboard", nullptr, "Empty", nullptr);

        AddNekoActionButtons(body, "neko-export-io", {
            {"Export BVH", "Export the current clip to Assets/Exports/NekoAnimator/clip.bvh.", [st, invokeRuntime]() {
                const std::filesystem::path outPath = GetExportsDirectory() / "neko_clip.bvh";
                invokeRuntime([st, outPath](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                    if (!api.ExportClipBvhToPath) return;
                    char msg[260]{};
                    api.ExportClipBvhToPath(wid, e, outPath.string().c_str(), msg, sizeof(msg));
                    if (st->Host.ReportStatus) st->Host.ReportStatus(msg);
                });
            }},
            {"Export JSON", "Export keyframes and curves to Assets/Exports/NekoAnimator/neko_clip.json.", [st, invokeRuntime]() {
                const std::filesystem::path outPath = GetExportsDirectory() / "neko_clip.json";
                invokeRuntime([st, outPath](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                    if (!api.ExportClipJsonToPath) return;
                    char msg[260]{};
                    api.ExportClipJsonToPath(wid, e, outPath.string().c_str(), msg, sizeof(msg));
                    if (st->Host.ReportStatus) st->Host.ReportStatus(msg);
                });
            }},
            {"Import JSON", "Import clip keyframes from Assets/Exports/NekoAnimator/neko_clip.json.", [st, invokeRuntime]() {
                const std::filesystem::path inPath = GetExportsDirectory() / "neko_clip.json";
                invokeRuntime([st, inPath](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                    if (!api.ImportClipJsonFromPath) return;
                    char msg[260]{};
                    api.ImportClipJsonFromPath(wid, e, inPath.string().c_str(), msg, sizeof(msg));
                    if (st->Host.ReportStatus) st->Host.ReportStatus(msg);
                });
                SyncSelectedBoneWidgets(*st);
                RefreshLiveReadouts(*st);
            }},
            {"Import BVH", "Import motion clip from Assets/Exports/NekoAnimator/neko_clip.bvh.", [st, invokeRuntime]() {
                const std::filesystem::path inPath = GetExportsDirectory() / "neko_clip.bvh";
                invokeRuntime([st, inPath](const NekoAnimatorRuntimeVTable& api, std::uint64_t wid, ECS::EntityHandle e) {
                    if (!api.ImportClipBvhFromPath) return;
                    char msg[260]{};
                    api.ImportClipBvhFromPath(wid, e, inPath.string().c_str(), msg, sizeof(msg));
                    if (st->Host.ReportStatus) st->Host.ReportStatus(msg);
                });
                SyncSelectedBoneWidgets(*st);
                RefreshLiveReadouts(*st);
            }},
        });
    }

    SyncSelectedBoneWidgets(*st);
    RefreshLiveReadouts(*st);
    parent->AddChild(std::make_unique<NekoLiveRefreshSentinel>(st, parent));
}

} // namespace GameEngine::NekoAnimator
