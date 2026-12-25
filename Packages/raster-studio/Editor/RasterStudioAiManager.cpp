#include "RasterStudioAiManager.h"

#include "Core/ApplicationPaths.h"
#include "Logger/Logger.h"
#include "Platform/HttpClient.h"
#include "Types/FormatNumber.h"
#include "Types/PathUtils.h"
#include "Types/Sha256.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <fstream>
#include <iterator>
#include <system_error>

namespace GameEngine::RasterStudio
{
namespace
{

constexpr std::size_t kMaxModelDownloadBytes = std::size_t{256} * 1024 * 1024;
constexpr const char* kBackgroundMetaRelativePath = "models/background.meta.json";

bool StartsWithCaseInsensitive(std::string_view text, std::string_view prefix)
{
    if (text.size() < prefix.size())
        return false;
    for (std::size_t i = 0; i < prefix.size(); ++i)
    {
        if (std::tolower(static_cast<unsigned char>(text[i])) !=
            std::tolower(static_cast<unsigned char>(prefix[i])))
            return false;
    }
    return true;
}

bool WriteFileAtomically(const std::filesystem::path& target, std::string_view bytes, std::string& outError)
{
    std::error_code ec;
    std::filesystem::create_directories(target.parent_path(), ec);
    if (ec)
    {
        outError = "Could not create directory: " + ec.message();
        return false;
    }

    auto tmpPath = target;
    tmpPath += ".tmp";
    {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out)
        {
            outError = "Could not open temporary file for writing.";
            return false;
        }
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        out.flush();
        if (!out)
        {
            out.close();
            std::filesystem::remove(tmpPath, ec);
            outError = "Failed while writing downloaded bytes to disk.";
            return false;
        }
    }

    std::filesystem::rename(tmpPath, target, ec);
    if (ec)
    {
        std::error_code rmEc;
        std::filesystem::remove(target, rmEc);
        ec.clear();
        std::filesystem::rename(tmpPath, target, ec);
        if (ec)
        {
            std::filesystem::remove(tmpPath, rmEc);
            outError = "Could not finalize downloaded file: " + ec.message();
            return false;
        }
    }
    return true;
}

bool ReadFileMetadata(const std::filesystem::path& path, std::uint64_t& outSize, std::string& outSha256)
{
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec))
        return false;

    std::ifstream in(path, std::ios::binary);
    if (!in)
        return false;
    std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (!in.eof() && in.fail())
        return false;
    outSize = static_cast<std::uint64_t>(data.size());
    outSha256 = ComputeSha256Hex(data);
    return true;
}

bool DownloadAsset(const PinnedAiAsset& asset,
                   const std::filesystem::path& runtimeDir,
                   const std::atomic<bool>& cancel,
                   std::string& outError)
{
    const auto target = runtimeDir / asset.RelativePath;
    std::error_code ec;
    if (std::filesystem::is_regular_file(target, ec))
    {
        const auto existingSize = std::filesystem::file_size(target, ec);
        if (!ec && existingSize == asset.ExpectedSize)
        {
            std::uint64_t actualSize = 0;
            std::string actualSha;
            if (ReadFileMetadata(target, actualSize, actualSha) &&
                actualSha == asset.ExpectedSha256)
                return true;
        }
    }

    if (!HttpClient::IsAvailable())
    {
        outError = "HTTP downloads are unavailable on this platform.";
        return false;
    }

    HttpClient::GetOptions options;
    options.MaxResponseBytes = std::max<std::size_t>(kMaxModelDownloadBytes, static_cast<std::size_t>(asset.ExpectedSize) + 1024);
    options.Cancellation = &cancel;
    const auto response = HttpClient::Get(asset.Url, {}, options);
    if (response.cancelled)
    {
        outError = "Download cancelled.";
        return false;
    }
    if (!response.success)
    {
        outError = response.error.empty()
            ? ("HTTP " + std::to_string(response.statusCode) + " downloading " + asset.DisplayName)
            : response.error;
        return false;
    }
    if (asset.ExpectedSize > 0 && response.body.size() != asset.ExpectedSize)
    {
        outError = std::string(asset.DisplayName) + " size mismatch (got " +
                   std::to_string(response.body.size()) + " bytes, expected " +
                   std::to_string(asset.ExpectedSize) + ").";
        return false;
    }
    if (asset.ExpectedSha256 && asset.ExpectedSha256[0] != '\0')
    {
        const std::string actualSha = ComputeSha256Hex(response.body);
        if (actualSha != asset.ExpectedSha256)
        {
            outError = std::string(asset.DisplayName) + " SHA-256 verification failed.";
            return false;
        }
    }

    return WriteFileAtomically(target, response.body, outError);
}

void WriteBackgroundMeta(const std::filesystem::path& runtimeDir, std::string_view label,
                         std::uint64_t size, std::string_view sha256)
{
    nlohmann::json meta = {
        {"label", label},
        {"size", size},
        {"sha256", sha256},
    };
    std::string ignored;
    (void)WriteFileAtomically(runtimeDir / kBackgroundMetaRelativePath, meta.dump(2), ignored);
}

std::string ReadBackgroundLabel(const std::filesystem::path& runtimeDir)
{
    std::ifstream in(runtimeDir / kBackgroundMetaRelativePath, std::ios::binary);
    if (!in)
        return "IS-Net (Hugging Face)";
    const auto parsed = nlohmann::json::parse(in, nullptr, false);
    if (parsed.is_object() && parsed.contains("label") && parsed["label"].is_string())
        return parsed["label"].get<std::string>();
    return "IS-Net (Hugging Face)";
}

} // namespace

const PinnedAiAsset& GetOnnxRuntimeAsset()
{
    static constexpr PinnedAiAsset kAsset{
        "onnxruntime",
        "ONNX Runtime WebAssembly (1.31.1)",
        "https://cdn.jsdelivr.net/npm/onnxruntime-web@1.31.1/dist/ort-wasm-simd-threaded.asyncify.wasm",
        kOnnxRuntimeWasmRelativePath,
        28747738ULL,
        "ca319e9539cd0f1e291cf56074760121eaf39650f5dbf84b6e52c07f4b2944ec",
        nullptr,
        0,
    };
    return kAsset;
}

const PinnedAiAsset& GetBackgroundRemovalAsset()
{
    static constexpr PinnedAiAsset kAsset{
        "background",
        "IS-Net Background Removal (Hugging Face)",
        "https://huggingface.co/viliusl/minipaint-models/resolve/0c54b516aa95c0382c7302ccd11f94d0eb14b553/model_quantized.onnx",
        kBackgroundModelRelativePath,
        44229662ULL,
        "3b21a6706dc8d6e4ba9f5b31ebc6940f6c785b58862e27bb25daa9dd4424b87f",
        "output",
        1024,
    };
    return kAsset;
}

const PinnedAiAsset& GetInpaintAsset()
{
    static constexpr PinnedAiAsset kAsset{
        "inpaint",
        "MI-GAN Object Removal / Inpaint (Hugging Face)",
        "https://huggingface.co/viliusl/minipaint-models/resolve/0c54b516aa95c0382c7302ccd11f94d0eb14b553/migan.onnx",
        kInpaintModelRelativePath,
        29546882ULL,
        "593eba0b7e04730f1b61c0a3cbca68d97d8d6a7ff5c6a44a7b9d7fcd880fc5ae",
        "result",
        512,
    };
    return kAsset;
}

std::filesystem::path GetDefaultRuntimeWebAppDirectory()
{
    return (ApplicationPaths::GetUserCacheDirectory() / "GameEngine" / "RasterStudio" / "WebApp")
        .lexically_normal();
}

bool ValidateHuggingFaceModelUrl(std::string_view url, std::string& outError)
{
    if (url.empty())
    {
        outError = "Enter a Hugging Face HTTPS URL pointing to an .onnx model file.";
        return false;
    }
    for (const char ch : url)
    {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c <= 0x20 || c == 0x7F)
        {
            outError = "The model URL must not contain spaces or control characters.";
            return false;
        }
    }

    constexpr std::string_view kHfPrefix = "https://huggingface.co/";
    constexpr std::string_view kHfShortPrefix = "https://hf.co/";
    std::string_view rest;
    if (StartsWithCaseInsensitive(url, kHfPrefix))
        rest = url.substr(kHfPrefix.size());
    else if (StartsWithCaseInsensitive(url, kHfShortPrefix))
        rest = url.substr(kHfShortPrefix.size());
    else
    {
        outError = "Only https://huggingface.co/ or https://hf.co/ model URLs are supported.";
        return false;
    }

    const auto qPos = rest.find_first_of("?#");
    const std::string_view pathPart = (qPos == std::string_view::npos) ? rest : rest.substr(0, qPos);
    if (pathPart.empty() || pathPart.find('/') == std::string_view::npos)
    {
        outError = "The Hugging Face URL must include a repository and file path.";
        return false;
    }
    if (pathPart.size() < 5 || !StartsWithCaseInsensitive(pathPart.substr(pathPart.size() - 5), ".onnx"))
    {
        outError = "The Hugging Face URL must point to an .onnx model file.";
        return false;
    }
    return true;
}

std::string ComputeSha256Hex(std::string_view bytes)
{
    std::string hex;
    hex.reserve(64);
    AppendHexBytes(hex, Hashing::Sha256(bytes));
    return hex;
}

bool SyncRuntimeWebApp(const std::filesystem::path& sourceWebAppDir,
                       const std::filesystem::path& runtimeWebAppDir,
                       std::string& outError)
{
    std::error_code ec;
    if (!std::filesystem::is_regular_file(sourceWebAppDir / "index.html", ec))
    {
        outError = "Source WebApp directory is missing index.html: " + PathToUtf8(sourceWebAppDir);
        return false;
    }

    std::filesystem::create_directories(runtimeWebAppDir, ec);
    if (ec)
    {
        outError = "Could not create runtime WebApp directory: " + ec.message();
        return false;
    }

    for (std::filesystem::recursive_directory_iterator it(sourceWebAppDir, ec), end; !ec && it != end;
         it.increment(ec))
    {
        const auto relative = std::filesystem::relative(it->path(), sourceWebAppDir, ec);
        if (ec || relative.empty())
            continue;
        if (*relative.begin() == "models")
            continue;
        if (relative == std::filesystem::path(kOnnxRuntimeWasmRelativePath))
            continue;

        const auto dest = runtimeWebAppDir / relative;
        if (it->is_directory(ec))
        {
            std::filesystem::create_directories(dest, ec);
            continue;
        }
        if (!it->is_regular_file(ec))
            continue;

        std::filesystem::create_directories(dest.parent_path(), ec);
        bool needsCopy = true;
        if (std::filesystem::is_regular_file(dest, ec))
        {
            const auto srcSize = std::filesystem::file_size(it->path(), ec);
            const auto dstSize = std::filesystem::file_size(dest, ec);
            const auto srcTime = std::filesystem::last_write_time(it->path(), ec);
            const auto dstTime = std::filesystem::last_write_time(dest, ec);
            if (!ec && srcSize == dstSize && srcTime == dstTime)
                needsCopy = false;
            ec.clear();
        }
        if (needsCopy)
        {
            std::filesystem::copy_file(it->path(), dest, std::filesystem::copy_options::overwrite_existing, ec);
            if (ec)
            {
                outError = "Failed to copy " + PathToUtf8(relative) + ": " + ec.message();
                return false;
            }
            std::error_code timeEc;
            const auto srcTime = std::filesystem::last_write_time(it->path(), timeEc);
            if (!timeEc)
                std::filesystem::last_write_time(dest, srcTime, timeEc);
        }
    }

    if (ec)
    {
        outError = "Error scanning source WebApp directory: " + ec.message();
        return false;
    }

    if (!std::filesystem::is_regular_file(runtimeWebAppDir / kAiModelsManifestRelativePath, ec))
        (void)WriteAiModelsManifest(runtimeWebAppDir);

    return true;
}

bool WriteAiModelsManifest(const std::filesystem::path& runtimeWebAppDir, std::string_view backgroundLabel)
{
    std::error_code ec;
    const bool runtimeInstalled =
        std::filesystem::is_regular_file(runtimeWebAppDir / kOnnxRuntimeWasmRelativePath, ec);

    nlohmann::json manifest = {
        {"runtimeInstalled", runtimeInstalled},
    };

    const auto bgPath = runtimeWebAppDir / kBackgroundModelRelativePath;
    if (std::filesystem::is_regular_file(bgPath, ec))
    {
        std::uint64_t size = 0;
        std::string sha256;
        if (ReadFileMetadata(bgPath, size, sha256) && size > 0)
        {
            manifest["background"] = {
                {"url", kBackgroundModelRelativePath},
                {"size", size},
                {"sha256", sha256},
                {"host", nullptr},
                {"output", GetBackgroundRemovalAsset().OutputName},
                {"input_size", GetBackgroundRemovalAsset().InputSize},
                {"label", backgroundLabel},
            };
        }
    }

    const auto inpaintPath = runtimeWebAppDir / kInpaintModelRelativePath;
    if (std::filesystem::is_regular_file(inpaintPath, ec))
    {
        std::uint64_t size = 0;
        std::string sha256;
        if (ReadFileMetadata(inpaintPath, size, sha256) && size > 0)
        {
            manifest["inpaint"] = {
                {"url", kInpaintModelRelativePath},
                {"size", size},
                {"sha256", sha256},
                {"host", nullptr},
                {"output", GetInpaintAsset().OutputName},
                {"input_size", GetInpaintAsset().InputSize},
                {"label", "MI-GAN (Hugging Face)"},
            };
        }
    }

    std::string error;
    return WriteFileAtomically(runtimeWebAppDir / kAiModelsManifestRelativePath, manifest.dump(2), error);
}

bool RemoveDownloadedModels(const std::filesystem::path& runtimeWebAppDir, std::string& outError)
{
    std::error_code ec;
    std::filesystem::remove(runtimeWebAppDir / kOnnxRuntimeWasmRelativePath, ec);
    ec.clear();
    std::filesystem::remove_all(runtimeWebAppDir / "models", ec);
    if (ec)
    {
        outError = "Could not remove downloaded AI models: " + ec.message();
        return false;
    }
    return WriteAiModelsManifest(runtimeWebAppDir);
}

AiModelStatus InspectInstalledModels(const std::filesystem::path& runtimeWebAppDir)
{
    AiModelStatus status;
    std::error_code ec;
    status.RuntimeInstalled =
        std::filesystem::is_regular_file(runtimeWebAppDir / kOnnxRuntimeWasmRelativePath, ec);
    status.BackgroundInstalled =
        std::filesystem::is_regular_file(runtimeWebAppDir / kBackgroundModelRelativePath, ec);
    status.InpaintInstalled =
        std::filesystem::is_regular_file(runtimeWebAppDir / kInpaintModelRelativePath, ec);
    if (status.BackgroundInstalled)
        status.BackgroundSource = ReadBackgroundLabel(runtimeWebAppDir);
    return status;
}

RasterStudioAiManager& RasterStudioAiManager::Get()
{
    static RasterStudioAiManager s_Instance;
    return s_Instance;
}

RasterStudioAiManager::~RasterStudioAiManager()
{
    CancelAndJoin();
}

void RasterStudioAiManager::SetRuntimeDirectory(std::filesystem::path runtimeWebAppDir)
{
    std::lock_guard lock(m_Mutex);
    m_RuntimeDir = std::move(runtimeWebAppDir);
}

std::filesystem::path RasterStudioAiManager::GetRuntimeDirectory() const
{
    std::lock_guard lock(m_Mutex);
    return m_RuntimeDir.empty() ? GetDefaultRuntimeWebAppDirectory() : m_RuntimeDir;
}

AiModelStatus RasterStudioAiManager::GetStatus() const
{
    std::filesystem::path dir;
    AiInstallState state;
    std::string message;
    {
        std::lock_guard lock(m_Mutex);
        dir = m_RuntimeDir.empty() ? GetDefaultRuntimeWebAppDirectory() : m_RuntimeDir;
        state = m_State;
        message = m_StatusMessage;
    }
    AiModelStatus status = InspectInstalledModels(dir);
    status.InstallState = state;
    status.StatusMessage = std::move(message);
    return status;
}

void RasterStudioAiManager::CancelAndJoin()
{
    m_Cancel.store(true, std::memory_order_release);
    if (m_Worker.joinable())
        m_Worker.join();
}

void RasterStudioAiManager::SetJobState(AiInstallState state, std::string message,
                                        const std::function<void()>& onUpdated)
{
    {
        std::lock_guard lock(m_Mutex);
        m_State = state;
        m_StatusMessage = std::move(message);
    }
    if (onUpdated)
        onUpdated();
}

bool RasterStudioAiManager::StartJob(std::function<void(const std::atomic<bool>&)> work,
                                     std::function<void()> onUpdated)
{
    {
        std::lock_guard lock(m_Mutex);
        if (m_State == AiInstallState::Downloading)
            return false;
        m_State = AiInstallState::Downloading;
        m_StatusMessage = "Starting download...";
    }
    if (m_Worker.joinable())
        m_Worker.join();
    m_Cancel.store(false, std::memory_order_release);
    if (onUpdated)
        onUpdated();

    m_Worker = std::thread([this, work = std::move(work), onUpdated = std::move(onUpdated)]() mutable {
        work(m_Cancel);
        if (onUpdated)
            onUpdated();
    });
    return true;
}

bool RasterStudioAiManager::StartInstallBackgroundRemoval(std::function<void()> onUpdated)
{
    const auto runtimeDir = GetRuntimeDirectory();
    return StartJob([this, runtimeDir, onUpdated](const std::atomic<bool>& cancel) {
        std::string error;
        SetJobState(AiInstallState::Downloading, "Downloading ONNX Runtime WebAssembly (28.7 MB)...", onUpdated);
        if (!DownloadAsset(GetOnnxRuntimeAsset(), runtimeDir, cancel, error))
        {
            Logger::Log::Warning("RasterStudio AI: {}", error);
            SetJobState(AiInstallState::Error, error, onUpdated);
            return;
        }
        SetJobState(AiInstallState::Downloading, "Downloading IS-Net background removal model from Hugging Face (44.2 MB)...", onUpdated);
        if (!DownloadAsset(GetBackgroundRemovalAsset(), runtimeDir, cancel, error))
        {
            Logger::Log::Warning("RasterStudio AI: {}", error);
            SetJobState(AiInstallState::Error, error, onUpdated);
            return;
        }
        std::uint64_t size = 0;
        std::string sha;
        if (ReadFileMetadata(runtimeDir / kBackgroundModelRelativePath, size, sha))
            WriteBackgroundMeta(runtimeDir, "IS-Net (Hugging Face)", size, sha);
        (void)WriteAiModelsManifest(runtimeDir, "IS-Net (Hugging Face)");
        Logger::Log::Info("RasterStudio AI: Background removal model installed at {}", PathToUtf8(runtimeDir));
        SetJobState(AiInstallState::Installed, "Background removal installed (offline ready).", onUpdated);
    }, std::move(onUpdated));
}

bool RasterStudioAiManager::StartInstallInpaint(std::function<void()> onUpdated)
{
    const auto runtimeDir = GetRuntimeDirectory();
    return StartJob([this, runtimeDir, onUpdated](const std::atomic<bool>& cancel) {
        std::string error;
        SetJobState(AiInstallState::Downloading, "Downloading ONNX Runtime WebAssembly (28.7 MB)...", onUpdated);
        if (!DownloadAsset(GetOnnxRuntimeAsset(), runtimeDir, cancel, error))
        {
            Logger::Log::Warning("RasterStudio AI: {}", error);
            SetJobState(AiInstallState::Error, error, onUpdated);
            return;
        }
        SetJobState(AiInstallState::Downloading, "Downloading MI-GAN object removal model from Hugging Face (29.5 MB)...", onUpdated);
        if (!DownloadAsset(GetInpaintAsset(), runtimeDir, cancel, error))
        {
            Logger::Log::Warning("RasterStudio AI: {}", error);
            SetJobState(AiInstallState::Error, error, onUpdated);
            return;
        }
        (void)WriteAiModelsManifest(runtimeDir, ReadBackgroundLabel(runtimeDir));
        Logger::Log::Info("RasterStudio AI: Object removal / inpaint model installed at {}", PathToUtf8(runtimeDir));
        SetJobState(AiInstallState::Installed, "Object removal / inpaint installed (offline ready).", onUpdated);
    }, std::move(onUpdated));
}

bool RasterStudioAiManager::StartInstallCustomBackgroundModel(std::string url, std::function<void()> onUpdated)
{
    std::string validationError;
    if (!ValidateHuggingFaceModelUrl(url, validationError))
    {
        SetJobState(AiInstallState::Error, validationError, onUpdated);
        return false;
    }

    const auto runtimeDir = GetRuntimeDirectory();
    return StartJob([this, runtimeDir, url = std::move(url), onUpdated](const std::atomic<bool>& cancel) {
        std::string error;
        SetJobState(AiInstallState::Downloading, "Downloading ONNX Runtime WebAssembly (28.7 MB)...", onUpdated);
        if (!DownloadAsset(GetOnnxRuntimeAsset(), runtimeDir, cancel, error))
        {
            Logger::Log::Warning("RasterStudio AI: {}", error);
            SetJobState(AiInstallState::Error, error, onUpdated);
            return;
        }
        SetJobState(AiInstallState::Downloading, "Downloading custom Hugging Face model...", onUpdated);
        if (!HttpClient::IsAvailable())
        {
            SetJobState(AiInstallState::Error, "HTTP downloads are unavailable on this platform.", onUpdated);
            return;
        }
        HttpClient::GetOptions options;
        options.MaxResponseBytes = kMaxModelDownloadBytes;
        options.Cancellation = &cancel;
        const auto response = HttpClient::Get(url, {}, options);
        if (response.cancelled)
        {
            SetJobState(AiInstallState::Error, "Download cancelled.", onUpdated);
            return;
        }
        if (!response.success || response.body.empty())
        {
            const std::string msg = response.error.empty()
                ? ("HTTP " + std::to_string(response.statusCode) + " downloading custom Hugging Face model.")
                : response.error;
            SetJobState(AiInstallState::Error, msg, onUpdated);
            return;
        }
        const auto target = runtimeDir / kBackgroundModelRelativePath;
        if (!WriteFileAtomically(target, response.body, error))
        {
            SetJobState(AiInstallState::Error, error, onUpdated);
            return;
        }
        const std::string sha = ComputeSha256Hex(response.body);
        WriteBackgroundMeta(runtimeDir, "Custom Hugging Face model", static_cast<std::uint64_t>(response.body.size()), sha);
        (void)WriteAiModelsManifest(runtimeDir, "Custom Hugging Face model");
        Logger::Log::Info("RasterStudio AI: Custom background model installed ({} bytes, sha256={})",
                          response.body.size(), sha);
        SetJobState(AiInstallState::Installed, "Custom background model installed (offline ready).", onUpdated);
    }, std::move(onUpdated));
}

bool RasterStudioAiManager::RemoveModels(std::string& outError)
{
    {
        std::lock_guard lock(m_Mutex);
        if (m_State == AiInstallState::Downloading)
        {
            outError = "Wait for the active download to finish before removing models.";
            return false;
        }
    }
    const bool ok = RemoveDownloadedModels(GetRuntimeDirectory(), outError);
    if (ok)
    {
        std::lock_guard lock(m_Mutex);
        m_State = AiInstallState::Idle;
        m_StatusMessage = "Downloaded AI models removed.";
    }
    return ok;
}

} // namespace GameEngine::RasterStudio
