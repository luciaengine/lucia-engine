#pragma once

#include "Mathematics/Vector2.h"

#include <cstdint>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Editor
{
struct PenStroke
{
    uint32_t Color = 0;
    float Width = 0;
    std::vector<Mathematics::Vector2> Points;
    std::vector<float> Sizes;
};

struct PenPage
{
    std::string Peer, Author, Id;
    uint64_t Revision = 0;
    std::shared_ptr<const std::vector<uint8_t>> Picture;
    std::vector<PenStroke> Strokes;
};

/// One volatile page per participant. The sender explicitly starts each
/// page. Closing a drawing or session drops the picture and all strokes.
class SessionInk
{
public:
    uint64_t Epoch() const { return m_Epoch; }
    bool Enabled() const { return m_Enabled; }
    void SetEnabled(bool allowed);
    const std::vector<std::shared_ptr<const PenPage>>& Pages() const { return m_Pages; }
    uint64_t Version() const { return m_Version; }

    std::string Begin(std::vector<uint8_t> jpeg);
    bool Draw(std::string_view page, const std::vector<PenStroke>& strokes);
    void Stop(std::string_view page);
    bool Sharing(std::string_view page) const;
    void ExtendSync(nlohmann::json& request) const;
    void Receive(const nlohmann::json& response);

    static constexpr size_t MaxStrokes = 128;
    static std::shared_ptr<const std::vector<uint8_t>> DecodePicture(std::string_view encoded);
    static nlohmann::json Pack(std::span<const PenStroke> strokes);
    static std::optional<std::vector<PenStroke>> Unpack(const nlohmann::json& data);

private:
    bool m_Enabled = false;
    uint64_t m_Epoch = 0;
    uint64_t m_Version = 0;
    uint64_t m_Ack = 0;
    PenPage m_Own;
    std::vector<std::shared_ptr<const PenPage>> m_Pages;
};
} // namespace GameEngine::Editor
