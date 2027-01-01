#pragma once

#include "Mathematics/Vector2.h"

#include <nlohmann/json_fwd.hpp>
#include <span>
#include <string>
#include <vector>

namespace GameEngine
{
struct CollaborationCursor
{
    std::string Id;
    std::string Name;
    Mathematics::Vector2 Position;
};

namespace Editor
{
/// Transient pointers over the host's current Game View. Sharing the game
/// image grants neither permission to publish a pointer nor a pointer position.
class SessionPointers
{
public:
    bool Enabled() const { return m_Enabled; }
    bool Sharing() const { return m_Share; }
    bool Showing() const { return m_Show; }
    void SetEnabled(bool enabled);
    void Share(bool value) { m_Share = m_Enabled && value; }
    void Show(bool value);
    void Receive(const nlohmann::json& reply);
    void ExtendSync(nlohmann::json& request, const Mathematics::Vector2* point) const;
    std::span<const CollaborationCursor> Others() const { return m_Others; }

private:
    bool m_Enabled = false, m_Share = false, m_Show = true;
    std::vector<CollaborationCursor> m_Others;
};
} // namespace Editor
} // namespace GameEngine
