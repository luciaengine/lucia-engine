#include "CreatorSession/CreatorPins.h"

#include "CreatorSession/CreatorSessionState.h"
#include "Projects/Creator/ProjectBlobStore.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <unordered_map>

namespace GameEngine::CreatorSession::Pins
{
bool IsPhoto(const std::string& ext)
{
    return ext == ".jpg" || ext == ".jpeg" || ext == ".png" || ext == ".webp" || ext == ".bmp" || ext == ".gif";
}

bool IsVideo(const std::string& ext)
{
    return ext == ".mp4" || ext == ".mov" || ext == ".webm" || ext == ".m4v";
}

namespace
{
using json = nlohmann::json;
namespace Blobs = Editor::ProjectBlobs;

bool Valid(const ReviewPin& pin)
{
    if (pin.Scene.empty() || !pin.Position.IsFinite() || TrimWhitespaceView(pin.Author).empty() ||
        pin.Author.size() > 128 || pin.Text.size() > 8192 || pin.Link.size() > 2048 ||
        (TrimWhitespaceView(pin.Text).empty() && pin.File.empty() && pin.Link.empty()))
        return false;
    if (!pin.Link.empty())
    {
        if (!pin.Link.starts_with("https://") || pin.Link.find_first_of("\\ \t\r\n") != std::string::npos ||
            pin.Link.find('\0') != std::string::npos)
            return false;
        const auto address = std::string_view(pin.Link).substr(8);
        const auto host = address.substr(0, address.find_first_of("/?#"));
        if (host.empty() || host.find('@') != std::string_view::npos)
            return false;
    }
    if (pin.Preview.empty() != pin.FrameTimesMs.empty())
        return false;
    if (!pin.Preview.empty() && (pin.File.empty() || !Blobs::IsDigest(pin.Preview) ||
        pin.FrameTimesMs.size() > 6 || !std::ranges::is_sorted(pin.FrameTimesMs) || pin.FrameTimesMs.back() > 120000))
        return false;
    if (pin.File.empty())
        return pin.Digest.empty() && !pin.Page;
    if (!Blobs::IsDigest(pin.Digest) || pin.File.size() > 255 || pin.File == "." || pin.File == ".." ||
        pin.File.find_first_of("/\\:\n\r\t") != std::string::npos || pin.File.find('\0') != std::string::npos)
        return false;
    return !pin.Page || (pin.Page > 0 && pin.Page <= 100000 &&
                         LowerCaseExtension(PathFromUtf8(pin.File)) == ".pdf");
}

json Location(const Mathematics::WorldPosition& point)
{
    return {point.X, point.Y, point.Z};
}

Mathematics::WorldPosition ReadLocation(const json& values)
{
    return {values.at(0).get<double>(), values.at(1).get<double>(), values.at(2).get<double>()};
}
} // namespace

std::string Place(CreatorSession& session, const ReviewPin& pin, std::string source)
{
    if (!Valid(pin))
        return {};
    const auto& text = !TrimWhitespaceView(pin.Text).empty() ? pin.Text : !pin.File.empty() ? pin.File : pin.Link;
    return session.Record("pin", pin.Author, std::move(source), text,
        {{"scene", pin.Scene}, {"frame", pin.Frame}, {"point", Location(pin.Position)}, {"task", pin.Task},
         {"file", pin.File}, {"digest", pin.Digest}, {"page", pin.Page}, {"link", pin.Link},
         {"preview", pin.Preview}, {"frameTimesMs", pin.FrameTimesMs}});
}

std::vector<ReviewPin> ForScene(const CreatorTimeline& history, const std::string& scene)
{
    std::vector<ReviewPin> result;
    std::unordered_map<std::string, size_t> index;
    for (const auto& event : history.Entries())
    {
        if (event.Kind != "pin" && event.Kind != "pinChange")
            continue;
        const auto& data = event.Details;
        try
        {
            if (data.at("scene") != scene)
                continue;
            if (event.Kind == "pin")
            {
                ReviewPin pin;
                pin.Scene = scene;
                pin.Id = pin.Latest = event.Id;
                pin.Author = event.Author;
                pin.Text = event.Summary;
                pin.Frame = data.at("frame").get<uint64_t>();
                pin.Position = ReadLocation(data.at("point"));
                pin.Task = data.at("task").get<bool>();
                pin.File = data.at("file").get<std::string>();
                pin.Digest = data.at("digest").get<std::string>();
                pin.Page = data.at("page").get<int>();
                pin.Link = data.at("link").get<std::string>();
                pin.Preview = data.value("preview", std::string{});
                pin.FrameTimesMs = data.value("frameTimesMs", std::vector<uint32_t>{});
                if (Valid(pin) && index.emplace(pin.Id, result.size()).second)
                    result.push_back(std::move(pin));
                continue;
            }
            const auto found = index.find(data.at("pin").get<std::string>());
            if (found == index.end())
                continue;
            auto& pin = result[found->second];
            if (pin.Latest != event.Parent)
                continue;
            const auto& action = data.at("action");
            if (action == "move")
            {
                const auto point = ReadLocation(data.at("point"));
                if (!point.IsFinite())
                    continue;
                pin.Frame = data.at("frame").get<uint64_t>();
                pin.Position = point;
            }
            else if (action == "reply")
                pin.Replies.push_back(event.Id);
            else if (action == "resolve" || action == "reopen")
                pin.Resolved = action == "resolve";
            else if (action == "remove" || action == "restore")
                pin.Removed = action == "remove";
            else
                continue;
            pin.Latest = event.Id;
        }
        catch (const json::exception&)
        {
            // A malformed event must not hide other pins in the scene.
        }
    }
    return result;
}

std::string Change(CreatorSession& session, const ReviewPin& pin, Action action, std::string author,
                   std::string reply, Mathematics::WorldPosition position, uint64_t frame)
{
    const auto pins = ForScene(session.Timeline(), pin.Scene);
    const auto current = std::ranges::find(pins, pin.Id, &ReviewPin::Id);
    if (current == pins.end() || current->Latest != pin.Latest || current->Removed != (action == Action::Restore) ||
        TrimWhitespaceView(author).empty() || author.size() > 128)
        return {};
    json data{{"scene", pin.Scene}, {"pin", pin.Id}};
    std::string summary;
    switch (action)
    {
    case Action::Move:
        if (!position.IsFinite())
            return {};
        data["action"] = "move";
        data["point"] = Location(position);
        data["frame"] = frame;
        summary = "Moved pin";
        break;
    case Action::Reply:
        if (TrimWhitespaceView(reply).empty() || reply.size() > 8192)
            return {};
        data["action"] = "reply";
        summary = std::move(reply);
        break;
    case Action::Resolve:
    case Action::Reopen:
        if (current->Resolved == (action == Action::Resolve))
            return {};
        data["action"] = current->Resolved ? "reopen" : "resolve";
        summary = current->Resolved ? "Reopened pin" : "Resolved pin";
        break;
    case Action::Remove:
    case Action::Restore:
        data["action"] = current->Removed ? "restore" : "remove";
        summary = current->Removed ? "Restored pin" : "Removed pin";
        break;
    }
    return session.Record("pinChange", std::move(author), "Game View", std::move(summary), std::move(data), pin.Latest);
}
} // namespace GameEngine::CreatorSession::Pins
