#pragma once

#include "FileSystem/SharedFileRead.h"
#include "Panels/Script/ScriptHistoryDocument.h"
#include "Types/FlatSet.h"
#include "Types/FormatNumber.h"
#include "Types/Sha256.h"
#include "Types/Utf8.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::Editor::WebPreview
{
// These buffers belong to the editor. Play compiles the saved files in both worlds.
class ScriptDrafts
{
    using Path = std::filesystem::path;
    using Json = nlohmann::json;
    using Document = ScriptHistoryDocument;
    static constexpr size_t kMaxDocuments = 64;
    static constexpr size_t kMaxBytes = 2 * 1024 * 1024;

    static bool Read(const Path& root, const std::string& name, std::string& disk)
    {
        if (name.empty() || name.size() > 1024 || name.find('\0') != name.npos ||
            name.find("\\") != name.npos || !IsValidUtf8(name))
            return false;
        const Path relative(name);
        if (!root.is_absolute() || relative.has_root_path() || relative.extension() != ".cs" ||
            relative.lexically_normal().generic_string() != name || *relative.begin() == "..")
            return false;
        std::error_code error;
        const auto path = root / relative;
        const auto real = std::filesystem::canonical(path, error);
        if (error || real != std::filesystem::canonical(root, error) / relative || error)
            return false;
        return std::filesystem::is_regular_file(path, error) &&
               std::filesystem::file_size(path, error) <= kMaxBytes && ReadFileTextShared(path, disk);
    }

    static std::string Digest(const std::string& text)
    {
        std::string digest;
        AppendHexBytes(digest, Hashing::Sha256(text));
        return digest;
    }

public:
    static std::string Capture(const Path& root)
    {
        auto drafts = Json::array();
        size_t bytes = 0;
        for (const auto& [path, weak] : Document::OpenDocuments())
        {
            const auto doc = weak.lock();
            if (!doc || !doc->IsDirty())
                continue;
            const auto name = path.lexically_relative(root).generic_string();
            std::string disk;
            const auto& text = doc->GetText();
            if (drafts.size() >= kMaxDocuments || text.size() > kMaxBytes - bytes ||
                doc->HasDiskConflict() || text.find('\0') != text.npos || !IsValidUtf8(text) ||
                !Read(root, name, disk) || disk != doc->GetSavedText())
                return {};
            bytes += text.size();
            drafts.push_back({{"path", name}, {"base", Digest(disk)}, {"text", text}});
        }
        auto record = drafts.dump(-1, ' ', true);
        return record.size() <= kMaxBytes ? record : std::string{};
    }

    bool Restore(const Path& root, const std::string& record)
    {
        if (record.empty() || record.size() > kMaxBytes || !m_Retained.empty())
            return false;
        auto drafts = Json::parse(record, nullptr, false);
        if (!drafts.is_array() || drafts.empty() || drafts.size() > kMaxDocuments)
            return false;
        FlatSet<Path> paths;
        struct Change
        {
            Path File;
            std::string Disk;
            std::string Text;
        };
        std::vector<Change> pending;
        size_t bytes = 0;
        for (auto& item : drafts)
        {
            if (!item.is_object() || !item["path"].is_string() || !item["text"].is_string())
                return false;
            const auto& name = item["path"].get_ref<const std::string&>();
            std::string disk;
            auto& text = item["text"].get_ref<std::string&>();
            if (!Read(root, name, disk) || disk.size() > kMaxBytes - bytes || item["base"] != Digest(disk) ||
                disk == text || text.find('\0') != text.npos || !paths.Insert(root / name))
                return false;
            bytes += disk.size();
            if (const auto* weak = Document::OpenDocuments().Find(root / name))
            {
                if (const auto existing = weak->lock(); existing &&
                    (existing->IsDirty() || existing->HasDiskConflict() || existing->GetSavedText() != disk))
                    return false;
            }
            pending.push_back({root / name, std::move(disk), std::move(text)});
        }
        // Keep unopened drafts alive until the scene controller detaches.
        for (auto& change : pending)
        {
            auto doc = Document::Open(change.File, change.Disk);
            doc->SetText(std::move(change.Text));
            m_Retained.push_back(std::move(doc));
        }
        for (const auto& doc : m_Retained)
            doc->Changed().Invoke();
        return true;
    }

private:
    std::vector<std::shared_ptr<Document>> m_Retained;
};
} // namespace GameEngine::Editor::WebPreview
