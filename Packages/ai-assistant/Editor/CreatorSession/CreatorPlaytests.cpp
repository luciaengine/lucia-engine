#include "CreatorPlaytests.h"

#include "AssetCore/GUID.h"
#include "DebugServer/DebugServerReply.h"
#include "Engine/GameUI/GameplayPlaytest.h"
#include "Engine/GameUI/PlaytestFiles.h"
#include "FileSystem/SharedFileRead.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <vector>

namespace GameEngine::CreatorSession::CreatorPlaytests
{
namespace
{
using nlohmann::json;
namespace fs = std::filesystem;
constexpr std::string_view kPlans = "ProjectSettings/Playtests";
constexpr std::string_view kReports = ".lucia/creator-session/playtests";

bool PlanId(const json& value)
{
    if (!value.is_string())
        return false;
    const auto& id = value.get_ref<const std::string&>();
    constexpr std::string_view letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    if (id.empty() || id.size() > 64 || letters.find(id.front()) == std::string_view::npos ||
        id.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") != std::string::npos)
        return false;
    const auto lower = ToLowerAscii(id);
    return lower != "con" && lower != "prn" && lower != "aux" && lower != "nul" &&
           !(lower.size() == 4 && (lower.starts_with("com") || lower.starts_with("lpt")) &&
             lower.back() >= '0' && lower.back() <= '9');
}

bool ReportId(const json& value)
{
    return value.is_string() && value.get_ref<const std::string&>().size() == 32 &&
           value.get_ref<const std::string&>().find_first_not_of("0123456789abcdefABCDEF") == std::string::npos;
}

// Check every path component before descending. Reading a list from a new
// project must not create either a settings directory or a history directory.
bool Directory(const fs::path& project, std::string_view relative, bool create, fs::path& output)
{
    std::error_code error;
    if (project.empty() || !fs::is_directory(project, error))
        return false;
    auto path = project;
    for (const auto& part : fs::path(relative))
    {
        path /= part;
        if (create)
            fs::create_directory(path, error);
        const auto status = fs::symlink_status(path, error);
        if (!create && status.type() == fs::file_type::not_found)
        {
            output.clear();
            return true;
        }
        if (error || !fs::is_directory(status))
            return false;
    }
    output = std::move(path);
    return true;
}

std::string Load(const fs::path& folder, const std::string& id, json& plan, std::string& digest)
{
    const auto path = folder / (id + ".json");
    std::error_code error;
    if (folder.empty() || !fs::is_regular_file(fs::symlink_status(path, error)))
        return "Choose an existing playtest file in this project. Links are unavailable.";
    return PlaytestFiles::Load(path, false, plan, digest);
}

json Describe(const std::string& id, const json& plan, const std::string& digest)
{
    return {{"planId", id}, {"planSha256", digest}, {"stepCount", plan.at("steps").size()},
            {"headless", GameplayPlaytest::Validate(plan, true).empty()}, {"timeoutMs", plan.value("timeoutMs", 10000)}};
}

std::string Inline(const json& request, json& plan, std::string& bytes)
{
    const auto reason = GameplayPlaytest::Validate(request);
    if (!reason.empty())
        return reason;
    plan = {{"steps", request.at("steps")}};
    if (request.contains("timeoutMs"))
        plan["timeoutMs"] = request.at("timeoutMs");
    bytes = plan.dump(2) + "\n";
    if (bytes.size() > 256 * 1024)
        return "Use a playtest of at most 256 KiB.";
    return {};
}
} // namespace

json List(const fs::path& project, const json& request)
{
    fs::path folder;
    if (!Directory(project, kPlans, false, folder))
        return Editor::RefuseRequest("Open a project with an accessible playtest folder.");
    if (request.contains("planId"))
    {
        if (!PlanId(request.at("planId")))
            return Editor::RefuseRequest("Choose a listed plan ID.");
        const auto& id = request.at("planId").get_ref<const std::string&>();
        json plan;
        std::string digest;
        const auto reason = Load(folder, id, plan, digest);
        if (!reason.empty())
            return Editor::RefuseRequest(reason);
        auto detail = Describe(id, plan, digest);
        detail["plan"] = std::move(plan);
        return detail;
    }

    json list = json::array();
    if (!folder.empty())
    {
        std::error_code error;
        for (fs::directory_iterator it(folder, error); !error && it != fs::directory_iterator(); it.increment(error))
        {
            const auto& path = it->path();
            if (path.extension() != ".json")
                continue;
            const auto id = PathToUtf8(path.stem());
            if (!PlanId(id))
                continue;
            if (list.size() >= 128)
                return Editor::RefuseRequest("More than 128 playtests. Read one by ID.");
            json plan;
            std::string digest;
            const auto reason = Load(folder, id, plan, digest);
            if (reason.empty())
                list.push_back(Describe(id, plan, digest));
            else
                list.push_back({{"planId", id}, {"error", reason}});
        }
        if (error)
            return Editor::RefuseRequest("Could not read the playtest folder.");
        std::sort(list.begin(), list.end(), [](const json& a, const json& b) { return a.at("planId") < b.at("planId"); });
    }
    return {{"plans", std::move(list)}};
}

json Save(const fs::path& project, const json& request)
{
    if (!request.contains("planId") || !PlanId(request.at("planId")))
        return Editor::RefuseRequest("Start the ID with a letter. Use up to 64 letters, digits, underscores or hyphens.");
    const auto& id = request.at("planId").get_ref<const std::string&>();
    json plan;
    std::string bytes;
    const auto reason = Inline(request, plan, bytes);
    if (!reason.empty())
        return Editor::RefuseRequest(reason);
    fs::path folder;
    if (!Directory(project, kPlans, true, folder) || !PlaytestFiles::WriteNew(folder / (id + ".json"), bytes))
        return Editor::RefuseRequest("Choose a new playtest ID and a writable project folder.");
    return Describe(id, plan, PlaytestFiles::Digest(bytes));
}

std::string Resolve(const fs::path& project, const json& request, json& plan, std::string& digest)
{
    if (!request.contains("planId") && !request.contains("planSha256"))
    {
        std::string bytes;
        const auto reason = Inline(request, plan, bytes);
        if (reason.empty())
            digest = PlaytestFiles::Digest(bytes);
        return reason;
    }
    if (!request.contains("planId") || !PlanId(request.at("planId")) || !request.contains("planSha256") ||
        !request.at("planSha256").is_string() || request.contains("steps") || request.contains("timeoutMs"))
        return "Supply the reviewed plan ID and SHA-256 together, without inline steps or a deadline.";
    fs::path folder;
    if (!Directory(project, kPlans, false, folder))
        return "Open a project with an accessible playtest folder.";
    const auto reason = Load(folder, request.at("planId").get_ref<const std::string&>(), plan, digest);
    if (!reason.empty())
        return reason;
    return digest == request.at("planSha256").get_ref<const std::string&>() ? "" : "The playtest changed. Review it again before running it.";
}

void Record(const fs::path& project, json& result)
{
    result["schemaVersion"] = 1;
    result["source"] = "editor";
    result["reportId"] = GUID::Generate().ToCompactString();
    fs::path folder;
    const auto name = result.at("reportId").get<std::string>() + ".json";
    if (!Directory(project, kReports, true, folder) ||
        !PlaytestFiles::WriteNew(folder / name, result.dump(2, ' ', false, json::error_handler_t::replace) + "\n"))
    {
        result.erase("reportId");
        result["reportError"] = "Could not save this run. Keep the returned observations.";
    }
}

json Reports(const fs::path& project, const json& request)
{
    fs::path folder;
    if (!Directory(project, kReports, false, folder))
        return Editor::RefuseRequest("Open a project with an accessible playtest history.");
    const auto read = [&](const std::string& id) -> json
    {
        ByteBuffer bytes;
        std::error_code error;
        const auto path = folder / (id + ".json");
        if (folder.empty() || !fs::is_regular_file(fs::symlink_status(path, error)) ||
            !ReadFileBytesShared(path, bytes, 1024 * 1024) || !bytes.Size())
            return nullptr;
        auto report = json::parse(bytes.begin(), bytes.end(), nullptr, false);
        if (!report.is_object() || !report.contains("reportId") || !ReportId(report.at("reportId")) ||
            report.at("reportId").get_ref<const std::string&>() != id ||
            !report.contains("passed") || !report.at("passed").is_boolean() || !report.contains("planSha256") ||
            !report.at("planSha256").is_string() || !report.contains("events") || !report.at("events").is_array())
            return nullptr;
        return report;
    };
    if (request.contains("reportId"))
    {
        if (ReportId(request.at("reportId")))
        {
            auto report = read(request.at("reportId").get_ref<const std::string&>());
            if (!report.is_null())
                return report;
        }
        return Editor::RefuseRequest("Choose a readable playtest report from this project.");
    }

    json list = json::array();
    if (!folder.empty())
    {
        std::vector<std::pair<fs::file_time_type, std::string>> latest;
        std::error_code error;
        for (fs::directory_iterator it(folder, error); !error && it != fs::directory_iterator(); it.increment(error))
        {
            const auto& path = it->path();
            if (path.extension() != ".json" || !fs::is_regular_file(it->symlink_status(error)))
                continue;
            const auto id = PathToUtf8(path.stem());
            if (!ReportId(id))
                continue;
            latest.emplace_back(it->last_write_time(error), id);
            if (latest.size() > 25)
                latest.erase(std::ranges::min_element(latest));
        }
        if (error)
            return Editor::RefuseRequest("Could not read the playtest history.");
        std::ranges::sort(latest, std::greater{});
        for (const auto& entry : latest)
        {
            auto report = read(entry.second);
            if (report.is_null())
            {
                list.push_back({{"reportId", entry.second}, {"error", "Unreadable playtest report."}});
                continue;
            }
            report.erase("events");
            list.push_back(std::move(report));
        }
    }
    return {{"reports", std::move(list)}};
}
} // namespace GameEngine::CreatorSession::CreatorPlaytests
