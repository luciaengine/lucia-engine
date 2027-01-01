#pragma once

#include "Collaboration/Session/SessionInk.h"
#include "Collaboration/Session/SessionPointers.h"
#include "Mathematics/Vector2.h"

#include <cstdint>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Editor
{
/// Encode a bounded JPEG for the room on a worker. Opaque Game View frames
/// and annotated references use the same size and quality limits.
std::vector<uint8_t> EncodeSessionPreview(std::vector<uint8_t> pixels, uint32_t width, uint32_t height);

struct GameDirection
{
    std::string Id, Author, PeerId, Text, Reply, Caption, Input;
    std::optional<uint64_t> Frame;
    std::optional<Mathematics::Vector2> Point;
    std::vector<uint32_t> FrameTimesMs;
    uint32_t MarkCount = 0;
    bool LiveMarks = false;
    bool SharedOriginal = false;
    std::shared_ptr<const std::vector<uint8_t>> Preview;
    std::shared_ptr<const PenPage> Drawing;
    bool operator==(const GameDirection&) const = default;
};

/// The optional private conversation between an invited player and their host.
/// Only the room client handles credentials. These records live for one session.
class SessionDirections
{
public:
    enum class Role { Offline, Host, Guest };
    enum class Delivery { None, Sending, Delivered, Unconfirmed };

    SessionPointers Pointers;
    SessionInk Ink;

    Role Access() const { return m_Role; }
    uint64_t Version() const { return m_Version; }
    const std::vector<GameDirection>& Lines() const { return m_Lines; }
    const GameDirection* Find(std::string_view id) const;
    Delivery Status() const { return m_Delivery; }
    bool Busy() const { return m_Delivery == Delivery::Sending; }

    // Hosts answer an existing direction. Guests submit with an empty id.
    bool Queue(std::string_view id, std::string_view text);
    void ExtendSync(nlohmann::json& request) const;
    void Receive(const nlohmann::json& lines, Role role);
    bool Next(std::string& operation, nlohmann::json& request);
    void Finish(bool delivered);
    void Clear();

private:
    Role m_Role = Role::Offline;
    uint64_t m_Version = 0;
    std::vector<GameDirection> m_Lines;
    Delivery m_Delivery = Delivery::None;
    std::string m_Text, m_Id, m_Recipient;
    bool m_Sending = false;
};
} // namespace GameEngine::Editor
