#include "Collaboration/Session/SessionDirections.h"

#include "AssetCore/GUID.h"
#include "Editor/Registries/DebugRequestGateRegistry.h"
#include "Image/Encode.h"
#include "Image/ImageHeader.h"
#include "Image/Resample.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <nlohmann/json.hpp>

namespace GameEngine::Editor
{
namespace
{
using nlohmann::json;

bool ValidText(const std::string& value, size_t limit)
{
    return !TrimWhitespaceView(value).empty() && value.size() <= limit &&
        std::ranges::none_of(value, [](unsigned char ch) {
            return (ch < 32 && ch != '\n' && ch != '\t') || ch == 127;
        });
}

bool ReadPreview(const json& reference, GameDirection& line, const GameDirection* previous)
{
    const auto kind = reference.at("kind").get<std::string>();
    if (kind == "image")
        line.Caption = "Reference image";
    else if (kind == "video")
    {
        const auto& times = reference.at("timesMs");
        if (!times.is_array() || times.size() != 6)
            return false;
        line.Caption = "Clip frames in ms, left to right across each row";
        int last = -1;
        for (const auto& time : times)
        {
            if (!time.is_number_integer() || time.get<double>() <= last || time.get<double>() > 120000)
                return false;
            last = time.get<int>();
            line.FrameTimesMs.push_back(static_cast<uint32_t>(last));
            line.Caption += "  " + std::to_string(last);
        }
    }
    else
        return false;
    if (reference.contains("point"))
    {
        const auto& point = reference.at("point");
        if (!point.is_array() || point.size() != 2 || !point[0].is_number() || !point[1].is_number())
            return false;
        const double x = point[0].get<double>();
        const double y = point[1].get<double>();
        if (!std::isfinite(x) || !std::isfinite(y) || x < 0 || x > 1 || y < 0 || y > 1)
            return false;
        line.Point.emplace(static_cast<float>(x), static_cast<float>(y));
        line.Caption += std::format(". Focus at {:.0f}% from the left and {:.0f}% from the top.", x * 100, y * 100);
    }
    if (reference.contains("frame"))
    {
        const auto& frame = reference.at("frame");
        if (!frame.is_number_integer() || frame.get<double>() < 0 || frame.get<double>() > 9007199254740991.0)
            return false;
        line.Frame = frame.get<uint64_t>();
    }
    if (reference.contains("markCount"))
    {
        const auto& count = reference.at("markCount");
        const auto mode = reference.at("penMode").get<std::string>();
        if (!count.is_number_integer() || count.get<double>() < 1 || count.get<double>() > SessionInk::MaxStrokes ||
            (mode != "send" && mode != "live"))
            return false;
        line.MarkCount = count.get<uint32_t>();
        line.LiveMarks = mode == "live";
        line.Caption += std::format(" · {} {} · {}", line.MarkCount, line.MarkCount == 1 ? "stroke" : "strokes",
                                    line.LiveMarks ? "Live" : "On send");
    }
    else if (reference.contains("penMode") || reference.contains("shareOriginal"))
        return false;
    if (reference.contains("shareOriginal"))
    {
        if (reference.at("shareOriginal") != true)
            return false;
        line.SharedOriginal = true;
        line.Caption += " · Original included";
    }

    // Only one new preview is transferred per poll. A repeated id can use its
    // earlier bytes while all author and content fields remain identical.
    if (!reference.contains("jpeg"))
    {
        if (reference.contains("originalJpeg") || reference.contains("strokes"))
            return false;
        if (previous && line.PeerId == previous->PeerId && line.Author == previous->Author &&
            line.Text == previous->Text && line.Caption == previous->Caption && line.Input == previous->Input &&
            line.Frame == previous->Frame && line.Point == previous->Point)
        {
            line.Preview = previous->Preview;
            line.Drawing = previous->Drawing;
        }
        return true;
    }
    if (line.SharedOriginal != reference.contains("originalJpeg") || (line.MarkCount != 0) != reference.contains("strokes"))
        return false;
    line.Preview = SessionInk::DecodePicture(reference.at("jpeg").get_ref<const std::string&>());
    if (!line.Preview)
        return false;
    if (line.MarkCount)
    {
        auto strokes = SessionInk::Unpack(reference.at("strokes"));
        if (!strokes || strokes->size() != line.MarkCount)
            return false;
        auto page = std::make_shared<PenPage>();
        page->Strokes = std::move(*strokes);
        if (line.SharedOriginal)
        {
            page->Picture = SessionInk::DecodePicture(reference.at("originalJpeg").get_ref<const std::string&>());
            if (!page->Picture)
                return false;
            const auto original = Image::ReadImageHeader(*page->Picture);
            const auto preview = Image::ReadImageHeader(*line.Preview);
            if (original.Width != preview.Width || original.Height != preview.Height)
                return false;
        }
        line.Drawing = std::move(page);
    }
    return true;
}
} // namespace

const GameDirection* SessionDirections::Find(std::string_view id) const
{
    const auto found = std::ranges::find(m_Lines, id, &GameDirection::Id);
    return found == m_Lines.end() ? nullptr : &*found;
}

void SessionDirections::ExtendSync(json& request) const
{
    request["receiveDirections"] = true;
    auto received = json::array();
    for (const auto& line : m_Lines)
        if (line.Preview)
            received.push_back(line.Id);
    request["received"] = std::move(received);
}

void SessionDirections::Receive(const json& lines, Role role)
{
    if (role == Role::Offline || !lines.is_array() || lines.size() > 12)
        return Clear();
    std::vector<GameDirection> next;
    for (const auto& entry : lines)
    {
        try
        {
            GameDirection line;
            line.Id = entry.at("id").get<std::string>();
            line.Text = entry.at("text").get<std::string>();
            if (line.Id.size() != 32 || line.Id.find_first_not_of("abcdef0123456789") != std::string::npos ||
                !ValidText(line.Text, 8000) || std::ranges::find(next, line.Id, &GameDirection::Id) != next.end())
                continue;
            if (role == Role::Host)
            {
                line.Author = entry.at("author").get<std::string>();
                line.PeerId = entry.at("peerId").get<std::string>();
                if (!ValidText(line.Author, 192) || line.Author.find_first_of("\n\t") != std::string::npos ||
                    !ValidText(line.PeerId, 80))
                    continue;
                if (entry.contains("input"))
                {
                    line.Input = entry.at("input").get<std::string>();
                    if (line.Input != "Keyboard" && line.Input != "Controller" && line.Input != "Voice" && line.Input != "Mixed")
                        continue;
                }
                if (entry.contains("reference") && !ReadPreview(entry.at("reference"), line, Find(line.Id)))
                    continue;
            }
            else if (entry.contains("reply"))
            {
                line.Reply = entry.at("reply").get<std::string>();
                if (!ValidText(line.Reply, 8000))
                    continue;
            }
            next.push_back(std::move(line));
        }
        catch (const json::exception&)
        {
            // A malformed line from the relay must not suppress other participants.
        }
    }
    if (m_Role != role)
        Clear();
    if (m_Role != role || m_Lines != next)
    {
        m_Role = role;
        m_Lines = std::move(next);
        ++m_Version;
    }
}

bool SessionDirections::Queue(std::string_view id, std::string_view text)
{
    if (DebugInputScope::Active() || Busy() || m_Role == Role::Offline)
        return false;
    const auto* recipient = Find(id);
    if (m_Role == Role::Host && !recipient)
        return false;
    if (m_Role == Role::Guest && (!id.empty() ||
        std::ranges::any_of(m_Lines, [](const auto& line) { return line.Reply.empty(); })))
        return false;
    const std::string message(TrimWhitespaceView(text));
    if (!ValidText(message, 2000))
        return false;
    m_Id = id;
    m_Text = message;
    m_Recipient = recipient ? recipient->PeerId : std::string{};
    m_Delivery = Delivery::Sending;
    return true;
}

bool SessionDirections::Next(std::string& operation, json& request)
{
    if (!Busy() || m_Sending)
        return false;
    const auto* recipient = Find(m_Id);
    if (m_Role == Role::Host && (!recipient || recipient->PeerId != m_Recipient))
    {
        Finish(false);
        return false;
    }
    m_Sending = true;
    operation = m_Role == Role::Host ? "answer" : "direction";
    request = {{"text", m_Text}};
    if (m_Role == Role::Host)
        request["id"] = m_Id;
    else
        request["requestId"] = GUID::Generate().ToCompactString();
    return true;
}

void SessionDirections::Finish(bool delivered)
{
    if (!Busy())
        return;
    if (delivered && m_Role == Role::Host)
    {
        std::erase_if(m_Lines, [&](const auto& item) { return item.Id == m_Id; });
        ++m_Version;
    }
    m_Delivery = delivered ? Delivery::Delivered : Delivery::Unconfirmed;
    m_Sending = false;
    m_Id.clear();
    m_Recipient.clear();
    m_Text.clear();
}

void SessionPointers::SetEnabled(bool enabled)
{
    m_Enabled = enabled;
    if (!enabled)
    {
        m_Share = false;
        m_Show = true;
        m_Others.clear();
    }
}

void SessionPointers::Show(bool value)
{
    m_Show = value;
    if (!value)
        m_Others.clear();
}

void SessionPointers::Receive(const json& reply)
{
    m_Others.clear();
    const auto list = reply.find("gameCursors");
    if (!m_Enabled || !m_Show || list == reply.end() || !list->is_array() || list->size() > 12)
        return;
    for (const auto& peer : *list)
    {
        if (!peer.is_object() || !peer.contains("id") || !peer.at("id").is_string() ||
            !peer.contains("name") || !peer.at("name").is_string() ||
            !peer.contains("x") || !peer.at("x").is_number() || !peer.contains("y") || !peer.at("y").is_number())
            continue;
        const auto& id = peer.at("id").get_ref<const std::string&>();
        const auto& name = peer.at("name").get_ref<const std::string&>();
        const auto x = peer.at("x").get<double>(), y = peer.at("y").get<double>();
        if (ValidText(name, 192) && ValidText(id, 80) && name.find_first_of("\n\r\t") == std::string::npos &&
            x >= 0.0 && x <= 1.0 && y >= 0.0 && y <= 1.0)
            m_Others.push_back({id, name, {static_cast<float>(x), static_cast<float>(y)}});
    }
}

void SessionPointers::ExtendSync(json& request, const Mathematics::Vector2* point) const
{
    if (!m_Enabled)
        return;
    if (m_Show)
        request["seePointers"] = true;
    if (m_Share && point && point->x >= 0.0f && point->x <= 1.0f && point->y >= 0.0f && point->y <= 1.0f)
        request["gameCursor"] = {{"x", point->x}, {"y", point->y}};
}

void SessionDirections::Clear()
{
    if (m_Role != Role::Offline)
        ++m_Version;
    m_Role = Role::Offline;
    m_Delivery = Delivery::None;
    m_Lines.clear();
    m_Id.clear();
    m_Recipient.clear();
    m_Text.clear();
    m_Sending = false;
}

std::vector<uint8_t> EncodeSessionPreview(std::vector<uint8_t> pixels, uint32_t width, uint32_t height)
{
    constexpr size_t kMaxJpeg = 192 * 1024;
    if (!width || !height || width > 4096 || height > 4096 || pixels.size() != static_cast<size_t>(width) * height * 4)
        return {};
    // Composite over the panel so fully transparent RGB never reaches another user.
    for (size_t i = 0; i < pixels.size(); i += 4)
    {
        const auto alpha = pixels[i + 3];
        if (alpha == 255)
            continue;
        for (size_t c = i; c < i + 3; ++c)
            pixels[c] = static_cast<uint8_t>((alpha * pixels[c] + (255 - alpha) * 32 + 127) / 255);
        pixels[i + 3] = 255;
    }

    for (const auto edge : {1152u, 768u})
    {
        if (std::max(width, height) > edge)
        {
            auto scaled = Image::ResampleToLongEdge(pixels, width, height, edge, Image::ResampleColorSpace::Srgb);
            if (!scaled.Valid)
                return {};
            width = scaled.Width;
            height = scaled.Height;
            pixels = std::move(scaled.Pixels);
        }
        for (const int quality : {84, 64, 42})
        {
            auto bytes = Image::EncodeJpeg(pixels, width, height, quality);
            if (bytes.size() <= kMaxJpeg)
                return bytes;
        }
    }
    return {};
}
} // namespace GameEngine::Editor
