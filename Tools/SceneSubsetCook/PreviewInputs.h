#pragma once

#include "Mathematics/WorldPosition.h"

#include <nlohmann/json.hpp>

#include <array>
#include <cmath>
#include <stdexcept>
#include <string>
#include <string_view>

namespace GameEngine::Tools
{

template <std::size_t Count>
std::array<double, Count> ReadPreviewTuple(const nlohmann::json& values, std::string_view field)
{
    if (!values.is_array() || values.size() != Count)
        throw std::invalid_argument(std::string(field) + " must contain " + std::to_string(Count) + " numbers");
    std::array<double, Count> result{};
    for (std::size_t index = 0; index < result.size(); ++index)
    {
        if (!values[index].is_number())
            throw std::invalid_argument(std::string(field) + " must contain only numbers");
        result[index] = values[index].get<double>();
        if (!std::isfinite(result[index]))
            throw std::invalid_argument(std::string(field) + " requires finite numbers");
    }
    return result;
}

inline Mathematics::WorldPosition ReadPreviewWorldPoint(const nlohmann::json& values, std::string_view field)
{
    const auto [x, y, z] = ReadPreviewTuple<3>(values, field);
    return {x, y, z};
}

inline bool IsFinitePreviewVector(const Mathematics::Vector3& vector)
{
    return std::isfinite(vector.x) && std::isfinite(vector.y) && std::isfinite(vector.z);
}

} // namespace GameEngine::Tools
