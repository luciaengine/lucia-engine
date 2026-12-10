// The inline reload path (AssetManager::CheckForReloads -> Asset::Reload, used
// by every type that does not decode off-thread). An empty read is a save in
// progress, so it must reach consumers as nothing at all; a rejected decode is
// a real failure and must still reach them as AssetLoadFailed.

#include <gtest/gtest.h>

#include "AssetCore/AssetEvents.h"
#include "AssetCore/AssetReloadInvalidator.h"
#include "Assets/AssetManager.h"
#include "Assets/FileWatchingService.h"
#include "Assets/MaterialAsset.h"
#include "FileSystem/FileReadQueue.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "TestTempDir.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace GameEngine;

namespace
{

constexpr const char* kTestExtension = ".inlinereload";

// The content that makes a decode refuse, so a test can stage a real failure
// against the same fixture that stages a deferral.
constexpr const char* kRejectedContent = "REJECT";

// Payload is the file's text, decoded in place on the main thread: the shape
// of every asset type that does not support async reload.
class InlineReloadTestAsset final : public Asset
{
  public:
    InlineReloadTestAsset(const GUID& guid, const std::filesystem::path& path)
        : Asset(guid, AssetType::XML, path)
    {
    }

    bool Load() override
    {
        std::ifstream in(GetPath(), std::ios::binary);
        if (!in.is_open())
            return false;
        return Apply(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()));
    }

    bool LoadFromData(std::span<const uint8> data) override
    {
        return Apply(std::string(data.begin(), data.end()));
    }

    void Unload() override
    {
        m_Content.clear();
        SetState(AssetState::Unloaded);
    }

    std::string Content() const { return m_Content; }

  private:
    bool Apply(std::string text)
    {
        if (text == kRejectedContent)
        {
            SetState(AssetState::Failed);
            return false;
        }
        m_Content = std::move(text);
        SetState(AssetState::Loaded);
        return true;
    }

    std::string m_Content;
};

void WriteTextFile(const std::filesystem::path& path, const std::string& text)
{
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(out.is_open()) << path.string();
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

// Write a file and report the edit, as the file watcher does: the manager reloads only a change that is reported.
void EditTextFile(AssetManager& manager, const std::filesystem::path& path, const std::string& text)
{
    WriteTextFile(path, text);
    ExpectedAssetWrite write = manager.ExpectWrite(path);
    write.Report(path);
}

template <typename Predicate>
bool WaitUntil(Predicate&& predicate, int timeoutMs = 10000, int pollMs = 20)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline)
    {
        if (predicate())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(pollMs));
    }
    return predicate();
}

// The mtime recorded at Load() must be strictly older than the next write's
// for the change to be noticed at all.
void SleepPastMtimeGranularity()
{
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
}

// One manager + pool + registered inline-reload type per test, in its own dir.
class InlineReloadFixture
{
  public:
    explicit InlineReloadFixture(const char* tag)
    {
        Root = TestUtils::MakeUniqueTempDirectory(tag);
        std::error_code ec;
        std::filesystem::remove_all(Root, ec);
        std::filesystem::create_directories(Root / "Assets", ec);

        Pool = std::make_unique<JobSystem::WorkStealingThreadPool>(2);
        ReadQueue = std::make_unique<FileSystem::FileReadQueue>(*Pool);
        Manager = std::make_unique<AssetManager>();
        Initialized = Manager->Initialize(Root / "Assets", ReadQueue.get(), Root / "AssetDatabase.assetdb",
                                          Root / ".Cache" / "AssetDatabase");
        if (!Initialized)
            return;
        Manager->SetHotReloadEnabled(true);

        AssetTypeRegistration registration(
            AssetType::XML, {kTestExtension},
            [](const AssetMetadata& metadata) -> SharedPtr<Asset>
            {
                return std::static_pointer_cast<Asset>(
                    std::make_shared<InlineReloadTestAsset>(metadata.Guid, metadata.Path));
            },
            "InlineReloadTest", 100);
        Registered = Manager->GetAssetTypeRegistry().RegisterAssetType(registration);
    }

    ~InlineReloadFixture()
    {
        if (Manager)
            Manager->Shutdown();
        Manager.reset();
        ReadQueue.reset();
        Pool.reset();
        std::error_code ec;
        std::filesystem::remove_all(Root, ec);
    }

    std::shared_ptr<InlineReloadTestAsset> AddLoadedAsset(const std::filesystem::path& relPath)
    {
        const GUID guid = Manager->ResolveAssetGuid(relPath);
        if (guid.IsNull())
            return nullptr;
        auto asset = std::make_shared<InlineReloadTestAsset>(guid, Root / "Assets" / relPath);
        if (!asset->Load())
            return nullptr;
        Manager->RegisterLoadedAsset(guid, asset);
        return asset;
    }

    std::filesystem::path Root;
    std::unique_ptr<JobSystem::WorkStealingThreadPool> Pool;
    std::unique_ptr<FileSystem::FileReadQueue> ReadQueue;
    std::unique_ptr<AssetManager> Manager;
    bool Initialized = false;
    bool Registered = false;
};

} // namespace

// A truncate-then-write save is seen as an empty file first. Reloading from it
// would replace a live payload with nothing, so the reload defers — and a
// deferral is not a failure, so no consumer may be told the asset failed.
TEST(InlineReloadDeferral, EmptyReadKeepsThePayloadAndRaisesNoLoadFailure)
{
    InlineReloadFixture fx("ge_inline_reload_deferral");
    ASSERT_TRUE(fx.Initialized);
    ASSERT_TRUE(fx.Registered);

    const std::filesystem::path relPath = std::string("deferral") + kTestExtension;
    WriteTextFile(fx.Root / "Assets" / relPath, "v1");

    auto asset = fx.AddLoadedAsset(relPath);
    ASSERT_NE(asset, nullptr);
    ASSERT_EQ(asset->Content(), "v1");
    const GUID guid = asset->GetGUID();

    std::atomic<int> loadFailedEvents{0};
    const uint32 callbackHandle = fx.Manager->GetEventDispatcher().AddCallback(
        [&loadFailedEvents, guid](const AssetEvent& event)
        {
            if (event.EventType == AssetEventType::AssetLoadFailed && event.AssetGuid == guid)
                loadFailedEvents.fetch_add(1);
        });

    std::atomic<bool> emptyWriteTaken{false};
    const EventSubscription filesChanged = fx.Manager->FilesChanged.Subscribe(
        [&emptyWriteTaken, guid](std::span<const GUID> changed)
        { emptyWriteTaken = emptyWriteTaken || std::ranges::find(changed, guid) != changed.end(); });
    SleepPastMtimeGranularity();
    EditTextFile(*fx.Manager, fx.Root / "Assets" / relPath, "");

    // The update that announces the change runs the inline reload after it. Without this
    // the "no event" assertion below could pass on a reload that never ran.
    ASSERT_TRUE(WaitUntil(
        [&]
        {
            fx.Manager->Update();
            return emptyWriteTaken.load();
        }))
        << "the empty write was never offered to the asset, so this test proves nothing";

    EXPECT_EQ(asset->Content(), "v1") << "an empty read must not replace the live payload";
    EXPECT_TRUE(asset->IsLoaded());
    EXPECT_EQ(loadFailedEvents.load(), 0) << "a deferred reload is not a failure";

    // The writing half of the save is a change of its own and still lands.
    SleepPastMtimeGranularity();
    EditTextFile(*fx.Manager, fx.Root / "Assets" / relPath, "v2");
    ASSERT_TRUE(WaitUntil(
        [&]
        {
            fx.Manager->Update();
            return asset->Content() == "v2";
        }))
        << "the completed save never reloaded";
    EXPECT_EQ(loadFailedEvents.load(), 0);

    fx.Manager->GetEventDispatcher().RemoveCallback(callbackHandle);
}

// The control for the test above: bytes the type refuses really are a failure,
// and that one still reaches consumers.
// An update reads no file time: an edit reloads its asset only when it is reported, as the
// file watcher reports it. Half a second of updates spans several rounds of any timed check.
TEST(InlineReloadDeferral, AnEditReloadsOnlyWhenItIsReported)
{
    InlineReloadFixture fx("ge_inline_reload_reported");
    ASSERT_TRUE(fx.Initialized);
    ASSERT_TRUE(fx.Registered);

    const std::filesystem::path relPath = std::string("reported") + kTestExtension;
    WriteTextFile(fx.Root / "Assets" / relPath, "v1");
    auto asset = fx.AddLoadedAsset(relPath);
    ASSERT_NE(asset, nullptr);

    SleepPastMtimeGranularity();
    WriteTextFile(fx.Root / "Assets" / relPath, "v2");
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    while (std::chrono::steady_clock::now() < until)
    {
        fx.Manager->Update();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    EXPECT_EQ(asset->Content(), "v1") << "an update found an edit that nobody reported";

    EditTextFile(*fx.Manager, fx.Root / "Assets" / relPath, "v2");
    EXPECT_TRUE(WaitUntil(
        [&]
        {
            fx.Manager->Update();
            return asset->Content() == "v2";
        }))
        << "a reported edit never reloaded";
}

TEST(InlineReloadDeferral, RejectedBytesStillRaiseLoadFailed)
{
    InlineReloadFixture fx("ge_inline_reload_reject");
    ASSERT_TRUE(fx.Initialized);
    ASSERT_TRUE(fx.Registered);

    const std::filesystem::path relPath = std::string("reject") + kTestExtension;
    WriteTextFile(fx.Root / "Assets" / relPath, "v1");

    auto asset = fx.AddLoadedAsset(relPath);
    ASSERT_NE(asset, nullptr);
    const GUID guid = asset->GetGUID();

    std::atomic<int> loadFailedEvents{0};
    const uint32 callbackHandle = fx.Manager->GetEventDispatcher().AddCallback(
        [&loadFailedEvents, guid](const AssetEvent& event)
        {
            if (event.EventType == AssetEventType::AssetLoadFailed && event.AssetGuid == guid)
                loadFailedEvents.fetch_add(1);
        });

    SleepPastMtimeGranularity();
    EditTextFile(*fx.Manager, fx.Root / "Assets" / relPath, kRejectedContent);

    ASSERT_TRUE(WaitUntil(
        [&]
        {
            fx.Manager->Update();
            return loadFailedEvents.load() >= 1;
        }))
        << "a rejected decode must still be reported as a failed load";

    fx.Manager->GetEventDispatcher().RemoveCallback(callbackHandle);
}

// A consumer may hold an asset under a GUID the project redirects to it (a scene authored before
// the file's GUID was re-minted): GetAsset resolves the redirect, and the reload event names the
// asset by the GUID it resolved to. An invalidator must reach the redirect source as well, or a
// cache filed under it serves its first copy for the rest of the session.
TEST(InlineReloadDeferral, AReloadInvalidatesTheGuidsThatRedirectToTheAsset)
{
    InlineReloadFixture fx("ge_inline_reload_redirect");
    ASSERT_TRUE(fx.Initialized);
    ASSERT_TRUE(fx.Registered);

    const std::filesystem::path relPath = std::string("redirected") + kTestExtension;
    WriteTextFile(fx.Root / "Assets" / relPath, "v1");
    auto asset = fx.AddLoadedAsset(relPath);
    ASSERT_NE(asset, nullptr);
    const GUID guid = asset->GetGUID();

    const GUID redirectSource("5eed0000-1111-4222-8333-444444444444");
    ASSERT_TRUE(fx.Manager->GetRegistry().AddRedirect(redirectSource, guid));
    ASSERT_EQ(fx.Manager->GetAsset(redirectSource), asset)
        << "the redirect does not resolve, so this test would prove nothing about it";

    std::vector<GUID> invalidated;
    AssetReloadInvalidator invalidator(
        fx.Manager->GetEventDispatcher(), AssetType::XML,
        [&invalidated](const GUID& g) { invalidated.push_back(g); },
        AssetReloadInvalidator::EventSet::ReloadedOnly);

    SleepPastMtimeGranularity();
    EditTextFile(*fx.Manager, fx.Root / "Assets" / relPath, "v2");
    ASSERT_TRUE(WaitUntil(
        [&]
        {
            fx.Manager->Update();
            return asset->Content() == "v2" && !invalidated.empty();
        }))
        << "the edit never reloaded";

    EXPECT_NE(std::find(invalidated.begin(), invalidated.end(), guid), invalidated.end());
    EXPECT_NE(std::find(invalidated.begin(), invalidated.end(), redirectSource), invalidated.end())
        << "a cache holding the asset under its redirect source is never told it reloaded";
}

// The file-change half of the same class. A cache that decodes straight from disk (a heightmap, a
// terrain texture) never makes the asset resident, so no AssetReloaded ever names it; the
// watcher's AssetModified is its only signal. That event must reach a cache holding the file
// under a redirect source as well.
TEST(InlineReloadDeferral, AFileChangeInvalidatesTheGuidsThatRedirectToANonResidentFile)
{
    InlineReloadFixture fx("ge_inline_reload_content_redirect");
    ASSERT_TRUE(fx.Initialized);
    ASSERT_TRUE(fx.Registered);

    const std::filesystem::path relPath = std::string("decoded") + kTestExtension;
    WriteTextFile(fx.Root / "Assets" / relPath, "v1");
    const GUID guid = fx.Manager->ResolveAssetGuid(relPath);
    ASSERT_FALSE(guid.IsNull());
    ASSERT_EQ(fx.Manager->GetAsset(guid), nullptr) << "the file must stay non-resident";

    const GUID redirectSource("5eed0000-1111-4222-8333-555555555555");
    ASSERT_TRUE(fx.Manager->GetRegistry().AddRedirect(redirectSource, guid));

    std::mutex mutex;
    std::vector<GUID> invalidated;
    AssetReloadInvalidator invalidator(
        fx.Manager->GetEventDispatcher(), AssetType::XML,
        [&mutex, &invalidated](const GUID& g)
        {
            std::lock_guard<std::mutex> lock(mutex);
            invalidated.push_back(g);
        },
        AssetReloadInvalidator::EventSet::ContentEvents);

    // A save reported by its writer, as editor tools save; the writer's report drives the same
    // file-change dispatch the watcher does.
    SleepPastMtimeGranularity();
    {
        const std::filesystem::path path = fx.Root / "Assets" / relPath;
        auto write = fx.Manager->ExpectWrite(path);
        WriteTextFile(path, "v2");
        write.Report(path);
    }
    const auto contains = [&mutex, &invalidated](const GUID& g)
    {
        std::lock_guard<std::mutex> lock(mutex);
        return std::find(invalidated.begin(), invalidated.end(), g) != invalidated.end();
    };
    ASSERT_TRUE(WaitUntil(
        [&]
        {
            fx.Manager->Update();
            return contains(guid);
        }))
        << "the save was never reported as a file change";

    EXPECT_TRUE(contains(redirectSource))
        << "a cache holding the file under its redirect source is never told it changed";
}

TEST(InlineReloadDeferral, ExternalChangesNotifyOnTheUpdateThread)
{
    InlineReloadFixture fixture("ge_asset_watch_update_thread");
    ASSERT_TRUE(fixture.Initialized);
    ASSERT_TRUE(fixture.Registered);
    const auto assets = fixture.Root / "Assets";
    const auto target = assets / (std::string("watched") + kTestExtension);
    const auto sentinel = assets / (std::string("watch-armed") + kTestExtension);
    WriteTextFile(target, "before");
    ASSERT_FALSE(fixture.Manager->ResolveAssetGuid(target).IsNull());

    const auto updateThread = std::this_thread::get_id();
    std::atomic<bool> watcherArmed{false};
    std::atomic<int> targetDelivery{0};
    AssetEventDispatcher& dispatcher = fixture.Manager->GetEventDispatcher();
    const auto subscription = dispatcher.AddCallback([updateThread, &sentinel, &target, &watcherArmed, &targetDelivery](const AssetEvent& event)
    {
        const auto filename = std::filesystem::path(event.AssetPath).filename();
        if (filename == sentinel.filename())
            watcherArmed.store(true);
        if (filename == target.filename() && event.EventType == AssetEventType::AssetModified)
            targetDelivery.store(std::this_thread::get_id() == updateThread ? 1 : -1);
    });
    auto& watcher = FileWatchingService::GetInstance();
    const bool started = watcher.StartWatching();
    const bool armed = started && WaitUntil([&watcherArmed, &sentinel, &fixture]
    {
        if (!watcherArmed.load())
            WriteTextFile(sentinel, "arm the watch");
        fixture.Manager->Update();
        return watcherArmed.load();
    });
    bool delivered = false;
    if (armed)
    {
        WriteTextFile(target, "after");
        delivered = WaitUntil([&fixture, &targetDelivery]
        {
            fixture.Manager->Update();
            return targetDelivery.load() != 0;
        });
    }
    fixture.Manager->Shutdown();
    dispatcher.RemoveCallback(subscription);
    watcher.StopWatching();
    ASSERT_TRUE(started);
    ASSERT_TRUE(armed) << "the file watcher did not report the sentinel";
    ASSERT_TRUE(delivered) << "the external edit did not dispatch an asset event";
    EXPECT_EQ(targetDelivery.load(), 1);
}

TEST(InlineReloadDeferral, APathSnapshotSurvivesRenamingTheResidentAsset)
{
    InlineReloadFixture fixture("ge_asset_rename_path_snapshot");
    ASSERT_TRUE(fixture.Initialized);
    const auto oldName = std::string("before") + kTestExtension;
    const auto oldPath = fixture.Root / "Assets" / oldName;
    const auto newPath = fixture.Root / "Assets" / (std::string("after") + kTestExtension);
    WriteTextFile(oldPath, "payload");
    const auto asset = fixture.AddLoadedAsset(oldName);
    ASSERT_NE(asset, nullptr);

    const auto& pathSnapshot = asset->GetPath();
    std::error_code error;
    std::filesystem::rename(oldPath, newPath, error);
    ASSERT_FALSE(error) << error.message();
    ASSERT_TRUE(fixture.Manager->RenameAssetPath(oldPath, newPath));
    EXPECT_EQ(asset->GetPath().filename(), newPath.filename());
    EXPECT_EQ(asset->GetName(), "after");
    EXPECT_EQ(pathSnapshot, oldPath);
}

TEST(InlineReloadDeferral, ParentSaveUpdatesResidentGrandchildWithAnUnloadedParent)
{
    InlineReloadFixture fx("ge_material_parent_reload");
    ASSERT_TRUE(fx.Initialized);
    const auto assets = fx.Root / "Assets";
    const auto base = assets / "Base.material";
    const auto tip = assets / "Tip.material";
    WriteTextFile(base, R"({"schemaVersion":3,"properties":{"roughness":0.5}})");
    WriteTextFile(assets / "Middle.material", R"({"parent":"Base.material","properties":{"metallic":0.75}})");
    WriteTextFile(tip, R"({"parent":"Middle.material"})");
    const auto guid = fx.Manager->ResolveAssetGuid(tip);
    ASSERT_FALSE(guid.IsNull());
    auto material = std::make_shared<MaterialAsset>(guid, tip);
    ASSERT_TRUE(material->Load());
    fx.Manager->RegisterLoadedAsset(guid, material);
    ASSERT_FALSE(fx.Manager->ResolveAssetGuid(base).IsNull());
    auto write = fx.Manager->ExpectWrite(base);
    WriteTextFile(base, R"({"schemaVersion":3,"properties":{"roughness":0.125}})");
    write.Report(base);
    fx.Manager->Update();
    const auto& properties = material->GetDocument().properties;
    ASSERT_TRUE(properties.contains("roughness"));
    EXPECT_FLOAT_EQ(std::get<float>(properties.at("roughness")), 0.125f);
    EXPECT_FLOAT_EQ(std::get<float>(properties.at("metallic")), 0.75f);
}
