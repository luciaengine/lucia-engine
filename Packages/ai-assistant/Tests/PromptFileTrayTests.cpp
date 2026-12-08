#include "PromptFileDropZone.h"
#include "PromptFileTray.h"
#include "PromptTextArea.h"

#include "Editor/DragDropPayloads.h"
#include "Assets/AssetManager.h"
#include "Platform/Shell.h"
#include "TestTempDir.h"
#include "UIPixelReadback.h"
#include "UI/Parsers/CSSParser.h"
#include "UI/Registration/ElementRegistration.h"
#include "Image/Encode.h"
#include "Input/InputSystem.h"
#include "Platform/Clipboard.h"

#include "JobSystem/WorkStealingThreadPool.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Button.h"
#include "UI/UIManager.h"
#include "UIRgTestHarness.h"
#include "UI/UIElement.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <cstdlib>
#include <chrono>
#include <fstream>
#include <memory>
#include <span>
#include <string>
#include <thread>
#include <vector>

using namespace GameEngine;

namespace
{
class PromptFileTrayTests : public ::testing::Test
{
protected:
    void SetUp() override
    {
        m_Root = std::filesystem::temp_directory_path() /
                 ("prompt-file-tray-" + std::string(::testing::UnitTest::GetInstance()->current_test_info()->name()));
        std::filesystem::remove_all(m_Root);
        std::filesystem::create_directories(m_Root);
    }
    void TearDown() override { std::filesystem::remove_all(m_Root); }

    std::filesystem::path Write(const std::string& name, const std::string& bytes) const
    {
        const std::filesystem::path path = m_Root / name;
        std::ofstream(path, std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        return path;
    }

    std::filesystem::path m_Root;
};

// A tray in a live UI, its reads on a pool of its own; Settle drains the posted reads.
struct TrayHost
{
    std::unique_ptr<Rendering::IDevice> Device = MakeHeadlessDevice();
    TestUtils::ScopedTempDir Temp{TestUtils::MakeUniqueTempDirectory("prompt-tray-assets")};
    JobSystem::WorkStealingThreadPool Pool{2};
    AssetManager Assets;
    UITesting::FixedScalePlatform HeadlessPlatform{1.0f};
    std::unique_ptr<UIManager> Ui;
    UIElement* Strip = nullptr;
    UIElement* Items = nullptr;
    std::string Status;
    // What the tray's clipboard holds, and the limit its last read asked for.
    Platform::ClipboardImage Clipboard;
    std::size_t ClipboardLimit = 0;
    std::unique_ptr<PromptFileTray> Tray;

    TrayHost()
    {
        if (!Device)
            return;
        UIRegistration::RegisterBuiltInControls();
        AssetSourceDesc package;
        package.Alias = "ai-assistant";
        package.Root = Platform::GetExecutablePath().parent_path() / "AiAssistantPanelFixtures" / "ai-assistant";
        if (!Assets.Initialize(Temp.Path() / "Assets", &Pool, Temp.Path() / "AssetDatabase.assetdb",
                               Temp.Path() / "Cache") || !Assets.RegisterSource(package))
            return;
        Assets.WaitForStartupScan("ai-assistant");
        Ui = std::make_unique<UIManager>(Device.get(), &Assets);
        Ui->SetPlatform(&HeadlessPlatform);
        Ui->SetRoot(std::make_unique<UIElement>());
        auto strip = std::make_unique<UIElement>();
        Strip = strip.get();
        auto items = std::make_unique<UIElement>();
        Items = items.get();
        Strip->AddChild(std::move(items));
        Ui->GetRootElement()->AddChild(std::move(strip));
        Tray = std::make_unique<PromptFileTray>(*Strip, *Items, Pool, PasteFolder(), [this](std::size_t limit)
                                                { ClipboardLimit = limit; return Clipboard; },
                                                [this](const std::string& text) { Status = text; });
    }

    bool Ready() const { return Tray != nullptr; }

    std::filesystem::path PasteFolder() const { return Temp.Path() / "Pasted"; }

    // The number of files under the paste folder.
    std::size_t PastedFiles() const
    {
        std::error_code error;
        std::size_t count = 0;
        for (auto it = std::filesystem::recursive_directory_iterator(PasteFolder(), error);
             !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error))
            count += it->is_regular_file() ? 1 : 0;
        return count;
    }

    void CopyPng(const std::vector<uint8_t>& png) { Clipboard = {Platform::ClipboardImageStatus::Image, png}; }

    // Runs UI frames, 5 ms apart, until no file is loading, for up to 2 s; false when one still is.
    bool Settle()
    {
        for (int frame = 0; frame < 400 && Tray->IsLoading(); ++frame)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            Ui->Update(0.0f, /*interactive=*/false);
        }
        return !Tray->IsLoading();
    }
};

void CaptureSettledTray(TrayHost& host)
{
    const char* directory = std::getenv("GE_PROMPT_TRAY_CAPTURE_DIR");
    if (!directory)
        return;
    std::ifstream style(Platform::GetExecutablePath().parent_path() /
        "AiAssistantPanelFixtures/ai-assistant/Editor/UI/panels/PromptPanel.css");
    ASSERT_TRUE(style) << "shipped PromptPanel.css not staged";
    std::string css((std::istreambuf_iterator<char>(style)), {});
    css += R"(
      .tray-capture { width: 800px; height: 600px; background-color: #181b20; font-family: Roboto;
        --ui_color_bg_tabbar: #242932; --ui_color_bg_panel: #323944; --ui_color_text_primary: #eeeeee; }
      .hidden { display: none; }
    )";
    auto sheet = std::make_shared<Stylesheet>();
    ASSERT_TRUE(UIParsing::CSSParser::ParseStylesFromString(css, *sheet));
    host.Ui->GetRootElement()->AddClass("tray-capture");
    host.Ui->AddStylesheet(sheet);
    host.Strip->AddClass("prompt-panel-files");
    host.Items->AddClass("prompt-panel-file-items");
    host.Ui->SetLayoutSizeOverride(800, 600);
    host.Ui->SetTextBlendGamma(1.0f);
    UiRgHarness render(host.Device.get());
    for (int frame = 0; frame < 3; ++frame)
    {
        host.Ui->Update(0.016f, true);
        DriveUiRender(*host.Ui, render);
    }
    ASSERT_NEAR(host.Ui->GetRootElement()->GetLayoutWidth(), 800.0f, 0.1f);
    ASSERT_NEAR(host.Ui->GetRootElement()->GetLayoutHeight(), 600.0f, 0.1f);
    const auto pixels = UITesting::RenderUiToBytes(*host.Ui, UI::UITargetSpace::EncodedSrgb());
    ASSERT_EQ(pixels.size(), size_t{800 * 600 * 4});
    const auto lit = std::count_if(pixels.begin(), pixels.end(), [](uint8_t value) { return value != 0; });
    ASSERT_GT(lit, 800 * 600) << "the tray capture must contain rendered color, not only opaque black";
    const auto png = Image::EncodePng(pixels, 800, 600);
    ASSERT_FALSE(png.empty());
    std::filesystem::create_directories(directory);
    std::ofstream capture(std::filesystem::path(directory) / "settled-text-tray.png", std::ios::binary);
    capture.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
    ASSERT_TRUE(capture);
}

// A PNG file of `width` x `height` opaque pixels.
std::vector<uint8_t> CopiedPng(uint32_t width = 4, uint32_t height = 2)
{
    return Image::EncodePng(std::vector<uint8_t>(std::size_t{width} * height * 4, 0xFF), width, height);
}

// The remove button of the first item.
Button* FirstRemoveButton(const UIElement& items)
{
    for (const auto& child : items.GetChildren().front()->GetChildren())
        if (auto* button = dynamic_cast<Button*>(child.get()))
            return button;
    return nullptr;
}

// The file name each item of the strip shows.
std::vector<std::string> ItemNames(const UIElement& items)
{
    std::vector<std::string> names;
    for (const auto& item : items.GetChildren())
        for (const auto& part : item->GetChildren())
            if (const auto* label = dynamic_cast<const Label*>(part.get()))
                names.push_back(label->GetText());
    return names;
}
} // namespace

TEST_F(PromptFileTrayTests, AFileShowsAsLoadingUntilItsReadLands)
{
    TrayHost host;
    if (!host.Ready())
        GTEST_SKIP() << "No device";
    const std::filesystem::path notes = Write("notes.md", "# Notes\n");
    const std::filesystem::path paths[] = {notes, notes, Write("empty.txt", "")};
    host.Tray->Add(paths);

    // Nothing lands before the UI drains the posted reads.
    EXPECT_TRUE(host.Tray->IsLoading());
    EXPECT_TRUE(host.Tray->Files().empty());
    EXPECT_EQ(ItemNames(*host.Items), (std::vector<std::string>{"notes.md", "empty.txt"}));
    EXPECT_TRUE(host.Items->GetChildren().front()->HasClass("prompt-panel-file-item-loading"));
    EXPECT_FALSE(host.Strip->HasClass("hidden"));

    ASSERT_TRUE(host.Settle());
    ASSERT_EQ(host.Tray->Files().size(), 1u);
    EXPECT_EQ(host.Tray->Files()[0].Name, "notes.md");
    EXPECT_EQ(ItemNames(*host.Items), std::vector<std::string>{"notes.md"});
    EXPECT_FALSE(host.Items->GetChildren().front()->HasClass("prompt-panel-file-item-loading"));
    EXPECT_EQ(host.Status, "empty.txt is empty");
    CaptureSettledTray(host);

    host.Tray->Clear();
    EXPECT_TRUE(host.Tray->Files().empty());
    EXPECT_TRUE(host.Items->GetChildren().empty());
    EXPECT_TRUE(host.Strip->HasClass("hidden"));
}

TEST_F(PromptFileTrayTests, FilesPastTheCapAreNotAdded)
{
    TrayHost host;
    if (!host.Ready())
        GTEST_SKIP() << "No device";
    std::vector<std::filesystem::path> paths;
    for (size_t i = 0; i <= PromptFiles::kMaxFiles; ++i)
        paths.push_back(Write("f" + std::to_string(i) + ".txt", "text"));
    host.Tray->Add(paths);
    EXPECT_EQ(host.Status, "");

    ASSERT_TRUE(host.Settle());
    EXPECT_EQ(host.Tray->Files().size(), PromptFiles::kMaxFiles);
    EXPECT_EQ(host.Status, "f20.txt was not added: a prompt carries at most 20 files");
}

TEST_F(PromptFileTrayTests, TheInputPaneTakesDroppedFilesButNotFolders)
{
    PromptFileDropZone zone;
    std::vector<std::filesystem::path> dropped;
    zone.SetOnFilesDropped([&dropped](std::span<const std::filesystem::path> paths)
                           { dropped.assign(paths.begin(), paths.end()); });

    const std::filesystem::path folder = m_Root / "folder";
    std::filesystem::create_directories(folder);
    const std::filesystem::path notes = Write("notes.md", "# Notes\n");

    UI::Interaction::DropRequest request;
    request.payload = UI::Interaction::DragPayload::Create(Editor::AssetPathsDragPayload{{folder}, "folder", true});
    EXPECT_FALSE(zone.CanDrop(request).Allowed);

    request.payload =
        UI::Interaction::DragPayload::Create(Editor::AssetPathsDragPayload{{folder, notes}, "folder + 1", true});
    EXPECT_TRUE(zone.CanDrop(request).Allowed);
    zone.PerformDrop(request);
    EXPECT_EQ(dropped, std::vector<std::filesystem::path>{notes});
}

TEST_F(PromptFileTrayTests, TheAttachButtonShowsWhetherADragCanDrop)
{
    PromptFileDropZone zone;
    UIElement attach;
    zone.SetFeedbackElement(&attach);

    UI::Interaction::DropPreviewState state;
    state.Visible = true;
    state.Allowed = true;
    zone.SetDropPreview(state);
    EXPECT_TRUE(attach.HasClass("prompt-panel-drop-allowed-icon"));
    EXPECT_FALSE(attach.HasClass("prompt-panel-drop-invalid-icon"));
    EXPECT_TRUE(zone.HasClass("prompt-panel-drop-active"));

    state.Allowed = false;
    zone.SetDropPreview(state);
    EXPECT_FALSE(attach.HasClass("prompt-panel-drop-allowed-icon"));
    EXPECT_TRUE(attach.HasClass("prompt-panel-drop-invalid-icon"));
    EXPECT_FALSE(zone.HasClass("prompt-panel-drop-active"));

    zone.SetDropPreview({});
    EXPECT_FALSE(attach.HasClass("prompt-panel-drop-invalid-icon"));
}

TEST_F(PromptFileTrayTests, TheRefusalsOfOneAddAreJoinedInInputOrder)
{
    TrayHost host;
    if (!host.Device) GTEST_SKIP() << "No Vulkan device";
    ASSERT_TRUE(host.Ready()) << "staged package must initialize";
    const std::filesystem::path paths[] = {Write("a.txt", ""), Write("notes.md", "# Notes\n"),
        Write("b.bin", std::string("\x7F" "ELF\0\0\x01", 7))};
    host.Tray->Add(paths);
    ASSERT_TRUE(host.Settle());
    EXPECT_EQ(host.Status, "a.txt is empty; b.bin is not text or an image (PNG, JPEG, GIF or WebP), so it cannot be sent");
    EXPECT_EQ(ItemNames(*host.Items), std::vector<std::string>{"notes.md"});
}

TEST_F(PromptFileTrayTests, RemovingAnAuthoredChipIsDeferredAndKeepsTheOtherFile)
{
    TrayHost host;
    if (!host.Device) GTEST_SKIP() << "No Vulkan device";
    ASSERT_TRUE(host.Ready()) << "staged package must initialize";
    const std::filesystem::path paths[] = {Write("a.txt", "first"), Write("b.txt", "second")};
    host.Tray->Add(paths);
    ASSERT_TRUE(host.Settle());
    ASSERT_EQ(host.Items->GetChildren().size(), 2u);
    Button* remove = nullptr;
    for (const auto& child : host.Items->GetChildren().front()->GetChildren())
        if (auto* button = dynamic_cast<Button*>(child.get())) remove = button;
    ASSERT_NE(remove, nullptr);
    EXPECT_TRUE(remove->HasClass("prompt-panel-file-remove"));
    EXPECT_FALSE(remove->IsFocusable());
    UIEvent click{kEventButtonClick};
    remove->DispatchEvent(click);
    EXPECT_EQ(host.Items->GetChildren().size(), 2u) << "the button must survive its own dispatch";
    host.Ui->DrainDeferredActionsOnce();
    ASSERT_EQ(host.Tray->Files().size(), 1u);
    EXPECT_EQ(host.Tray->Files().front().Name, "b.txt");
    EXPECT_EQ(ItemNames(*host.Items), std::vector<std::string>{"b.txt"});
}

// An image pasted from the clipboard joins the tray as a picked image does: named for the paste and
// read from the PNG file the paste saves.
TEST_F(PromptFileTrayTests, APastedImageJoinsTheTrayWithItsNameAndItsFile)
{
    TrayHost host;
    if (!host.Device) GTEST_SKIP() << "No Vulkan device";
    ASSERT_TRUE(host.Ready()) << "staged package must initialize";
    const std::vector<uint8_t> png = CopiedPng();
    host.CopyPng(png);

    ASSERT_TRUE(host.Tray->PasteImage());
    EXPECT_EQ(host.ClipboardLimit, PromptFiles::kMaxClipboardImageBytes);
    EXPECT_EQ(ItemNames(*host.Items), std::vector<std::string>{"Pasted image 1.png"});
    ASSERT_TRUE(host.Settle());

    const std::vector<PromptFile> files = host.Tray->Files();
    ASSERT_EQ(files.size(), 1u);
    EXPECT_EQ(files[0].Name, "Pasted image 1.png");
    EXPECT_EQ(files[0].Kind, PromptFileKind::Image);
    EXPECT_EQ(files[0].MediaType, "image/png");
    EXPECT_EQ(files[0].Bytes, std::string(png.begin(), png.end())) << "a PNG is sent as it was copied";
    EXPECT_TRUE(std::filesystem::exists(files[0].Path));
    EXPECT_EQ(files[0].Path.parent_path().parent_path(), host.PasteFolder());
    EXPECT_TRUE(host.Status.empty()) << host.Status;

    ASSERT_TRUE(host.Tray->PasteImage());
    ASSERT_TRUE(host.Settle());
    ASSERT_EQ(host.Tray->Files().size(), 2u);
    EXPECT_EQ(host.Tray->Files()[1].Name, "Pasted image 2.png") << "each paste is a new image";
}

// With no image on the clipboard a paste adds nothing and gives the key back to the text area. A
// clipboard image that cannot join the prompt adds nothing and says why, with the fix.
TEST_F(PromptFileTrayTests, APasteWithNoImageAddsNothingAndARefusedImageSaysWhy)
{
    TrayHost host;
    if (!host.Device) GTEST_SKIP() << "No Vulkan device";
    ASSERT_TRUE(host.Ready()) << "staged package must initialize";
    EXPECT_FALSE(host.Tray->PasteImage()) << "the paste stays the text area's";
    EXPECT_TRUE(host.Items->GetChildren().empty());
    EXPECT_TRUE(host.Status.empty()) << host.Status;

    host.Clipboard = {Platform::ClipboardImageStatus::NotSupported, {}};
    EXPECT_TRUE(host.Tray->PasteImage());
    EXPECT_NE(host.Status.find("pastes images only on Windows and macOS. Save the image as a file"), std::string::npos)
        << host.Status;

    host.Clipboard = {Platform::ClipboardImageStatus::TooLarge, {}};
    EXPECT_TRUE(host.Tray->PasteImage());
    EXPECT_NE(host.Status.find("larger than 256 MB, the most a paste reads. Copy a smaller image"), std::string::npos)
        << host.Status;

    host.Clipboard = {Platform::ClipboardImageStatus::Unreadable, {}};
    EXPECT_TRUE(host.Tray->PasteImage());
    EXPECT_NE(host.Status.find("in a form the editor does not read"), std::string::npos) << host.Status;
    EXPECT_TRUE(host.Items->GetChildren().empty());

    host.CopyPng({0x89, 'P', 'N', 'G'});
    ASSERT_TRUE(host.Tray->PasteImage());
    ASSERT_TRUE(host.Settle());
    EXPECT_TRUE(host.Items->GetChildren().empty()) << "an image that does not read leaves the tray";
    EXPECT_NE(host.Status.find("The image on the clipboard could not be read"), std::string::npos) << host.Status;
    EXPECT_EQ(host.PastedFiles(), 0u) << "a refused paste leaves no file";
}

TEST_F(PromptFileTrayTests, APasteIntoAFullPromptIsRefusedByTheFileLimit)
{
    TrayHost host;
    if (!host.Device) GTEST_SKIP() << "No Vulkan device";
    ASSERT_TRUE(host.Ready()) << "staged package must initialize";
    std::vector<std::filesystem::path> paths;
    for (size_t i = 0; i < PromptFiles::kMaxFiles; ++i)
        paths.push_back(Write("f" + std::to_string(i) + ".txt", "text"));
    host.Tray->Add(paths);
    ASSERT_TRUE(host.Settle());
    host.CopyPng(CopiedPng());

    EXPECT_TRUE(host.Tray->PasteImage());
    EXPECT_EQ(host.Items->GetChildren().size(), PromptFiles::kMaxFiles);
    EXPECT_EQ(host.Status, "Pasted image 1.png was not added: a prompt carries at most 20 files");
    EXPECT_EQ(host.PastedFiles(), 0u);
}

// The file of a pasted image is the tray's own: it goes when its item goes or the tray goes. A sent
// prompt keeps it, because Codex reads the image from that path after the send.
TEST_F(PromptFileTrayTests, RemovingAPastedImageDeletesItsFileAndSendingKeepsIt)
{
    TrayHost host;
    if (!host.Device) GTEST_SKIP() << "No Vulkan device";
    ASSERT_TRUE(host.Ready()) << "staged package must initialize";
    host.CopyPng(CopiedPng());
    ASSERT_TRUE(host.Tray->PasteImage());
    ASSERT_TRUE(host.Tray->PasteImage());
    ASSERT_TRUE(host.Settle());
    ASSERT_EQ(host.PastedFiles(), 2u);

    Button* remove = FirstRemoveButton(*host.Items);
    ASSERT_NE(remove, nullptr);
    UIEvent click{kEventButtonClick};
    remove->DispatchEvent(click);
    host.Ui->DrainDeferredActionsOnce();
    ASSERT_EQ(host.Tray->Files().size(), 1u);
    EXPECT_EQ(host.Tray->Files()[0].Name, "Pasted image 2.png");
    EXPECT_EQ(host.PastedFiles(), 1u);

    host.Tray->Clear();
    EXPECT_EQ(host.PastedFiles(), 1u) << "a sent image stays for Codex to read";
    host.Tray.reset();
    EXPECT_EQ(host.PastedFiles(), 0u);
}

// The prompt's paste shortcut pastes text as any text area does; only a paste while the clipboard
// holds no text reaches the hook that adds the clipboard's image.
TEST_F(PromptFileTrayTests, APasteOfTextStaysTextAndAPasteWithoutTextGoesToTheHook)
{
    TrayHost host;
    if (!host.Device) GTEST_SKIP() << "No Vulkan device";
    ASSERT_TRUE(host.Ready()) << "staged package must initialize";
    auto area = std::make_unique<PromptTextArea>();
    PromptTextArea* input = area.get();
    host.Ui->GetRootElement()->AddChild(std::move(area));
    int hooked = 0;
    input->SetOnPasteWithoutText([&hooked]() { return ++hooked > 0; });
    host.Ui->Update(0.0f, /*interactive=*/false);
    host.Ui->FocusElement(input);

    host.HeadlessPlatform.SetClipboardText("north road");
    host.Ui->OnKey(Input::kKeyCode_V, 1, Input::kModControl);
    EXPECT_EQ(input->GetValue(), "north road");
    EXPECT_EQ(hooked, 0) << "a paste of text is the text area's";

    host.HeadlessPlatform.SetClipboardText("");
    host.Ui->OnKey(Input::kKeyCode_V, 1, Input::kModControl);
    EXPECT_EQ(hooked, 1);
    EXPECT_EQ(input->GetValue(), "north road");
}
