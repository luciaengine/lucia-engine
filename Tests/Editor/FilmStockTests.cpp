#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Assets/CubeLutAsset.h"
#include "Assets/Packages/PackageManifest.h"
#include "Components/Rendering/PostProcessEffects/FilmSimulationEffect.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "InspectorRegistry.h"
#include "Inspectors/PostProcessEffects/FilmSimulationEffectInspector.h"
#include "UI/Controls/Dropdown.h"
#include "UIElementSearch.h"
#include "UndoRedo/UndoRedoService.h"

#include <array>
#include <filesystem>
#include <string>

#include <gtest/gtest.h>

using namespace GameEngine;

namespace
{
using Film = Components::FilmSimulationEffect;

class FilmStockTests : public testing::Test
{
protected:
    void SetUp() override
    {
        auto& engine = EngineCore::GetInstance();
        if (!engine.IsInitialized())
        {
            ApplicationConfig config{};
            config.AssetDirectory = ".";
            config.WorkspaceDirectory = ".";
            config.EnableEditor = true;
            ASSERT_TRUE(engine.Initialize(config));
        }
        m_Registry = &engine.GetAssetManager().GetRegistry();
        RegisterFilmSimulationEffectInspector();
        Film film{};
        film.GrainSize = 1.75f;
        film.GateMask = Components::FilmGateMask::Anamorphic239;
        m_Context.Entity = m_World.Create(film).GetHandle();
        m_Context.Parent = &m_Root;
        m_Context.World = &m_World;
        m_Context.Undo = &m_Undo;
    }

    void TearDown() override
    {
        for (const auto& guid : m_Registered)
            m_Registry->UnregisterAsset(guid);
    }

    GUID AddLutAtRoot(const std::filesystem::path& root, const std::string& name, const char* folder = "Film Stocks")
    {
        AssetMetadata meta{};
        meta.Guid = GUID::Generate();
        meta.Name = name;
        meta.Type = AssetType::CubeLut;
        meta.Extension = ".cube";
        meta.Path = root / folder / (name + ".cube");
        EXPECT_TRUE(m_Registry->RegisterAssetMetadata(meta));
        m_Registered.push_back(meta.Guid);
        return meta.Guid;
    }

    GUID AddLut(const std::string& name, const char* folder = "Film Stocks")
    {
        return AddLutAtRoot(m_Registry->GetAssetRoot(), name, folder);
    }

    void Rebuild()
    {
        m_Root.RemoveAllChildren();
        const auto* inspector = InspectorRegistry::Get().TryGetComponentInspector(ECS::GetComponentTypeId<Film>());
        ASSERT_NE(inspector, nullptr);
        (*inspector)(m_Context);
    }

    Dropdown* FindRow(const char* label)
    {
        for (const auto& row : m_Root.GetChildren())
            if (EditorTesting::FindLabel(*row, label))
                return EditorTesting::FindFirst<Dropdown>(*row);
        return nullptr;
    }

    const Film& ReadFilm() { return *m_World.GetComponent<Film>(m_Context.Entity); }

    AssetRegistry* m_Registry = nullptr;
    Vector<GUID> m_Registered;
    ECS::World m_World;
    Editor::UndoRedoService m_Undo;
    UIElement m_Root;
    InspectorContext m_Context{};
};
} // namespace

TEST(FilmStockExamples, EveryStockAndProcessLoadsAsADisplayLut)
{
    const auto packageDir = std::filesystem::path(GE_REPO_SOURCE_DIR) / "Packages" / "film-stocks";
    PackageManifest manifest{};
    std::string error;
    ASSERT_TRUE(TryLoadPackageManifest(packageDir / "package.json", manifest, error)) << error;
    EXPECT_EQ(manifest.Name, "film-stocks");
    EXPECT_FALSE(manifest.EnabledByDefault);
    EXPECT_EQ(manifest.Dependencies.count("film-simulation"), 1u);
    EXPECT_TRUE(std::filesystem::exists(packageDir / "Licenses" / "SPEKTRAFILM_LICENSE.txt"));
    EXPECT_TRUE(std::filesystem::exists(packageDir / "Licenses" / "CHANGELOG.txt"));
    EXPECT_TRUE(std::filesystem::exists(packageDir / "Assets" / ".assetmanifest"));

    const auto folder = packageDir / "Assets" / "Film Stocks";
    constexpr std::array kStocks{"Vision3 50D", "Vision3 250D", "Vision3 500T", "Portra 400", "Tri-X 400 B&W",
                                 "Eterna 250D", "Eterna 500T"};
    constexpr std::array kProcesses{"Lab Scan", "Print 2383", "RA-4 Endura", "Push +2", "Bleach Bypass",
                                    "Silver B&W", "Print 3513"};
    for (const auto* stock : kStocks)
    {
        for (const auto* process : kProcesses)
        {
            const String name = String(stock) + " + " + process;
            SCOPED_TRACE(name);
            CubeLutAsset lut(GUID::Generate(), folder / (name + ".cube"));
            ASSERT_TRUE(lut.Load());
            EXPECT_EQ(lut.GetHeader().Title, "sRGB " + name);
            EXPECT_EQ(lut.GetHeader().Size3D, 17u);
            EXPECT_EQ(lut.GetProposal().InputEncoding, Rendering::CubeLutInputEncoding::Rec709SRGB);
        }
    }
}

TEST_F(FilmStockTests, StockAndProcessKeepTheOtherControlsAndUndoIndependently)
{
    AddLut("A different look + Scan", "Other");
    AddLut("A standalone grade");
    const auto nightPush = AddLut("Night + Push +2");
    const auto dayPush = AddLut("Day + Push +2");
    AddLut("Day + Bleach");
    const auto day = AddLut("Day + Lab Scan");

    Rebuild();
    auto* stocks = FindRow("Film Stock");
    ASSERT_NE(stocks, nullptr);
    EXPECT_EQ(stocks->GetSelectedLabel(), "Original");
    EXPECT_EQ(FindRow("Process"), nullptr);
    stocks->SetSelectedValue(day.ToString());
    EXPECT_EQ(ReadFilm().FilmStock.ToGuid(), day);

    Rebuild();
    auto* process = FindRow("Process");
    ASSERT_NE(process, nullptr);
    EXPECT_EQ(process->GetSelectedLabel(), "Lab Scan");
    process->SetSelectedValue(dayPush.ToString());
    EXPECT_EQ(process->GetSelectedLabel(), "Push +2");
    EXPECT_EQ(ReadFilm().FilmStock.ToGuid(), dayPush);

    Rebuild();
    stocks = FindRow("Film Stock");
    ASSERT_NE(stocks, nullptr);
    stocks->SetSelectedValue(nightPush.ToString());
    EXPECT_EQ(ReadFilm().FilmStock.ToGuid(), nightPush);
    EXPECT_FLOAT_EQ(ReadFilm().GrainSize, 1.75f);
    EXPECT_EQ(ReadFilm().GateMask, Components::FilmGateMask::Anamorphic239);
    m_Undo.Undo();
    EXPECT_EQ(ReadFilm().FilmStock.ToGuid(), dayPush);
    m_Undo.Undo();
    EXPECT_EQ(ReadFilm().FilmStock.ToGuid(), day);
    m_Undo.Redo();
    EXPECT_EQ(ReadFilm().FilmStock.ToGuid(), dayPush);

    Rebuild();
    stocks = FindRow("Film Stock");
    ASSERT_NE(stocks, nullptr);
    stocks->SetSelectedIndex(0);
    EXPECT_TRUE(ReadFilm().FilmStock.IsNull());
    EXPECT_FLOAT_EQ(ReadFilm().GrainSize, 1.75f);
}

TEST_F(FilmStockTests, ThePickerKeepsTheProcessWhenAvailableAndFallsBackToLabScan)
{
    const auto day = AddLut("Day + Lab Scan");
    AddLut("Day + Bleach");
    const auto night = AddLut("Night + Push +2");
    const auto twilight = AddLut("Twilight + Push +2");
    AddLut("Twilight + Lab Scan");
    auto film = ReadFilm();
    film.FilmStock.Set(night);
    film.StockIntensity = 0.4f;
    m_World.AddComponentImmediate(m_Context.Entity, film);

    Rebuild();
    auto* stocks = FindRow("Film Stock");
    ASSERT_NE(stocks, nullptr);
    stocks->SetSelectedValue(twilight.ToString());
    EXPECT_EQ(ReadFilm().FilmStock.ToGuid(), twilight);
    Rebuild();
    stocks = FindRow("Film Stock");
    ASSERT_NE(stocks, nullptr);
    stocks->SetSelectedValue(day.ToString());
    EXPECT_EQ(ReadFilm().FilmStock.ToGuid(), day);
    EXPECT_FLOAT_EQ(ReadFilm().StockIntensity, 0.4f);
}

TEST_F(FilmStockTests, MissingStockStaysAssignedUntilTheUserChoosesOriginal)
{
    const GUID missing = GUID::Generate();
    auto film = ReadFilm();
    film.FilmStock.Set(missing);
    m_World.AddComponentImmediate(m_Context.Entity, film);
    Rebuild();
    auto* stocks = FindRow("Film Stock");
    ASSERT_NE(stocks, nullptr);
    EXPECT_EQ(stocks->GetSelectedLabel(), "Missing stock");
    EXPECT_EQ(ReadFilm().FilmStock.ToGuid(), missing);
    stocks->SetSelectedIndex(0);
    EXPECT_TRUE(ReadFilm().FilmStock.IsNull());
    m_Undo.Undo();
    EXPECT_EQ(ReadFilm().FilmStock.ToGuid(), missing);
}

TEST_F(FilmStockTests, PickerDiscoversStocksFromMountedPackageAndPrefersProjectOverrides)
{
    const auto pkgRoot =
        std::filesystem::temp_directory_path() / ("ge_film_stocks_pkg_" + GUID::Generate().ToString());
    std::filesystem::create_directories(pkgRoot / "Film Stocks");

    AssetSourceDesc pkgSource{};
    pkgSource.Alias = "film-stocks-test";
    pkgSource.Root = pkgRoot;
    pkgSource.Priority = 50;
    pkgSource.DerivedIdentity = true;
    pkgSource.IsReadOnly = true;
    pkgSource.RequiresScan = false;
    pkgSource.RegisterFileWatcher = false;
    ASSERT_TRUE(m_Registry->RegisterSource(pkgSource));

    const std::string tag = GUID::Generate().ToString().substr(0, 8);
    const std::string stockA = "MountedStockA_" + tag;
    const std::string stockB = "MountedStockB_" + tag;
    const GUID pkgStockA = AddLutAtRoot(pkgRoot, stockA + " + Lab Scan");
    const GUID pkgStockB = AddLutAtRoot(pkgRoot, stockB + " + Print 2383");

    Rebuild();
    auto* stocks = FindRow("Film Stock");
    ASSERT_NE(stocks, nullptr);
    EXPECT_TRUE(stocks->IsEnabled());
    stocks->SetSelectedValue(pkgStockB.ToString());
    EXPECT_EQ(ReadFilm().FilmStock.ToGuid(), pkgStockB);
    stocks->SetSelectedValue(pkgStockA.ToString());
    EXPECT_EQ(ReadFilm().FilmStock.ToGuid(), pkgStockA);

    const GUID projStockA = AddLut(stockA + " + Lab Scan");
    Rebuild();
    stocks = FindRow("Film Stock");
    ASSERT_NE(stocks, nullptr);
    stocks->SetSelectedValue(projStockA.ToString());
    EXPECT_EQ(ReadFilm().FilmStock.ToGuid(), projStockA);
    EXPECT_EQ(stocks->GetSelectedLabel(), stockA);

    Rebuild();
    stocks = FindRow("Film Stock");
    ASSERT_NE(stocks, nullptr);
    stocks->SetSelectedValue(pkgStockA.ToString());
    EXPECT_EQ(ReadFilm().FilmStock.ToGuid(), projStockA);

    m_Registry->UnregisterSource(pkgSource.Alias);
    std::error_code ec;
    std::filesystem::remove_all(pkgRoot, ec);
}
