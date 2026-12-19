#pragma once

#include "CharacterDocument.h"
#include <cstdint>
#include <vector>

namespace GameEngine::Humanoid
{
class GlbBuilder
{
protected:
    nlohmann::json m_Model;
    std::string m_Data;

    CharacterDocument FinishGlb()
    {
        while (m_Data.size() % 4)
            m_Data.push_back(0);
        const auto length = static_cast<uint32_t>(m_Data.size());
        m_Model["buffers"][0]["byteLength"] = length;
        std::string binary(reinterpret_cast<const char*>(&length), sizeof(length));
        binary.append("BIN\0", 4);
        binary += m_Data;
        return {std::move(m_Model), std::move(binary)};
    }

    template<typename T>
    int Buffer(const std::vector<T>& values, const char* type, int component, size_t stride = 1)
    {
        while (m_Data.size() % 4)
            m_Data.push_back('\0');
        const size_t size = values.size() * sizeof(T);
        const int index = static_cast<int>(m_Model["accessors"].size());
        const auto view = m_Model["bufferViews"].size();
        m_Model["bufferViews"].push_back({{"buffer", 0}, {"byteOffset", m_Data.size()}, {"byteLength", size}});
        m_Model["accessors"].push_back({{"bufferView", view}, {"componentType", component},
                                        {"count", values.size() / stride}, {"type", type}});
        m_Data.append(reinterpret_cast<const char*>(values.data()), size);
        return index;
    }
};
}
