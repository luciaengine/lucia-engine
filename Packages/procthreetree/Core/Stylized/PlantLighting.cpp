#include "PlantBuilder.h"

#include "ConceptRules.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::ProcThreeTree
{
namespace
{
using Mathematics::Vector3;

Vector3 Position(const Vertex& v)
{
    return {v.Position[0], v.Position[1], v.Position[2]};
}

// A soft visibility bake keeps the inside of a crown cool even under uniform environment lighting.
// It follows each vertex through the wind deformation, leaving real cast shadows to the scene.
class CanopyLight
{
public:
    CanopyLight(Vector3 center, float extent)
        : m_Center(center), m_Scale((kSide - 10) / extent), m_Depth(kSide * kSide, -1.0e20f)
    {
    }

    void Cast(const Mesh& mesh)
    {
        std::vector<Vector3> screen;
        screen.reserve(mesh.Vertices.size());
        for (const auto& v : mesh.Vertices)
            screen.push_back(Project(v));
        for (size_t i = 0; i < mesh.Indices.size(); i += 3)
        {
            const auto& a = screen[mesh.Indices[i]];
            const auto& b = screen[mesh.Indices[i + 1]];
            const auto& c = screen[mesh.Indices[i + 2]];
            const auto ab = b - a;
            const auto ac = c - a;
            const float det = ab.x * ac.y - ab.y * ac.x;
            if (std::abs(det) < 0.0001f)
                continue;
            const int x0 = int(std::min({a.x, b.x, c.x}));
            const int x1 = int(std::max({a.x, b.x, c.x}));
            const int y1 = int(std::max({a.y, b.y, c.y}));
            for (int y = int(std::min({a.y, b.y, c.y})); y <= y1; ++y)
            {
                for (int x = x0; x <= x1; ++x)
                {
                    const float u = ((x + 0.5f - a.x) * ac.y - (y + 0.5f - a.y) * ac.x) / det;
                    const float v = ((y + 0.5f - a.y) * ab.x - (x + 0.5f - a.x) * ab.y) / det;
                    if (u < 0 || v < 0 || u + v > 1)
                        continue;
                    float& depth = m_Depth[y * kSide + x];
                    depth = std::max(depth, a.z + ab.z * u + ac.z * v);
                }
            }
        }
    }

    void Apply(Mesh& mesh) const
    {
        constexpr int offsets[] = {-3, 0, 3};
        for (size_t i = 0; i < mesh.Vertices.size(); ++i)
        {
            const Vector3 p = Project(mesh.Vertices[i]);
            float shade = 0;
            for (int dy : offsets)
                for (int dx : offsets)
                {
                    const float delta = m_Depth[(int(p.y) + dy) * kSide + int(p.x) + dx] - p.z;
                    shade += std::clamp((delta - 2.5f) * 0.14f, 0.0f, 1.0f) / 9;
                }
            const float level = std::clamp(p.z / kSide + 0.5f, 0.0f, 1.0f);
            auto* color = &mesh.Color0[4 * i];
            color[0] *= (0.90f + 0.38f * level) * (1 - 0.56f * shade);
            color[1] *= (0.91f + 0.27f * level) * (1 - 0.44f * shade);
            color[2] *= 1.0f - 0.20f * shade;
        }
    }

private:
    Vector3 Project(const Vertex& v) const
    {
        const Vector3 p = (Position(v) - m_Center) * m_Scale;
        return {kSide / 2 + Vector3::Dot(p, {0.64f, 0, -0.768f}),
                kSide / 2 + Vector3::Dot(p, {0.553f, 0.694f, 0.461f}),
                Vector3::Dot(p, {-0.533f, 0.72f, -0.444f})};
    }

    static constexpr int kSide = 320;
    Vector3 m_Center;
    float m_Scale;
    std::vector<float> m_Depth;
};
}

bool FinishPlant(GeneratedAsset& asset, int specimen, float shape)
{
    Vector3 low{1e20f, 1e20f, 1e20f}, high = low * -1;
    for (const auto* mesh : {&asset.Wood, &asset.Foliage})
        for (const auto& v : mesh->Vertices)
            for (int k = 0; k < 3; ++k)
            {
                low[k] = std::min(low[k], v.Position[k]);
                high[k] = std::max(high[k], v.Position[k]);
            }

    const auto rule = ConceptFor(specimen);
    if (high.x <= low.x || high.y <= low.y)
        return false;
    // Keep seed variation and the user's shape edit. Correct only the broad silhouette,
    // with an upper limit so outlying leaves cannot flatten the entire tree.
    const float aspect = (high.x - low.x) / (high.y - low.y);
    const float target = rule.Aspect > 0 ? rule.Aspect * (0.5f + 0.5f * shape) : aspect;
    const float spread = std::lerp(1.0f, std::clamp(target / aspect, 0.59f, 1.63f), 0.91f);
    high.x *= spread;
    low.x *= spread;
    CanopyLight light((high + low) * 0.5f, (high - low).Length());
    for (auto* mesh : {&asset.Wood, &asset.Foliage})
    {
        for (auto& v : mesh->Vertices)
        {
            v.Position[0] *= spread;
            Vector3 n{v.Normal[0] / spread, v.Normal[1], v.Normal[2]};
            n = n.NormalizeOr({0, 1, 0});
            for (int k = 0; k < 3; ++k)
                v.Normal[k] = n[k];
        }
        light.Cast(*mesh);
    }
    for (auto& capsule : asset.Colliders)
    {
        capsule.Start.x *= spread;
        capsule.End.x *= spread;
        capsule.Radius *= std::sqrt(spread);
    }
    light.Apply(asset.Wood);
    light.Apply(asset.Foliage);
    return true;
}
}
