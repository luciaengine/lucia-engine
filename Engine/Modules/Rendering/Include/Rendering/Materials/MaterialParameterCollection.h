#pragma once

#include "Mathematics/Vector4.h"

#include <array>
#include <cstdint>
#include <string_view>

namespace GameEngine::Rendering
{

// Two 16-byte lanes per bucket, shared with material_collection.glsl. Keys use
// both halves of a 64-bit identifier. Zero in Occupied terminates a lookup.
struct alignas(16) MaterialCollectionBucket
{
    std::uint32_t Low{}, High{}, Occupied{}, Padding{};
    Mathematics::Vector4 Value{};
};

using MaterialCollectionUniforms = std::array<MaterialCollectionBucket, 128>;
static_assert(sizeof(MaterialCollectionBucket) == 32);

std::uint64_t MaterialCollectionParameterId(std::string_view collection, std::string_view parameter,
                                           bool vector);

class MaterialCollectionOverrides
{
public:
    bool Set(std::uint64_t key, const Mathematics::Vector4& value);
    const MaterialCollectionUniforms& GetUniforms() const { return m_Uniforms; }

private:
    MaterialCollectionUniforms m_Uniforms{};
    std::size_t m_Count{};
};

} // namespace GameEngine::Rendering
