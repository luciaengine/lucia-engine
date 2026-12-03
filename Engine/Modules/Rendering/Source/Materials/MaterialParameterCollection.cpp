#include "Rendering/Materials/MaterialParameterCollection.h"

#include "Types/Fnv1a.h"

namespace GameEngine::Rendering
{

std::uint64_t MaterialCollectionParameterId(std::string_view collection, std::string_view parameter, bool vector)
{
    auto hash = Hashing::Fnv1a64(collection);
    hash = Hashing::Fnv1a64(std::string_view(vector ? ":vec4:" : ":float:"), hash);
    return Hashing::Fnv1a64(parameter, hash);
}

bool MaterialCollectionOverrides::Set(std::uint64_t key, const std::array<float, 4>& value)
{
    const auto low = static_cast<std::uint32_t>(key);
    const auto high = static_cast<std::uint32_t>(key >> 32);
    for (std::size_t probe = 0; probe < m_Uniforms.size(); ++probe)
    {
        auto& bucket = m_Uniforms[(low + probe) % m_Uniforms.size()];
        if (!bucket.Occupied)
        {
            // Reserve empty buckets so that an absent override terminates early.
            if (m_Count == m_Uniforms.size() / 2)
                return false;
            bucket = {low, high, 1, 0, value};
            ++m_Count;
            return true;
        }
        if (bucket.Low == low && bucket.High == high)
        {
            bucket.Value = value;
            return true;
        }
    }
    return false;
}

} // namespace GameEngine::Rendering
