// Package Manager preview styling, layout geometry, and bundled screenshot framing:
// - The detail screenshot covers its 16:10 frame via CSS (no inline Contain override),
//   while package icons keep Contain sizing.
// - At both wide (>480 px detail pane) and narrow (<480 px detail pane) layouts, the
//   detail screenshot box holds an exact 16:10 aspect ratio (clamped to 480x300 at wide widths).
// - Every bundled package's screenshot (raster or SVG) matches the 16:10 frame aspect ratio.

#include "Panels/PackageManagerPanel.h"

#include "Editor/Settings/AssetPreviewSettings.h"
#include "Image/ImageHeader.h"
#include "InspectorLayoutFixture.h"
#include "Types/StringId.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/TextField.h"
#include "UI/Controls/Toggle.h"
#include "UI/ResolvedStyle.h"
#include "UI/StyleProperties.h"
#include "UI/UIElement.h"
#include "UI/UIManager.h"
#include "UI/UIStyle.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace GameEngine::Editor
{

// Leaf-dep hooks for PackageManagerPanel in EditorTests: the real AssetPreviewSettings.cpp
// reaches ModelThumbnailHandler, which this test target does not compile.
bool GetPackagePreviewsEnabled()
{
    return true;
}

Event<>& PackagePreviewsChanged()
{
    static Event<> changed;
    return changed;
}

} // namespace GameEngine::Editor

namespace
{

using GameEngine::BackgroundRepeat;
using GameEngine::BackgroundSizeMode;
using GameEngine::PackageManagerActions;
using GameEngine::PackageManagerEntry;
using GameEngine::PackageManagerPanel;
using GameEngine::PackageManagerSnapshot;
using GameEngine::UIElement;
using GameEngine::operator""_sid;

constexpr float kFrameSeconds = 1.0f / 60.0f;
constexpr float kMaxScreenshotWidthPx = 480.0f;
constexpr float kMaxScreenshotHeightPx = 300.0f;
constexpr float kLayoutTolerancePx = 1.0f;
constexpr double kTargetAspectRatio = 16.0 / 10.0;
constexpr double kMaxAspectRatioDelta = 0.01;
constexpr double kMaxLayoutAspectDelta = 0.02;

constexpr std::array<std::string_view, 5> kEditorSheets = {{
    "Assets/UI/theme/tokens.css",
    "Assets/UI/theme/core.css",
    "Assets/UI/theme/widgets.css",
    GE_UI_MODULE_SOURCE_DIR "/Assets/UI/controls/ScrollView.css",
    "Assets/UI/panels/PackageManagerPanel.css",
}};

std::string LowercaseExtension(const std::filesystem::path& path)
{
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return ext;
}

bool ReadSvgViewBoxSize(const std::filesystem::path& path, double& outWidth, double& outHeight)
{
    std::ifstream file(path);
    if (!file)
        return false;
    std::ostringstream ss;
    ss << file.rdbuf();
    const std::string content = ss.str();
    const size_t keyPos = content.find("viewBox=\"");
    if (keyPos == std::string::npos)
        return false;
    const size_t start = keyPos + 9;
    const size_t end = content.find('"', start);
    if (end == std::string::npos)
        return false;
    std::istringstream vals(content.substr(start, end - start));
    double minX = 0.0;
    double minY = 0.0;
    if (!(vals >> minX >> minY >> outWidth >> outHeight))
        return false;
    return outWidth > 0.0 && outHeight > 0.0;
}

TEST(PackageManagerPreviewTests, AddUsesSelectedThreeJsModeAndKeepsInputOnImportFailure)
{
    using namespace GameEngine;
    PackageManagerPanel panel;
    PackageManagerActions actions;
    std::vector<PackageImportMode> submitted;
    const std::string url = "https://github.com/example/water";
    actions.ImportThreeExample = [&submitted, &url](const std::string& value, PackageImportMode mode,
                                                    PackageManagerActions::ImportCompleted completed) {
        EXPECT_EQ(value, url);
        submitted.push_back(mode);
        completed({}, "Unsupported entry");
    };
    panel.SetDataSource([] { return PackageManagerSnapshot{}; }, std::move(actions));
    auto* field = dynamic_cast<TextField*>(panel.FindById("PackageAddField"_sid));
    auto* mode = dynamic_cast<Dropdown*>(panel.FindById("PackageImportMode"_sid));
    auto* add = dynamic_cast<Button*>(panel.FindById("PackageAddButton"_sid));
    ASSERT_TRUE(field && mode && add);
    field->SetValue(url);
    for (const int index : {1, 2})
    {
        mode->SetSelectedIndex(index);
        add->TriggerClick();
        EXPECT_EQ(field->GetValue(), url);
    }
    EXPECT_EQ(submitted, (std::vector{PackageImportMode::NativeLucia, PackageImportMode::KeepThreeJs}));
}

TEST(PackageManagerPreviewTests, DetailScreenshotCoversItsSixteenByTenFrameAtWideAndNarrowWidths)
{
    SharedDeviceReleaseRetirement releaseRetirement;
    GameEngine::Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "no headless Vulkan device";

    auto ui = std::make_unique<GameEngine::UIManager>(device);
    ui->SetLayoutSizeOverride(1280, 720);

    std::string diagnostic;
    ASSERT_TRUE(InspectorLayoutTesting::AddEditorSheets(*ui, kEditorSheets, diagnostic)) << diagnostic;

    auto root = std::make_unique<UIElement>();
    root->AddClass("dock-root");
    auto panelOwned = std::make_unique<PackageManagerPanel>();
    PackageManagerPanel* panel = panelOwned.get();
    root->AddChild(std::move(panelOwned));
    ui->SetRoot(std::move(root));

    PackageManagerEntry entry{};
    entry.Name = "editroom";
    entry.DisplayName = "Editroom";
    entry.Description = "Video editor package";
    entry.Version = "1.0.0";
    entry.IconPath = "Icons/box.svg";
    entry.ScreenshotPath = "Packages/editroom/Preview/screenshot.jpg";
    entry.SourceKind = "engine";
    entry.Enabled = true;
    entry.Mounted = true;

    panel->SetDataSource(
        [entry]() {
            PackageManagerSnapshot snapshot{};
            snapshot.Entries.push_back(entry);
            return snapshot;
        },
        PackageManagerActions{});

    auto settle = [&ui](int frames) {
        for (int i = 0; i < frames; ++i)
            ui->Update(kFrameSeconds, /*interactive=*/true);
    };
    settle(4);

    UIElement* row = panel->FindById("pkg-row-editroom"_sid);
    ASSERT_NE(row, nullptr) << "PackageManagerPanel did not bind pkg-row-editroom";
    const float clickX = row->GetLayoutX() + row->GetLayoutWidth() * 0.5f;
    const float clickY = row->GetLayoutY() + row->GetLayoutHeight() * 0.5f;
    ui->OnMouseMove(clickX, clickY);
    settle(1);
    ui->OnMouseButton(0, true);
    settle(1);
    ui->OnMouseButton(0, false);
    settle(4);

    UIElement* screenshot = panel->FindById("PackageDetailScreenshot"_sid);
    ASSERT_NE(screenshot, nullptr) << "Selecting the package row did not build PackageDetailScreenshot";
    EXPECT_FALSE(screenshot->Style().Has(GameEngine::Style::BackgroundSize.id))
        << "PackageManagerPanel must let PackageManagerPanel.css own .pkg-screenshot background-size";

    const auto& screenshotBg = screenshot->GetResolvedStyle().Visual.BackgroundImage;
    EXPECT_TRUE(screenshotBg.HasImage);
    EXPECT_EQ(screenshotBg.Source.Value, entry.ScreenshotPath);
    EXPECT_EQ(screenshotBg.SizeMode, BackgroundSizeMode::Cover);
    EXPECT_EQ(screenshotBg.Repeat, BackgroundRepeat::NoRepeat);
    EXPECT_FLOAT_EQ(screenshotBg.PosX, 50.0f);
    EXPECT_FLOAT_EQ(screenshotBg.PosY, 50.0f);

    // Wide layout: detail pane exceeds 480 px, so max-width and max-height clamp the box to 480x300.
    EXPECT_NEAR(screenshot->GetLayoutWidth(), kMaxScreenshotWidthPx, kLayoutTolerancePx);
    EXPECT_NEAR(screenshot->GetLayoutHeight(), kMaxScreenshotHeightPx, kLayoutTolerancePx);

    // Narrow layout: detail pane is narrower than 480 px; aspect-ratio keeps the box 16:10.
    ui->SetLayoutSizeOverride(640, 640);
    settle(4);
    const float narrowW = screenshot->GetLayoutWidth();
    const float narrowH = screenshot->GetLayoutHeight();
    EXPECT_GT(narrowW, 100.0f);
    EXPECT_LT(narrowW, kMaxScreenshotWidthPx);
    ASSERT_GT(narrowH, 0.0f);
    EXPECT_NEAR(static_cast<double>(narrowW) / static_cast<double>(narrowH), kTargetAspectRatio,
                kMaxLayoutAspectDelta);

    UIElement* detailIcon = panel->FindById("PackageDetailIcon"_sid);
    ASSERT_NE(detailIcon, nullptr);
    EXPECT_EQ(detailIcon->GetResolvedStyle().Visual.BackgroundImage.SizeMode, BackgroundSizeMode::Contain);
}

TEST(PackageManagerPreviewTests, BundledScreenshotsMatchSixteenByTenFrame)
{
    const std::filesystem::path packagesRoot = std::filesystem::path(GE_REPO_SOURCE_DIR) / "Packages";
    ASSERT_TRUE(std::filesystem::is_directory(packagesRoot)) << "missing Packages directory: " << packagesRoot;

    int rasterChecked = 0;
    int svgChecked = 0;
    for (const auto& dirEntry : std::filesystem::directory_iterator(packagesRoot))
    {
        if (!dirEntry.is_directory())
            continue;
        const std::filesystem::path manifestPath = dirEntry.path() / "package.json";
        if (!std::filesystem::is_regular_file(manifestPath))
            continue;

        std::ifstream manifestStream(manifestPath);
        ASSERT_TRUE(manifestStream.is_open()) << manifestPath;
        const nlohmann::json manifest = nlohmann::json::parse(manifestStream);
        if (!manifest.contains("screenshot") || !manifest["screenshot"].is_string())
            continue;
        const std::string relScreenshot = manifest["screenshot"].get<std::string>();
        if (relScreenshot.empty())
            continue;

        const std::filesystem::path imagePath = dirEntry.path() / relScreenshot;
        ASSERT_TRUE(std::filesystem::is_regular_file(imagePath)) << "missing screenshot: " << imagePath;

        const std::string pkgName = dirEntry.path().filename().string();
        const std::string ext = LowercaseExtension(imagePath);
        if (ext == ".svg")
        {
            double width = 0.0;
            double height = 0.0;
            ASSERT_TRUE(ReadSvgViewBoxSize(imagePath, width, height)) << "missing SVG viewBox for " << imagePath;
            const double aspect = width / height;
            EXPECT_NEAR(aspect, kTargetAspectRatio, kMaxAspectRatioDelta)
                << pkgName << " SVG artwork (" << width << "x" << height
                << ") must match the 16:10 Package Manager preview frame";
            ++svgChecked;
            continue;
        }

        const GameEngine::Image::ImageHeader header = GameEngine::Image::ReadImageHeader(imagePath);
        ASSERT_TRUE(header.Valid) << "could not read raster dimensions for " << imagePath;

        const double aspect = static_cast<double>(header.Width) / static_cast<double>(header.Height);
        EXPECT_NEAR(aspect, kTargetAspectRatio, kMaxAspectRatioDelta)
            << pkgName << " screenshot (" << header.Width << "x" << header.Height
            << ") must match the 16:10 Package Manager preview frame";
        ++rasterChecked;
    }

    EXPECT_GE(rasterChecked, 5);
    EXPECT_GE(svgChecked, 14);
}

TEST(PackageManagerPreviewTests, ToggleAppliesLiveWithoutReopenBadgeExceptLoadedRuntimeCpp)
{
    using namespace GameEngine;
    SharedDeviceReleaseRetirement releaseRetirement;
    GameEngine::Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "no headless Vulkan device";

    auto ui = std::make_unique<GameEngine::UIManager>(device);
    ui->SetLayoutSizeOverride(960, 640);

    std::string diagnostic;
    ASSERT_TRUE(InspectorLayoutTesting::AddEditorSheets(*ui, kEditorSheets, diagnostic)) << diagnostic;

    PackageManagerSnapshot snapshot;
    PackageManagerEntry liveEntry;
    liveEntry.Name = "allweather";
    liveEntry.Version = "0.1.0";
    liveEntry.SourceKind = "engine";
    liveEntry.Enabled = true;
    liveEntry.Mounted = true;
    PackageManagerEntry runtimeEntry;
    runtimeEntry.Name = "foil";
    runtimeEntry.Version = "0.1.0";
    runtimeEntry.SourceKind = "engine";
    runtimeEntry.Enabled = true;
    runtimeEntry.Mounted = true;
    snapshot.Entries.push_back(liveEntry);
    snapshot.Entries.push_back(runtimeEntry);

    auto root = std::make_unique<UIElement>();
    root->AddClass("dock-root");
    auto panelOwned = std::make_unique<PackageManagerPanel>();
    PackageManagerPanel* panel = panelOwned.get();
    root->AddChild(std::move(panelOwned));
    ui->SetRoot(std::move(root));

    PackageManagerActions actions;
    actions.Toggle = [&snapshot](const std::vector<std::string>& names, bool disable, std::string&) {
        for (const std::string& name : names)
        {
            for (PackageManagerEntry& e : snapshot.Entries)
            {
                if (e.Name != name)
                    continue;
                e.Enabled = !disable;
                if (name == "allweather")
                    e.Mounted = !disable; // applied live
                else if (name == "foil" && disable)
                    e.Mounted = true; // loaded runtime C++ stays mapped until reopen
            }
        }
        return true;
    };
    panel->SetDataSource([&snapshot] { return snapshot; }, std::move(actions));

    auto settle = [&ui](int frames) {
        for (int i = 0; i < frames; ++i)
            ui->Update(kFrameSeconds, /*interactive=*/true);
    };
    settle(4);

    const auto hasClass = [](UIElement* root, const std::string& cls) -> bool {
        std::vector<UIElement*> stack{root};
        while (!stack.empty())
        {
            UIElement* cur = stack.back();
            stack.pop_back();
            if (!cur)
                continue;
            if (cur->HasClass(cls))
                return true;
            for (const auto& child : cur->GetChildren())
                stack.push_back(child.get());
        }
        return false;
    };

    auto* liveToggle = dynamic_cast<Toggle*>(panel->FindById("pkg-toggle-allweather"_sid));
    ASSERT_NE(liveToggle, nullptr);
    liveToggle->SetValue(false);
    settle(4);

    auto* liveRow = panel->FindById("pkg-row-allweather"_sid);
    ASSERT_NE(liveRow, nullptr);
    EXPECT_FALSE(hasClass(liveRow, "drift"));

    auto* status = dynamic_cast<Label*>(panel->FindById("PackageManagerActionStatus"_sid));
    if (status)
        EXPECT_EQ(status->GetText(), "Disabled 'allweather'.");

    auto* runtimeToggle = dynamic_cast<Toggle*>(panel->FindById("pkg-toggle-foil"_sid));
    ASSERT_NE(runtimeToggle, nullptr);
    runtimeToggle->SetValue(false);
    settle(4);

    auto* runtimeRow = panel->FindById("pkg-row-foil"_sid);
    ASSERT_NE(runtimeRow, nullptr);
    EXPECT_TRUE(hasClass(runtimeRow, "drift"));
}

} // namespace
