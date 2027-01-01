#include "Collaboration/Session/SessionInk.h"

#include "AssetCore/GUID.h"
#include "Image/ImageHeader.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <nlohmann/json.hpp>

namespace GameEngine::Editor
{
namespace
{
using nlohmann::json;

constexpr size_t kMaxPoints = 8192;

// The brush palette in the wire format pairs 0xAABBGGRR with CSS RGB digits.
struct ColorPair { uint32_t Packed; std::string_view Hex; };
constexpr std::array kPalette{
    ColorPair{0xff52cbffu, "ffcb52"}, ColorPair{0xffddf953u, "53f9dd"},
    ColorPair{0xffa465ffu, "ff65a4"}, ColorPair{0xffffffffu, "ffffff"}};

bool ValidPicture(const std::vector<uint8_t>& jpeg)
{
    if (jpeg.empty() || jpeg.size() > 192 * 1024 || Image::ReadImageFileFormat(jpeg) != Image::ImageFileFormat::Jpeg)
        return false;
    const auto header = Image::ReadImageHeader(jpeg);
    return header.Valid && header.WithinDecoderLimits && header.Width <= 1536 && header.Height <= 1536;
}

bool ValidText(const std::string& text, size_t limit)
{
    return !TrimWhitespaceView(text).empty() && text.size() <= limit &&
        std::ranges::none_of(text, [](unsigned char ch) { return ch < 32 || ch == 127; });
}
} // namespace

std::shared_ptr<const std::vector<uint8_t>> SessionInk::DecodePicture(std::string_view encoded)
{
    if (encoded.size() > 256 * 1024)
        return {};
    auto bytes = Base64Decode(encoded);
    if (!bytes || !ValidPicture(*bytes))
        return {};
    return std::make_shared<const std::vector<uint8_t>>(std::move(*bytes));
}

json SessionInk::Pack(std::span<const PenStroke> strokes)
{
    if (strokes.size() > MaxStrokes)
        return nullptr;
    json encoded = json::array();
    size_t count = 0;
    for (const auto& stroke : strokes)
    {
        const auto color = std::ranges::find(kPalette, stroke.Color, &ColorPair::Packed);
        count += stroke.Points.size();
        if (color == kPalette.end() || count > kMaxPoints || stroke.Points.empty() ||
            !(stroke.Width >= 0.001f && stroke.Width <= 0.03f) ||
            (!stroke.Sizes.empty() && stroke.Sizes.size() != stroke.Points.size()))
            return nullptr;

        // Two big-endian unsigned coordinates and a width multiplier (128 = 1).
        std::vector<uint8_t> bytes;
        bytes.reserve(stroke.Points.size() * 5);
        for (size_t i = 0; i < stroke.Points.size(); ++i)
        {
            for (float axis : stroke.Points[i].v)
            {
                if (!(axis >= 0 && axis <= 1))
                    return nullptr;
                const auto n = static_cast<uint16_t>(std::lround(axis * 65535.0f));
                bytes.push_back(static_cast<uint8_t>(n >> 8));
                bytes.push_back(static_cast<uint8_t>(n));
            }
            const float size = stroke.Sizes.empty() ? 1.0f : stroke.Sizes[i];
            if (!(size > 0 && size <= 255.0f / 128.0f))
                return nullptr;
            bytes.push_back(static_cast<uint8_t>(std::lround(size * 128.0f)));
        }
        encoded.push_back({{"color", color->Hex}, {"width", std::lround(stroke.Width * 10000.0f)},
                           {"points", Base64Encode(bytes)}});
    }
    return encoded;
}

std::optional<std::vector<PenStroke>> SessionInk::Unpack(const json& data)
{
    if (!data.is_array() || data.size() > MaxStrokes)
        return {};
    std::vector<PenStroke> strokes;
    size_t count = 0;
    for (const auto& entry : data)
    {
        if (!entry.is_object() || !entry.contains("points") || !entry.at("points").is_string() ||
            !entry.contains("width") || !entry.at("width").is_number_integer() ||
            !entry.contains("color") || !entry.at("color").is_string())
            return {};
        const auto& encoded = entry.at("points").get_ref<const std::string&>();
        const auto color = std::ranges::find(kPalette, entry.at("color").get_ref<const std::string&>(), &ColorPair::Hex);
        const auto width = entry.at("width").get<double>();
        if (color == kPalette.end() || width < 10 || width > 300 || encoded.size() > 56 * 1024)
            return {};
        const auto bytes = Base64Decode(encoded);
        if (!bytes || bytes->empty() || bytes->size() % 5 || (count += bytes->size() / 5) > kMaxPoints)
            return {};
        PenStroke stroke{color->Packed, static_cast<float>(width / 10000.0), {}, {}};
        const auto axis = [&](size_t i) { return ((*bytes)[i] * 256 + (*bytes)[i + 1]) / 65535.0f; };
        for (size_t i = 0; i < bytes->size(); i += 5)
        {
            stroke.Points.emplace_back(axis(i), axis(i + 2));
            stroke.Sizes.push_back((*bytes)[i + 4] / 128.0f);
        }
        strokes.push_back(std::move(stroke));
    }
    return strokes;
}

void SessionInk::SetEnabled(bool allowed)
{
    if (m_Enabled == allowed)
        return;
    ++m_Epoch;
    m_Enabled = allowed;
    ++m_Version;
    m_Pages.clear();
    m_Own = {};
    m_Ack = 0;
}

std::string SessionInk::Begin(std::vector<uint8_t> jpeg)
{
    if (!m_Enabled || !m_Own.Id.empty() || !ValidPicture(jpeg))
        return {};
    m_Own.Id = GUID::Generate().ToCompactString();
    m_Own.Picture = std::make_shared<const std::vector<uint8_t>>(std::move(jpeg));
    m_Own.Revision = 1;
    return m_Own.Id;
}

bool SessionInk::Sharing(std::string_view page) const
{
    return m_Enabled && !page.empty() && m_Own.Id == page;
}

bool SessionInk::Draw(std::string_view page, const std::vector<PenStroke>& strokes)
{
    if (!Sharing(page))
        return false;
    ++m_Own.Revision;
    m_Own.Strokes = strokes;
    return true;
}

void SessionInk::Stop(std::string_view page)
{
    if (Sharing(page))
    {
        m_Own = {};
        m_Ack = 0;
    }
}

void SessionInk::ExtendSync(json& request) const
{
    if (!m_Enabled)
        return;
    request["receiveInk"] = true;
    auto& known = request["knownInk"] = json::array();
    for (const auto& page : m_Pages)
        known.push_back({{"peer", page->Peer}, {"page", page->Id}, {"revision", page->Revision}});
    if (!m_Own.Picture)
        return;
    request["drawing"] = m_Own.Id;
    if (m_Own.Revision == m_Ack)
        return;
    auto strokes = Pack(m_Own.Strokes);
    if (!strokes.is_array())
    {
        request.erase("drawing");
        return;
    }
    auto& ink = request["ink"];
    ink = {{"page", m_Own.Id}, {"revision", m_Own.Revision}, {"strokes", std::move(strokes)}};
    if (!m_Ack)
        ink["jpeg"] = Base64Encode(*m_Own.Picture);
}

void SessionInk::Receive(const json& response)
{
    if (!m_Enabled || !response.contains("ink") || !response.at("ink").is_array() || response.at("ink").size() > 12)
        return SetEnabled(false);

    m_Ack = 0;
    if (response.contains("inkAck"))
    {
        const auto& ack = response.at("inkAck");
        if (ack.contains("page") && ack.at("page") == m_Own.Id && ack.contains("revision") &&
            ack.at("revision").is_number_unsigned() && ack.at("revision").get<uint64_t>() <= m_Own.Revision)
            m_Ack = ack.at("revision").get<uint64_t>();
    }

    std::vector<std::shared_ptr<const PenPage>> next;
    for (const auto& entry : response.at("ink"))
    {
        try
        {
            auto page = std::make_shared<PenPage>();
            page->Peer = entry.at("peer").get<std::string>();
            page->Author = entry.at("author").get<std::string>();
            page->Id = entry.at("page").get<std::string>();
            if (!ValidText(page->Peer, 64) || !ValidText(page->Author, 192) || !ValidText(page->Id, 64) ||
                !entry.at("revision").is_number_integer() || entry.at("revision").get<double>() < 1 ||
                entry.at("revision").get<double>() > 9007199254740991.0 ||
                std::ranges::find(next, page->Peer, &PenPage::Peer) != next.end())
                continue;
            page->Revision = entry.at("revision").get<uint64_t>();
            const auto prior = std::ranges::find(m_Pages, page->Peer, &PenPage::Peer);
            if (prior != m_Pages.end() && (*prior)->Id == page->Id && (*prior)->Author == page->Author)
            {
                if ((*prior)->Revision >= page->Revision)
                {
                    next.push_back(*prior);
                    continue;
                }
                page->Picture = (*prior)->Picture;
            }
            else
            {
                if (!entry.contains("jpeg"))
                    continue;
                page->Picture = DecodePicture(entry.at("jpeg").get_ref<const std::string&>());
                if (!page->Picture)
                    continue;
            }
            auto strokes = Unpack(entry.at("strokes"));
            if (!strokes)
                continue;
            page->Strokes = std::move(*strokes);
            next.push_back(std::move(page));
        }
        catch (const json::exception&)
        {
            continue;
        }
    }
    if (next != m_Pages)
    {
        m_Pages = std::move(next);
        ++m_Version;
    }
}
} // namespace GameEngine::Editor
