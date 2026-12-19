#pragma once

#include "Assets/ModelAsset.h"
#include <glm/gtc/type_ptr.hpp>
#include <map>
#include <array>
#include <algorithm>
#include <vector>

namespace GameEngine::Humanoid
{
/// Join compatible open shoulder loops in bind space. UV seams duplicate
/// positions, so count geometric edges instead of raw vertex indices.
class ShoulderSeam
{
    using Key = std::array<int,3>;
    struct Sample
    {
        glm::vec3 Point, Normal;
        std::array<uint16,8> Joint{};
        std::array<float,8> Weight{};
    };
    std::vector<Sample> m_Ring;

    template<class Indices>
    static std::vector<size_t> Boundary(const std::vector<glm::vec3>& points, const Indices& indices,
                                        glm::vec3 center)
    {
        std::map<Key,size_t> unique;
        std::map<std::pair<size_t,size_t>,int> edges;
        std::vector<size_t> ids(points.size(),points.size());
        for (size_t i = 0; i < points.size(); ++i)
        {
            const auto v = points[i]-center;
            if (!(std::abs(v.x) < .24f && std::abs(v.z) < .16f && v.y < -.095f && v.y > -.34f))
                continue;
            const auto k = glm::ivec3(glm::round(v*100000.f));
            ids[i] = unique.try_emplace(Key{k.x,k.y,k.z},i).first->second;
        }
        for (size_t i = 0; i+2 < indices.size(); i += 3)
            for (size_t j = 0; j < 3; ++j)
            {
                const auto a = indices[i+j], b = indices[i+(j+1)%3];
                if (a < ids.size() && b < ids.size() && ids[a] < points.size() && ids[b] < points.size())
                    ++edges[std::minmax(ids[a],ids[b])];
            }
        std::vector<size_t> loop;
        std::vector<bool> open(points.size());
        for (auto [edge,count] : edges)
            if (count == 1)
                open[edge.first] = open[edge.second] = true;
        for (size_t i = 0; i < points.size(); ++i)
            if (open[i])
                loop.push_back(i);
        auto angle = [&](size_t i) { return std::atan2(points[i].z-center.z,points[i].x-center.x); };
        std::sort(loop.begin(),loop.end(),[&](size_t a,size_t b) { return angle(a) < angle(b); });
        return loop;
    }

public:
    using Joints = std::array<uint16,4>;

    void Read(const Mesh& mesh, glm::vec3 center)
    {
        if (!mesh.IsSkinned())
            return;
        std::vector<glm::vec3> points;
        const glm::vec3 mirror(-1,1,1);
        for (const auto& vertex : mesh.Vertices)
            points.push_back(mirror * glm::make_vec3(vertex.Position));
        const auto ring = Boundary(points,mesh.Indices,center);
        if (ring.size() < 12 || ring.size() > 512 || ring.size() <= m_Ring.size())
            return;
        m_Ring.clear();
        for (auto i : ring)
        {
            Sample sample{points[i],mirror*glm::make_vec3(mesh.Vertices[i].Normal)};
            std::copy_n(mesh.Joints0.data()+4*i,4,sample.Joint.begin());
            std::copy_n(mesh.Weights0.data()+4*i,4,sample.Weight.begin());
            if (mesh.HasSkinning1())
            {
                std::copy_n(mesh.Joints1.data()+4*i,4,sample.Joint.begin()+4);
                std::copy_n(mesh.Weights1.data()+4*i,4,sample.Weight.begin()+4);
            }
            m_Ring.push_back(sample);
        }
    }

    bool Fit(std::vector<glm::vec3>& points, std::vector<glm::vec3>& normals,
             const std::vector<uint32_t>& indices, glm::vec3 center, std::vector<Joints>& joints,
             std::vector<glm::vec4>& weights, std::vector<Joints>& extra, std::vector<glm::vec4>& factors) const
    {
        if (m_Ring.empty())
            return false;
        const auto loop = Boundary(points,indices,center);
        if (loop.empty() || loop.size() > 1024 || loop.size()%m_Ring.size())
            return false;
        const size_t step = loop.size()/m_Ring.size();
        float best = .05f;
        size_t start = loop.size();
        for (size_t shift = 0; shift < loop.size(); ++shift)
        {
            float error = 0;
            for (size_t j = 0; j < m_Ring.size(); ++j)
                error = std::max(error,glm::distance(points[loop[(j*step+shift)%loop.size()]],m_Ring[j].Point));
            if (error < best)
            {
                best = error;
                start = shift;
            }
        }
        if (start == loop.size())
            return false;
        extra.resize(points.size());
        factors.resize(points.size(),glm::vec4(0));
        std::vector<glm::vec3> rest;
        for (size_t i = 0; i < loop.size(); ++i)
            rest.push_back(points[loop[(i+start)%loop.size()]]);
        for (size_t i = 0; i < points.size(); ++i)
        {
            if (points[i].y > center.y-.06f)
                continue;
            float distance = .055f;
            size_t nearest = rest.size();
            for (size_t j = 0; j < rest.size(); ++j)
            {
                const float d = glm::distance(points[i],rest[j]);
                if (d < distance)
                {
                    distance = d;
                    nearest = j;
                }
            }
            if (nearest == rest.size())
                continue;
            const auto& a = m_Ring[nearest/step];
            const auto& b = m_Ring[(nearest/step+1)%m_Ring.size()];
            const float t = float(nearest%step)/step;
            const float w = 1.f-glm::smoothstep(0.f,.055f,distance);
            points[i] += w*(glm::mix(a.Point,b.Point,t)-rest[nearest]);
            normals[i] = glm::mix(normals[i],glm::mix(a.Normal,b.Normal,t),w);
            std::map<uint16,float> influence;
            for (int j = 0; j < 4; ++j)
                influence[joints[i][j]] += (1.f-w)*weights[i][j];
            for (int j = 0; j < 8; ++j)
            {
                influence[a.Joint[j]] += (1.f-t)*w*a.Weight[j];
                influence[b.Joint[j]] += t*w*b.Weight[j];
            }
            std::vector<std::pair<float,uint16>> ranked;
            for (auto [bone,weight] : influence)
                if (weight > 0)
                    ranked.emplace_back(weight,bone);
            std::sort(ranked.rbegin(),ranked.rend());
            ranked.resize(8);
            float total = 0;
            for (auto v : ranked)
                total += v.first;
            if (total <= 0)
                continue;
            for (int j = 0; j < 8; ++j)
            {
                (j < 4 ? joints : extra)[i][j%4] = ranked[j].second;
                (j < 4 ? weights : factors)[i][j%4] = ranked[j].first/total;
            }
        }
        return true;
    }
};
}
