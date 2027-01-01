#include "PromptFiles/PromptFileStrip.h"

#include "AssetCore/GUID.h"
#include "GameView/GameViewSnapshots.h"
#include "Image/Decode.h"
#include "Image/Encode.h"
#include "Image/Resample.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Panels/ConfirmActionModal.h"
#include "PromptFiles/PromptInkOverlay.h"
#include "Collaboration/Session/SessionDirections.h"
#include "UI/StyleUtil.h"
#include "Types/PathUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Layout/ElementOverrideHelpers.h"
#include "UI/Registration/ElementRegistration.h"
#include "UI/UIEvents.h"
#include "UI/UIManager.h"
#include "UI/UIPrimitive.h"
#include "UI/UiPostHandle.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace GameEngine
{
namespace
{
constexpr auto kLayout = "ai-assistant:Editor/UI/controls/PromptFiles/PromptInk.uxml";
constexpr auto kStyle = "Editor/UI/controls/PromptFiles/PromptInk.css";

struct Sheet
{
    std::filesystem::path Preview;
    Image::Image8 Pixels;
    PromptFile Source;
    std::vector<uint8_t> Jpeg;

    ~Sheet()
    {
        std::error_code error;
        if (!Preview.empty())
            std::filesystem::remove(Preview, error);
    }

    bool Prepare(PromptFile image)
    {
        Source = std::move(image);
        Pixels = Image::Decode8({reinterpret_cast<const uint8_t*>(Source.Bytes.data()), Source.Bytes.size()},
                                Source.Name, Image::DecodeChannels::Rgba);
        // Keep all six cells of a wide video reference. A square photo may
        // need a smaller edge so its flattened PNG fits the attachment limit.
        if (Pixels.Valid)
        {
            const uint32_t limit = Pixels.Width * uint64_t{Pixels.Height} > 1'800'000 ? 1320 : 1536;
            if (std::max(Pixels.Width, Pixels.Height) > limit)
                Pixels = Image::ResampleToLongEdge(Pixels.Pixels, Pixels.Width, Pixels.Height, limit,
                                                    Image::ResampleColorSpace::Srgb);
        }
        if (Pixels.Valid)
            Jpeg = Editor::EncodeSessionPreview(Pixels.Pixels, Pixels.Width, Pixels.Height);
        std::error_code error;
        std::filesystem::create_directories(Preview.parent_path(), error);
        return Pixels.Valid && !error && Image::WritePngFile(Preview, Pixels.Pixels, Pixels.Width, Pixels.Height);
    }
};

class PromptInkCanvas final : public PromptInkOverlay
{
public:
    bool Open(ConfirmActionModal& dialog, std::shared_ptr<Sheet> sheet, PromptFileStrip::InkRoom getRoom,
              std::function<void(std::shared_ptr<Sheet>, PromptInk)> done)
    {
        auto* undo = dialog.FindById<Button>("InkUndo"_sid).Get();
        auto* clear = dialog.FindById<Button>("InkClear"_sid).Get();
        auto* color = dialog.FindById<Dropdown>("InkColor"_sid).Get();
        auto* size = dialog.FindById<Dropdown>("InkSize"_sid).Get();
        auto* picture = dialog.FindById("InkPicture"_sid);
        auto* status = dialog.FindById<Label>("InkStatus"_sid).Get();
        auto* sharing = dialog.FindById("InkSharing"_sid);
        auto* mode = dialog.FindById<Dropdown>("InkMode"_sid).Get();
        auto* notice = dialog.FindById<Label>("InkNotice"_sid).Get();
        if (!undo || !clear || !color || !size || !picture || !status || !mode || !sharing || !notice || m_Sheet)
            return false;
        m_Sheet = std::move(sheet);
        SetExtent(m_Sheet->Pixels.Width, m_Sheet->Pixels.Height);
        m_Mode = mode;
        m_Notice = notice;
        auto* room = getRoom ? getRoom() : nullptr;
        m_Room = room && room->Enabled() && !m_Sheet->Jpeg.empty() ? getRoom : nullptr;
        m_Epoch = m_Room ? room->Epoch() : 0;
        UIUtil::SetClassPresent(*sharing, "hidden", !m_Room);
        mode->SetEnabled(m_Room != nullptr);
        mode->SetOptions({{"send", "Only on send", ""}, {"live", "Live pen", ""}});
        mode->SetOnValueChanged([this](const std::string& value) { SetLive(value == "live"); });
        SetLive(false);
        m_Undo = undo;
        m_Clear = clear;
        m_Status = status;
        m_Done = std::move(done);
        m_Ink.Clear();
        m_Drawing = false;
        UI::Layout::SetBackgroundPath(*picture, PathToUtf8(m_Sheet->Preview));
        color->SetOptions({{"amber", "Amber", ""}, {"mint", "Mint", ""}, {"pink", "Pink", ""}, {"white", "White", ""}});
        size->SetOptions({{"fine", "Fine", ""}, {"medium", "Medium", ""}, {"thick", "Thick", ""}});
        m_Color = color;
        m_Size = size;
        undo->SetOnClick([this](UIEvent&) { m_Ink.Undo(); Refresh(); });
        clear->SetOnClick([this](UIEvent&) { m_Ink.Clear(); Refresh(); });
        dialog.SetOnCancel([this] { Close(false); });
        dialog.SetOnConfirm([this] { Close(true); });
        Refresh();
        dialog.Show("Mark a reference", "Draw on " + m_Sheet->Source.Name + ". The original stays unchanged.", "Use copy");
        return true;
    }

    void OnEvent(UIEvent& event) override
    {
        if (!m_Sheet)
            return;
        float x, y, w, h;
        GetHitTestBounds(x, y, w, h);
        if (!Fit(x, y, w, h))
            return;
        const PromptInk::Point point{(event.X - x) / w, (event.Y - y) / h};
        if (event.Id == kEventMouseDown && event.Button == 0)
        {
            const auto ink = m_Color->GetSelectedValue();
            const auto size = m_Size->GetSelectedValue();
            const uint32_t color = ink == "mint" ? UI::PackColorU8(83, 249, 221, 255) :
                                   ink == "pink" ? UI::PackColorU8(255, 101, 164, 255) :
                                   ink == "white" ? 0xffffffffu : UI::PackColorU8(255, 203, 82, 255);
            if (!m_Ink.Begin(point, color, size == "thick" ? 0.016f : size == "medium" ? 0.009f : 0.005f))
                return;
            m_Drawing = true;
            event.Capture(this);
        }
        else if (m_Drawing && (event.Id == kEventMouseMove || event.Id == kEventMouseUp))
        {
            const bool changed = m_Ink.Extend({std::clamp(point.x, 0.0f, 1.0f), std::clamp(point.y, 0.0f, 1.0f)});
            m_Drawing = event.Id != kEventMouseUp;
            if (changed)
            {
                m_Changed = true;
                MarkDirty(VisualDirty);
            }
        }
        else if (m_Drawing && event.Id == kEventMouseCancel)
        {
            m_Drawing = false;
            m_Ink.Undo();
        }
        else
            return;
        if (event.Id != kEventMouseMove)
            Refresh();
        event.Stop();
    }

    void OnGeneratePrimitives(UI::PrimitiveEmitContext& ctx, const ResolvedStyle&, float x, float y, float w, float h) override
    {
        if (m_Sheet)
            Draw(ctx, m_Ink.Strokes(), x, y, w, h);
    }

    void OnPostLayout() override
    {
        if (!m_Sheet || !m_Room)
            return;
        auto* room = m_Room();
        if (!room || !room->Enabled() || room->Epoch() != m_Epoch)
        {
            StopSharing();
            m_Mode->SetSelectedIndexWithoutNotify(0);
            m_Mode->SetEnabled(false);
            m_Notice->SetText("Live pen stopped. This copy is private.");
            m_Room = nullptr;
            return;
        }
        // One snapshot at most per frame, even when the pen sends many samples.
        if (m_Changed && !m_Page.empty())
        {
            if (!room->Draw(m_Page, m_Ink.Strokes()))
                SetLive(false);
            m_Changed = false;
        }
    }

    ~PromptInkCanvas() override { StopSharing(); }

private:
    void StopSharing()
    {
        if (!m_Page.empty() && m_Room)
            if (auto* room = m_Room())
                room->Stop(m_Page);
        m_Page.clear();
    }

    void SetLive(bool live)
    {
        StopSharing();
        auto* room = m_Room ? m_Room() : nullptr;
        if (live && m_Sheet && room && room->Enabled() && room->Epoch() == m_Epoch)
            m_Page = room->Begin(m_Sheet->Jpeg);
        if (!m_Page.empty())
        {
            m_Changed = true;
            m_Notice->SetText("Live · Your pen group can see this picture and your marks.");
            return;
        }
        m_Mode->SetSelectedIndexWithoutNotify(0);
        m_Notice->SetText(live ? "Unable to go live. This copy is private."
                               : "Only you see this copy until you send it.");
    }

    void Refresh()
    {
        m_Changed = true;
        m_Undo->SetEnabled(!m_Drawing && !m_Ink.Empty());
        m_Clear->SetEnabled(!m_Drawing && !m_Ink.Empty());
        m_Status->SetText(m_Drawing ? "Drawing" : m_Ink.Empty() ? "Pen or mouse" :
            std::to_string(m_Ink.Strokes().size()) + (m_Ink.Strokes().size() == 1 ? " mark" : " marks"));
        MarkDirty(VisualDirty);
    }

    void Close(bool keep)
    {
        if (!m_Sheet)
            return;
        StopSharing();
        m_Room = nullptr;
        if (auto* ui = GetOwnerManager())
            ui->BackgroundImages().Evict(PathToUtf8(m_Sheet->Preview));
        if (auto* picture = GetParent())
            UI::Layout::DisableBackgroundOverride(*picture);
        auto sheet = std::move(m_Sheet);
        auto done = std::move(m_Done);
        done(keep ? std::move(sheet) : nullptr, std::move(m_Ink));
        m_Ink = {};
        m_Drawing = false;
    }

    PromptFileStrip::InkRoom m_Room = nullptr;
    Dropdown* m_Mode = nullptr;
    Label* m_Notice = nullptr;
    uint64_t m_Epoch = 0;
    std::string m_Page;
    bool m_Changed = false;
    Label* m_Status = nullptr;
    Dropdown* m_Color = nullptr;
    Dropdown* m_Size = nullptr;
    Button* m_Undo = nullptr;
    Button* m_Clear = nullptr;
    std::shared_ptr<Sheet> m_Sheet;
    std::function<void(std::shared_ptr<Sheet>, PromptInk)> m_Done;
    PromptInk m_Ink;
    bool m_Drawing = false;
};

auto s_RegisterInkCanvas = UIRegistration::RegisterWithFactory<PromptInkCanvas>(
    "PromptInkCanvas", [] { return std::make_unique<PromptInkCanvas>(); });
} // namespace

void PromptFileStrip::MarkFrame(const Editor::GameViewSnapshot& frame)
{
    if (!frame.Ready || frame.Jpeg.empty())
        return Report("Open Game View during Play and try again.");
    PromptFile image;
    image.Kind = PromptFileKind::Image;
    image.Name = "Game frame " + std::to_string(frame.Frame);
    image.Bytes.assign(reinterpret_cast<const char*>(frame.Jpeg.data()), frame.Jpeg.size());
    MarkPicture({}, image);
}

void PromptFileStrip::MarkPicture(const std::filesystem::path& path, const PromptFile& image)
{
    if (!m_Jobs || m_Marking || image.Kind != PromptFileKind::Image)
        return;

    const auto revision = ++m_MarkRevision;
    m_Marking = true;
    const auto sheet = std::make_shared<Sheet>();
    sheet->Preview = m_PasteFolder / ("pen-" + GUID::Generate().ToCompactString() + ".png");
    const auto show = [this, revision, path, sheet](bool prepared) {
        if (revision != m_MarkRevision)
            return;
        auto* ui = GetOwnerManager();
        auto* root = ui ? ui->GetRootElement() : nullptr;
        auto* dialog = prepared && root ? ConfirmActionModal::FindOrCreate(*root, "PromptInkDialog") : nullptr;
        auto* content = dialog ? dialog->FindById("confirm-action-content"_sid) : nullptr;
        if (content && !dialog->IsVisible())
        {
            if (!content->FindById("InkPicture"_sid))
            {
                dialog->RequestSubtreeStyleAssetPath(kStyle, "ai-assistant");
                dialog->SetWindowWidthClass("modal-window-960");
                ui->InstantiateLayoutChildrenFromAssetPath(content, kLayout);
            }
            auto* canvas = content->FindById<PromptInkCanvas>("InkCanvas"_sid).Get();
            if (canvas && canvas->Open(*dialog, sheet, m_InkRoom,
                [owner = MakeWeakRef(this), revision, path](std::shared_ptr<Sheet> accepted, PromptInk ink) {
                    auto* strip = owner.Get();
                    if (!strip || revision != strip->m_MarkRevision)
                        return;
                    if (!accepted)
                    {
                        strip->m_Marking = false;
                        return;
                    }
                    strip->m_Jobs->EnqueueWork(
                        [strip, post = strip->GetPostHandle(), path, accepted, ink = std::move(ink), revision] {
                            const auto name = (ink.Empty() ? "" : "Marked ") + accepted->Source.Name + ".png";
                            auto result = std::make_shared<PromptFileLoad>(
                                ink.Apply(accepted->Pixels, name, accepted->Source.FrameTimesMs, &accepted->Source));
                            post.Post([strip, revision, path, result] {
                                strip->PublishPicture(revision, path, std::move(*result));
                            });
                        }, JobSystem::JobPriority::Background);
                }))
                return;
        }
        m_Marking = false;
        Report(dialog && dialog->IsVisible() ? "Close the other drawing before opening another."
                                             : "This picture could not be opened.");
    };
    m_Jobs->EnqueueWork([sheet, image, show, post = GetPostHandle()]() mutable {
        const bool prepared = sheet->Prepare(std::move(image));
        post.Post([show, prepared] { show(prepared); });
    }, JobSystem::JobPriority::Background);
}
} // namespace GameEngine
