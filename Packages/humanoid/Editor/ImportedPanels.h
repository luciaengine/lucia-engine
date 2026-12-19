#pragma once

#include "FabricInspection.h"
#include "Types/StringUtils.h"
#include "Types/Types.h"
#include <cstring>
#include <nlohmann/json.hpp>
#include <array>
#include <map>
#include <vector>

namespace GameEngine::Humanoid
{
// Each corner names the directed edge to the next corner of its triangle.
// Keep the original streams intact so removing any seam is lossless.
struct ImportedPanels
{
    using Json = nlohmann::json;
    struct Vertex
    {
        float Data[6];
        int Anchor = -1;
    };
    struct Panel
    {
        std::vector<Vertex> Points;
        std::vector<uint32> Corners;

        void Read(const Json& stored)
        {
            if (!stored.contains("vertices") || !stored.at("vertices").is_string() ||
                !stored.contains("indices") || !stored.at("indices").is_string())
                return;
            auto raw = Base64Decode(stored.at("vertices").get_ref<const std::string&>());
            auto faces = Base64Decode(stored.at("indices").get_ref<const std::string&>());
            if (!raw || !faces || raw->empty() || raw->size()%24 || raw->size()>24000000 ||
                faces->empty() || faces->size()%12 || faces->size()>24000000)
                return;
            std::vector<uint32> indices(faces->size()/4);
            std::memcpy(indices.data(),faces->data(),faces->size());
            for (auto index : indices)
                if (index >= raw->size()/24)
                    return;
            Points.resize(raw->size()/24);
            for (size_t i = 0; i < Points.size(); ++i)
            {
                std::memcpy(Points[i].Data,raw->data()+24*i,24);
                for (auto f : Points[i].Data)
                    if (!(std::abs(f) <= 5.f))
                        return;
            }
            Corners = std::move(indices);
        }

        uint32 End(int edge, bool second) const
        {
            return Corners[second ? edge/3*3+(edge+1)%3 : edge];
        }
    };
    std::array<Panel,FabricInspection::Names.size()> Layers;
    bool Valid = true;

    explicit ImportedPanels(const Json& library)
    {
        for (size_t i = 0; i < Layers.size(); ++i)
            if (library.contains(FabricInspection::Names[i]))
                Layers[i].Read(library.at(FabricInspection::Names[i]));
        using Key = std::pair<int,uint32>;
        std::map<Key,Key> parent;
        auto root = [&](Key k) {
            while (parent.at(k) != k)
            {
                parent.at(k) = parent.at(parent.at(k));
                k = parent.at(k);
            }
            return k;
        };
        for (int i = 0; i < int(Layers.size()); ++i)
        {
            if (Layers[i].Corners.empty())
                continue;
            const auto& layer = library.at(FabricInspection::Names[i]);
            if (!layer.contains("stitches") || !layer.at("stitches").is_array())
                continue;
            for (const auto& pair : layer.at("stitches"))
            {
                if (!pair.is_array() || pair.size() != 4 || !pair[0].is_number_integer() ||
                    !pair[1].is_number_integer() || !pair[2].is_boolean() || !pair[3].is_number_integer() ||
                    pair[3] < 0 || pair[3] >= Layers.size())
                    continue;
                const int j = pair[3].get<int>();
                if (pair[0] < 0 || pair[0] >= Layers[i].Corners.size() ||
                    pair[1] < 0 || pair[1] >= Layers[j].Corners.size())
                    continue;
                for (bool end : {false,true})
                {
                    const Key a{i,Layers[i].End(pair[0].get<int>(),end)};
                    const Key b{j,Layers[j].End(pair[1].get<int>(),end != pair[2].get<bool>())};
                    parent.try_emplace(a,a);
                    parent.try_emplace(b,b);
                    const auto x = root(a), y = root(b);
                    parent[std::max(x,y)] = std::min(x,y);
                }
            }
        }
        if (parent.empty())
            return;

        // A junction has one mean position and one skin binding regardless
        // of the order in which the user sewed the panels.
        std::map<Key,glm::vec4> sums;
        for (const auto& [key,unused] : parent)
        {
            const auto* v = Layers[key.first].Points[key.second].Data;
            sums.try_emplace(root(key),0.f).first->second += glm::vec4(v[0],v[1],v[2],1);
        }
        for (int i = 0; i < int(Layers.size()); ++i)
        {
            const auto& layer = Layers[i];
            for (size_t e = 0; e < layer.Corners.size(); e+=3)
            {
                glm::vec3 before[3], after[3];
                bool touched = false;
                for (int k = 0; k < 3; ++k)
                {
                    const Key key{i,layer.Corners[e+k]};
                    const auto* v = layer.Points[key.second].Data;
                    before[k] = after[k] = glm::vec3(v[0],v[1],v[2]);
                    if (parent.contains(key))
                    {
                        const auto sum = sums.at(root(key));
                        after[k] = glm::vec3(sum)/sum.w;
                        touched = true;
                    }
                }
                auto area = [](const glm::vec3* p) {
                    return glm::length(glm::cross(p[1]-p[0],p[2]-p[0]));
                };
                if (touched && area(after) < area(before)*.0001f)
                {
                    Valid = false;
                    return;
                }
            }
        }
        for (const auto& [key,unused] : parent)
        {
            auto& v = Layers[key.first].Points[key.second];
            const auto owner = root(key);
            const auto sum = sums.at(owner);
            for (int k = 0; k < 3; ++k)
                v.Data[k] = sum[k]/sum.w;
            v.Anchor = owner.first;
        }
    }
};
}
