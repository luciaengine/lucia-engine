#pragma once

// Garment contact adapted from Humanoit (MIT), (c) 2026 Avetis Zakharyan and Humanoit contributors.
// See ../Licenses/Humanoit.txt.

#include "Mathematics/Geometry.h"
#include "JobSystem/ParallelAlgorithms.h"
#include <bit>
#include <glm/glm.hpp>
#include "Types/Types.h"
#include <vector>
#include <type_traits>
#include <algorithm>
#include <limits>
#include <span>

namespace GameEngine::Humanoid
{
// Separate nonadjacent samples on the same layer. Shared seam positions
// and close neighbors in the original pattern remain connected.
class ClothFoldContact
{
    struct Particle { glm::vec3 Rest, Point; };
    FastHashMap<int,std::vector<Particle>> m_Cells;
    static int Key(glm::ivec3 cell) { return cell.x + 1024*(cell.y+1024*cell.z); }

public:
    glm::vec3 Resolve(glm::vec3 rest, glm::vec3 point, float gap)
    {
        auto cell = [](glm::vec3 p) {
            return glm::ivec3(glm::clamp(glm::floor(p*100.f),-511.f,511.f));
        };
        const auto low = cell(point-gap), high = cell(point+gap);
        const auto initial = point;
        for (int z = low.z; z <= high.z; ++z)
            for (int y = low.y; y <= high.y; ++y)
                for (int x = low.x; x <= high.x; ++x)
                {
                    const auto found = m_Cells.find(Key({x,y,z}));
                    if (found == m_Cells.end())
                        continue;
                    for (const auto& neighbor : found->second)
                    {
                        const auto d = point-neighbor.Point;
                        if (glm::dot(d,d) >= gap*gap || glm::distance(rest,neighbor.Rest) < gap*3)
                            continue;
                        const float length = glm::length(d);
                        point += (gap-length)*(length > .00001f ? d/length : glm::normalize(rest-neighbor.Rest));
                    }
                }
        auto& bucket = m_Cells[Key(cell(point))];
        if (bucket.empty() || bucket.back().Rest != rest || initial != point)
            bucket.push_back({rest,point});
        return point;
    }
};

/// A broad phase over posed garment triangles, in meters. Insert inner layers first.
class LayerContact
{
    struct Triangle
    {
        int Id;
        glm::vec3 A, B, C, Normal, OldA, OldB, OldC, OldNormal;

        // The point and the moving triangle must occupy the same interval
        // on all axes at the same time. Reject swept boxes that only overlap
        // because both samples traveled in the same direction.
        bool CanMeet(glm::vec3 start, glm::vec3 end) const
        {
            float lo = 0, hi = 1;
            auto interval = [&](float from,float to) {
                if (from < 0 && to < 0)
                    return false;
                if (from < 0)
                    lo = std::max(lo,from/(from-to));
                else if (to < 0)
                    hi = std::min(hi,from/(from-to));
                return lo <= hi;
            };
            for (int k = 0; k < 3; ++k)
            {
                if (!interval(start[k]-std::min(OldA[k],std::min(OldB[k],OldC[k])),
                              end[k]-std::min(A[k],std::min(B[k],C[k]))) ||
                    !interval(std::max(OldA[k],std::max(OldB[k],OldC[k]))-start[k],
                              std::max(A[k],std::max(B[k],C[k]))-end[k]))
                    return false;
            }
            return true;
        }
    };
    std::vector<Triangle> m_Triangles;
    // A swept face can span thousands of cells during a pose change.
    // Store it once and prune whole subtrees with a segment bounds test.
    struct Bounds
    {
        glm::vec3 Low, High;
        size_t Index;
        bool Intersects(glm::vec3 low, glm::vec3 high) const
        {
            return (Low.x <= high.x) & (High.x >= low.x) & (Low.y <= high.y) &
                   (High.y >= low.y) & (Low.z <= high.z) & (High.z >= low.z);
        }
    };
    mutable std::vector<Bounds> m_Faces, m_Nodes;
    mutable size_t m_Built = 0;
    bool m_Projection = false;
    float m_Proximity = .025f;

    // A median split has one full level of leaves and at most one
    // partial level. Each extra split adds two nodes. Reserve disjoint
    // preorder ranges so workers never resize or append to a shared tree.
    static size_t NodeCount(size_t faces)
    {
        if (faces <= 8)
            return 1;
        const size_t level = std::bit_floor(faces/8);
        return 2*(level+std::min(level,faces-8*level))-1;
    }

    // Preorder layout. An internal node skips to the end of its subtree
    // on a miss. Leaves reference disjoint ranges of at most eight faces.
    size_t Build(size_t first, size_t last, size_t node, JobSystem::WorkStealingThreadPool* pool, int depth = 0) const
    {
        auto box = m_Faces[first];
        for (size_t i = first+1; i < last; ++i)
        {
            box.Low = glm::min(box.Low,m_Faces[i].Low);
            box.High = glm::max(box.High,m_Faces[i].High);
        }
        box.Index = first;
        m_Nodes[node] = box;
        if (last-first <= (m_Projection ? 6u : 8u))
        {
            m_Ends[node] = last;
            return node+1;
        }
        m_Ends[node] = 0;
        const auto span = glm::dvec3(box.High)-glm::dvec3(box.Low);
        const int axis = span.x >= span.y && span.x >= span.z ? 0 : span.y >= span.z ? 1 : 2;
        size_t mid = first+(last-first)/2;
        if (m_Projection)
        {
            const double pivot = 1.5*(double(box.Low[axis])+box.High[axis]);
            size_t split = first;
            for (size_t i = first; i < last; ++i)
            {
                const auto& t = m_Triangles[m_Faces[i].Index];
                if (double(t.A[axis])+t.B[axis]+t.C[axis] < pivot)
                    std::swap(m_Faces[split++],m_Faces[i]);
            }
            if (split != first && split != last && depth <= 30)
                mid = split;
        }
        else
            std::nth_element(m_Faces.begin()+first,m_Faces.begin()+mid,m_Faces.begin()+last,
                [axis](const Bounds& a,const Bounds& b) {
                    return a.Low[axis]+a.High[axis] < b.Low[axis]+b.High[axis];
                });
        if (pool && last-first >= 2048 && depth < 3 && mid-first > 6)
        {
            // A spatial split has no predictable node count. A binary
            // tree over n faces has at most 2n-1 nodes, even if skewed.
            const size_t right = node+1+(m_Projection ? 2*(mid-first)-1 : NodeCount(mid-first));
            size_t leftEnd = 0, end = 0;
            JobSystem::ParallelFor(pool,2,[&](size_t child) {
                if (child)
                    end = Build(mid,last,right,pool,depth+1);
                else
                    leftEnd = Build(first,mid,node+1,pool,depth+1);
            });
            if (leftEnd < right)
            {
                // Both stackless traversal and nearest-first descent
                // skip the unused tail of the left subtree.
                constexpr float limit = std::numeric_limits<float>::max();
                m_Nodes[leftEnd] = {glm::vec3(limit),glm::vec3(-limit),right};
                m_Ends[leftEnd] = 0;
                if (!m_Ends[node+1])
                    m_Nodes[node+1].Index = right;
            }
            m_Nodes[node].Index = end;
            return end;
        }
        const auto right = Build(first,mid,node+1,nullptr,depth+1);
        const auto end = Build(mid,last,right,nullptr,depth+1);
        m_Nodes[node].Index = end;
        return end;
    }
    mutable std::vector<size_t> m_Ends;

    template<class Visitor>
    void Visit(glm::vec3 low, glm::vec3 high, Visitor visitor) const
    {
        Prepare();
        for (size_t i = 0; i < m_Nodes.size();)
        {
            const auto& node = m_Nodes[i];
            if (!node.Intersects(low,high))
            {
                i = m_Ends[i] ? i+1 : node.Index;
                continue;
            }
            for (size_t j = node.Index; j < m_Ends[i]; ++j)
                if (m_Faces[j].Intersects(low,high))
                {
                    if constexpr (std::is_invocable_v<Visitor,size_t>)
                        visitor(j);
                    else
                        visitor(m_Triangles[m_Faces[j].Index]);
                }
            ++i;
        }
    }

public:
    explicit LayerContact(float proximity = .025f, bool projection = false) : m_Projection(projection), m_Proximity(proximity) {}

    // A garment can include several overlapping pieces (lining, pockets,
    // fasteners). Find the outermost contact in the skin normal direction.
    glm::vec3 ClearLayer(glm::vec3 p, glm::vec3 n, float gap) const
    {
        using Mathematics::Vector3;
        float lift = 0;
        const auto end = p+n*.024f;
        const auto radius = gap*2.f;
        Visit(glm::min(p,end)-radius,glm::max(p,end)+radius,[&](const Triangle& t) {
            if (glm::dot(t.Normal,n) < .35f)
                return;
            const float top = std::max({glm::dot(t.A-p,n),glm::dot(t.B-p,n),glm::dot(t.C-p,n)});
            if (top+gap <= lift)
                return;
            const auto corner = [&](glm::vec3 v) { return v-n*glm::dot(v-p,n); };
            const glm::vec3 q(Mathematics::ClosestPointOnTriangle(Vector3(p),Vector3(corner(t.A)),
                                                                   Vector3(corner(t.B)),Vector3(corner(t.C))));
            if (glm::distance(q,p) > radius)
                return;
            const float depth = glm::dot(t.A-q,t.Normal)/glm::dot(n,t.Normal);
            if (depth < .024f)
                lift = std::max(lift,depth+gap-.4f*glm::distance(q,p));
        });
        return p+lift*n;
    }

    // Loose panels can fold through the middle of a triangle or cross
    // between stitches. Keep the previous side, sharing load with the
    // contacted panel according to the freedom of each corner.
    static void SeparateFolds(std::span<const uint32> indices, std::span<glm::vec3> p,
                       std::span<const glm::vec3> previous, std::span<const glm::vec3> rest,
                       std::span<const float> free, float gap)
    {
        LayerContact panel;
        for (size_t t = 0; t+2 < indices.size(); t+=3)
            panel.Add(static_cast<int>(t),p[indices[t]],p[indices[t+1]],p[indices[t+2]]);
        const float reach = 1.5f*gap;
        for (size_t i = 0; i < p.size(); ++i)
        {
            if (free[i] <= 0)
                continue;
            panel.Visit(p[i]-reach,p[i]+reach,[&](const Triangle& face) {
                const auto a = indices[face.Id], b = indices[face.Id+1], c = indices[face.Id+2];
                if (a == i || b == i || c == i)
                    return;
                const auto ab = p[b]-p[a], ac = p[c]-p[a], r = p[i]-p[a];
                const auto n = glm::cross(ab,ac);
                const float squared = glm::dot(n,n);
                if (squared < 1.e-15f)
                    return;
                const auto normal = n/std::sqrt(squared);
                const float depth = glm::dot(normal,r);
                if (std::abs(depth) >= reach)
                    return;
                const float v = glm::dot(n,glm::cross(r,ac))/squared;
                const float w = glm::dot(n,glm::cross(ab,r))/squared;
                const float u = 1-v-w;
                if (std::min({u,v,w}) < -.06f ||
                    glm::distance(rest[i],u*rest[a]+v*rest[b]+w*rest[c]) < gap*3)
                    return;
                const auto last = previous[i]-u*previous[a]-v*previous[b]-w*previous[c];
                const float side = glm::dot(normal,last) < 0 ? -1.f : 1.f;
                if (side*depth >= gap)
                    return;
                const float weight = free[i]+u*u*free[a]+v*v*free[b]+w*w*free[c];
                const auto move = normal*(.86f*(side*gap-depth)/weight);
                p[i] += free[i]*move;
                p[a] -= (u*free[a])*move;
                p[b] -= (v*free[b])*move;
                p[c] -= (w*free[c])*move;
            });
        }
        for (size_t j = 0; j+2 < indices.size(); j+=3)
            for (size_t edge = 0; edge < 3; ++edge)
            {
                const auto a = indices[j+edge], b = indices[j+(edge+1)%3];
                if (free[a]+free[b] <= 0)
                    continue;
                panel.Visit(glm::min(p[a],p[b])-reach,glm::max(p[a],p[b])+reach,[&](const Triangle& face) {
                    const auto k = static_cast<size_t>(face.Id);
                    if (k >= j)
                        return;
                    for (size_t e = 0; e < 3; ++e)
                    {
                        const auto c = indices[k+e], d = indices[k+(e+1)%3];
                        if (a == c || a == d || b == c || b == d)
                            continue;
                        const auto ab = p[b]-p[a], cd = p[d]-p[c], r = p[a]-p[c];
                        const auto n = glm::cross(ab,cd);
                        const float det = glm::dot(n,n);
                        if (det < 1.e-13f)
                            continue;
                        const float s = glm::dot(glm::cross(cd,r),n)/det;
                        const float t = glm::dot(glm::cross(ab,r),n)/det;
                        if (s <= 0 || s >= 1 || t <= 0 || t >= 1)
                            continue;
                        const auto delta = r+s*ab-t*cd;
                        if (glm::length(delta) >= reach ||
                            glm::distance(glm::mix(rest[a],rest[b],s),glm::mix(rest[c],rest[d],t)) < gap*3)
                            continue;
                        const auto last = glm::mix(previous[a],previous[b],s)-glm::mix(previous[c],previous[d],t);
                        auto normal = n/std::sqrt(det);
                        if (glm::dot(last,normal) < 0)
                            normal = -normal;
                        const float depth = glm::dot(delta,normal);
                        if (depth >= gap)
                            continue;
                        const float weight = (1-s)*(1-s)*free[a]+s*s*free[b]+(1-t)*(1-t)*free[c]+t*t*free[d];
                        if (weight < .00001f)
                            continue;
                        const auto move = normal*(.92f*(gap-depth)/weight);
                        p[a] += ((1-s)*free[a])*move;
                        p[b] += (s*free[b])*move;
                        p[c] -= ((1-t)*free[c])*move;
                        p[d] -= (t*free[d])*move;
                    }
                });
            }
    }

    struct Binding
    {
        int Face;
        glm::dvec3 Weights, Offset;
    };

private:
    double DistanceSquared(size_t i, glm::dvec3 p) const
    {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
        const auto& box = m_Nodes[i];
        const auto d = p-glm::clamp(p,glm::dvec3(box.Low),glm::dvec3(box.High));
        return glm::dot(d,d);
    }

    void FindSupport(size_t i, glm::dvec3 p, double& best, glm::dvec3& normal, double& gap, Binding* binding) const
    {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
        if (!m_Ends[i])
        {
            size_t a = i+1, b = m_Ends[a] ? a+1 : m_Nodes[a].Index;
            auto nearDistance = DistanceSquared(a,p);
            auto farDistance = DistanceSquared(b,p);
            if (farDistance <= nearDistance)
            {
                std::swap(a,b);
                std::swap(nearDistance,farDistance);
            }
            if (nearDistance < best)
                FindSupport(a,p,best,normal,gap,binding);
            if (farDistance < best)
                FindSupport(b,p,best,normal,gap,binding);
            return;
        }
        for (size_t j = m_Nodes[i].Index; j < m_Ends[i]; ++j)
        {
            const auto& face = m_Faces[j];
            const auto offset = p-glm::clamp(p,glm::dvec3(face.Low),glm::dvec3(face.High));
            if (glm::dot(offset,offset) > best+1.e-14)
                continue;
            const auto& tri = m_Triangles[face.Index];
            const glm::dvec3 a(tri.A), ab = glm::dvec3(tri.B)-a, ac = glm::dvec3(tri.C)-a, r = p-a;
            const double x = glm::dot(ab,r), y = glm::dot(ac,r);
            const double xx = glm::dot(ab,ab), xy = glm::dot(ab,ac), yy = glm::dot(ac,ac);
            const double bx = x-xx, by = y-xy;
            const double cx = x-xy, cy = y-yy;
            const double wa = bx*cy-cx*by, wb = cx*y-x*cy, wc = x*by-bx*y;
            double u = 0, v = 0;
            if (x > 0 || y > 0)
            {
                if (bx >= 0 && by <= bx)
                    u = 1;
                else if (cy >= 0 && cx <= cy)
                    v = 1;
                else if (wc <= 0 && x >= 0 && bx <= 0)
                    u = x/xx;
                else if (wb <= 0 && y >= 0 && cy <= 0)
                    v = y/yy;
                else if (wa <= 0 && by >= bx && cx >= cy)
                {
                    v = (by-bx)/((by-bx)+(cx-cy));
                    u = 1-v;
                }
                else
                {
                    const double inv = 1/(wa+wb+wc);
                    u = wb*inv;
                    v = wc*inv;
                }
            }
            const auto delta = r-ab*u-ac*v;
            const double d = glm::dot(delta,delta);
            if (d >= best)
                continue;
            best = d;
            if (binding)
                *binding = {tri.Id,{1-u-v,u,v},delta};
            normal = glm::cross(ab,ac);
            normal /= glm::length(normal);
            if (glm::dot(normal,glm::dvec3(tri.Normal)) < 0)
                normal = -normal;
            gap = glm::dot(normal,delta);
        }
    }

public:
    // Finish lazy construction before publishing the surface to query jobs.
    void Prepare(JobSystem::WorkStealingThreadPool* pool = nullptr) const
    {
        if (m_Built < m_Faces.size())
        {
            const auto first = m_Nodes.size();
            const auto count = m_Faces.size()-m_Built;
            const auto capacity = first+(m_Projection ? 2*count-1 : NodeCount(count));
            m_Nodes.resize(capacity);
            m_Ends.resize(capacity);
            const auto end = Build(m_Built,m_Faces.size(),first,pool);
            m_Nodes.resize(end);
            m_Ends.resize(end);
            m_Built = m_Faces.size();
        }
    }

    // Use double precision and nearest-first
    // traversal here so a shared edge keeps the same supporting triangle.
    bool Support(glm::dvec3 p, double radius, glm::dvec3& normal, double& gap, Binding* binding = nullptr) const
    {
        Prepare();
        double best = radius*radius;
        for (size_t i = 0; i < m_Nodes.size(); i = m_Ends[i] ? i+1 : m_Nodes[i].Index)
            if (DistanceSquared(i,p) < best)
                FindSupport(i,p,best,normal,gap,binding);
        return best < radius*radius;
    }

    // Test the nearest crossing on each side, so a point in the gap
    // between two legs is not treated as buried in a single solid.
    bool Encloses(glm::vec3 p) const
    {
        constexpr float far = std::numeric_limits<float>::max();
        double front = far, back = -far;
        bool forward = false, backward = false;
        Visit({p.x,p.y,-far},{p.x,p.y,far},[&](const Triangle& t) {
            const glm::dvec2 a = glm::dvec2(t.B)-glm::dvec2(t.A), b = glm::dvec2(t.C)-glm::dvec2(t.A), d = glm::dvec2(p)-glm::dvec2(t.A);
            const auto cross = [](glm::dvec2 x, glm::dvec2 y) { return x.x*y.y-x.y*y.x; };
            const double area = cross(a,b);
            if (std::abs(area) < 1.e-15f)
                return;
            const double u = cross(d,b)/area, v = cross(a,d)/area;
            if (u < 0 || v < 0 || u+v > 1)
                return;
            const double z = t.A.z+u*(double(t.B.z)-t.A.z)+v*(double(t.C.z)-t.A.z);
            if (z > p.z && z < front)
            {
                front = z;
                forward = t.Normal.z > 0;
            }
            if (z < p.z && z > back)
            {
                back = z;
                backward = t.Normal.z < 0;
            }
        });
        return forward && backward;
    }

    // A fold typically moves less than a millimeter per iteration.
    // Reuse only the broad phase while the triangle stays in its envelope.
    struct Candidates
    {
        glm::vec3 Low{}, High{};
        std::vector<size_t> Faces;
        bool Valid = false;
    };

    // A cloth edge can cut through a ridge even when all three corners
    // are outside the skin. Test both sets of edges in posed space.
    glm::vec3 FaceCorrection(glm::vec3 a, glm::vec3 b, glm::vec3 c, float gap, Candidates* cache = nullptr) const
    {
        using Point = glm::vec3;
        const auto crosses = [](Point p, Point q, Point u, Point v, Point w) {
            const auto n = glm::cross(v-u,w-u);
            const float start = glm::dot(p-u,n), end = glm::dot(q-u,n);
            if ((start >= 0) == (end >= 0))
                return false;
            const auto hit = p+(q-p)*(start/(start-end));
            return glm::dot(glm::cross(v-u,hit-u),n) >= 0 &&
                   glm::dot(glm::cross(w-v,hit-v),n) >= 0 &&
                   glm::dot(glm::cross(u-w,hit-w),n) >= 0;
        };
        Point correction(0);
        float depth = 0;
        const auto low = glm::min(a,glm::min(b,c)), high = glm::max(a,glm::max(b,c));
        const auto test = [&](const Triangle& t) {
            const auto n = t.Normal;
            const float da = glm::dot(a-t.A,n), db = glm::dot(b-t.A,n), dc = glm::dot(c-t.A,n);
            const float lift = gap-std::min({da,db,dc});
            if (lift <= depth || lift < gap || std::max({da,db,dc}) < 0)
                return;
            if (crosses(a,b,t.A,t.B,t.C) || crosses(b,c,t.A,t.B,t.C) || crosses(c,a,t.A,t.B,t.C) ||
                crosses(t.A,t.B,a,b,c) || crosses(t.B,t.C,a,b,c) || crosses(t.C,t.A,a,b,c))
            {
                depth = lift;
                correction = n*std::min(lift,.004f);
            }
        };
        if (!cache)
            Visit(low,high,test);
        else
        {
            if (!cache->Valid || glm::any(glm::lessThan(low,cache->Low)) ||
                glm::any(glm::greaterThan(high,cache->High)))
            {
                cache->Valid = true;
                cache->Low = low-.002f;
                cache->High = high+.002f;
                cache->Faces.clear();
                Visit(cache->Low,cache->High,[&](size_t face) { cache->Faces.push_back(face); });
            }
            for (auto face : cache->Faces)
                if (m_Faces[face].Intersects(low,high))
                    test(m_Triangles[m_Faces[face].Index]);
        }
        return correction;
    }

    int Nearest(glm::vec3 point, float radius, glm::vec3& closest, glm::vec3* normal = nullptr) const
    {
        using Mathematics::Vector3;
        int id = -1;
        float best = radius*radius;
        Visit(point-radius,point+radius,[&](const Triangle& t) {
            const auto d = point-glm::clamp(point,glm::min(t.A,glm::min(t.B,t.C)),
                                                  glm::max(t.A,glm::max(t.B,t.C)));
            if (glm::dot(d,d) >= best)
                return;
            const glm::vec3 q(Mathematics::ClosestPointOnTriangle(Vector3(point),Vector3(t.A),
                                                                  Vector3(t.B),Vector3(t.C)));
            const float distance = glm::dot(point-q,point-q);
            if (distance < best)
            {
                best = distance;
                closest = q;
                if (normal)
                    *normal = t.Normal;
                id = t.Id;
            }
        });
        return id;
    }

    void Add(int id, glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 motion = {})
    {
        AddMoving(id,a,b,c,a-motion,b-motion,c-motion);
    }

    void Clear()
    {
        m_Built = 0;
        m_Faces.clear();
        m_Triangles.clear();
        m_Nodes.clear();
        m_Ends.clear();
    }

    void ReserveAdditional(size_t count)
    {
        m_Faces.reserve(m_Faces.size()+count);
        m_Triangles.reserve(m_Triangles.size()+count);
    }

    void AddMoving(int id, glm::vec3 a, glm::vec3 b, glm::vec3 c,
                   glm::vec3 oldA, glm::vec3 oldB, glm::vec3 oldC, glm::vec3 outward = {})
    {
        auto n = glm::cross(b-a,c-a);
        if (glm::dot(n,n) < 1.e-15f)
            return;
        n = glm::normalize(n);
        const auto center = (a+b+c) / 3.f;
        auto oldNormal = glm::cross(oldB-oldA,oldC-oldA);
        if (glm::dot(n, outward == glm::vec3(0) ? glm::vec3(center.x,0,center.z) : outward) < 0.f)
        {
            n = -n;
            oldNormal = -oldNormal;
        }
        const auto low = glm::min(glm::min(a,glm::min(b,c)),glm::min(oldA,glm::min(oldB,oldC)));
        const auto high = glm::max(glm::max(a,glm::max(b,c)),glm::max(oldA,glm::max(oldB,oldC)));
        m_Faces.push_back({low,high,m_Triangles.size()});
        m_Triangles.push_back({id,a,b,c,n,oldA,oldB,oldC,oldNormal});
    }

    // Sweep relative to each moving face. Remove inward travel after the
    // earliest intersection and keep the remaining tangential displacement.
    glm::vec3 Sweep(int id, glm::vec3 start, glm::vec3 end, float gap) const
    {
        float earliest = 1.f;
        auto result = end;
        Visit(glm::min(start,end)-.0001f,glm::max(start,end)+.0001f,[&](const Triangle& t) {
            if (id == t.Id)
                return;
            const float b = glm::dot(end-t.A,t.Normal);
            if (b >= 0 || glm::dot(start-t.OldA,t.OldNormal) < 0)
                return;
            // Solve the signed volume at impact, interpolating all three
            // corners independently so a rotating triangle can catch a fold.
            if (t.OldA == t.A && t.OldB == t.B && t.OldC == t.C)
            {
                const float a = glm::dot(start-t.A,t.Normal);
                const float time = a/(a-b);
                if (time >= earliest)
                    return;
                const auto hit = glm::mix(start,end,time);
                using Mathematics::Vector3;
                const auto nearest = Mathematics::ClosestPointOnTriangle(Vector3(hit),
                    Vector3(t.A),Vector3(t.B),Vector3(t.C));
                if (glm::distance(hit,static_cast<glm::vec3>(nearest)) < .0001f)
                {
                    earliest = time;
                    result = end+(gap-b)*t.Normal;
                }
                return;
            }
            if (!t.CanMeet(start,end))
                return;
            const bool reversed = glm::dot(glm::cross(t.B-t.A,t.C-t.A),t.Normal) < 0;
            float lo = 0, hi = 1;
            for (int iteration = 0; iteration < 16; ++iteration)
            {
                const float u = (lo+hi)*.5f;
                const auto p = glm::mix(t.OldA,t.A,u);
                const auto n = glm::cross(glm::mix(t.OldB,t.B,u)-p,glm::mix(t.OldC,t.C,u)-p);
                const float volume = glm::dot(glm::mix(start,end,u)-p,n);
                if ((reversed ? -volume : volume) >= 0)
                    lo = u;
                else
                    hi = u;
            }
            const float time = (lo+hi)*.5f;
            if (time >= earliest)
                return;
            const auto hit = glm::mix(start,end,time);
            using Mathematics::Vector3;
            const auto nearest = Mathematics::ClosestPointOnTriangle(Vector3(hit),
                Vector3(glm::mix(t.OldA,t.A,time)),Vector3(glm::mix(t.OldB,t.B,time)),
                Vector3(glm::mix(t.OldC,t.C,time)));
            if (glm::distance(hit,static_cast<glm::vec3>(nearest)) > .0001f)
                return;
            earliest = time;
            result = end + (gap-b)*t.Normal;
        });
        return LocalContact(id,result,gap);
    }

    // Sweep intermediate material points too. A thin obstacle can pass
    // between both endpoints. Distribute its correction by barycentric weight.
    void SweepEdge(int id,glm::vec3 oldA,glm::vec3 oldB,glm::vec3& a,glm::vec3& b,float gap) const
    {
        if (m_Triangles.empty())
            return;
        const float span = std::max(glm::distance(oldA,oldB),glm::distance(a,b));
        if (!(span > .012f))
            return;
        const int steps = 2*int(std::clamp(std::ceil(span/.024f),1.f,16.f));
        for (int i = 1; i < steps; ++i)
        {
            const float t = float(i)/steps;
            const auto p = glm::mix(a,b,t);
            const auto d = Sweep(id,glm::mix(oldA,oldB,t),p,gap)-p;
            const auto correction = d/((1-t)*(1-t)+t*t);
            a += (1-t)*correction;
            b += t*correction;
        }
    }

    glm::vec3 Resolve(int id, glm::vec3 point, float gap) const
    {
        // At first settle there is no previous vertex. Cast inward along
        // the panel radius to find an enclosing layer beyond the local grid.
        const glm::vec3 radius(point.x,0,point.z);
        const float r = glm::length(radius);
        if (m_Triangles.empty() || r < .04f || r > .34f)
            return LocalContact(id,point,gap);
        return Sweep(id,point+radius*(.15f/r),point,gap);
    }

private:
    glm::vec3 LocalContact(int id, glm::vec3 point, float gap) const
    {
        using Mathematics::Vector3;
        float best = m_Proximity * m_Proximity;
        glm::vec3 result = point;
        Visit(point-m_Proximity,point+m_Proximity,[&](const Triangle& t) {
            if (t.Id == id)
                return;
            const float distanceToPlane = glm::dot(point-t.A,t.Normal);
            if (distanceToPlane*distanceToPlane >= best)
                return;
            const auto nearest = Mathematics::ClosestPointOnTriangle(Vector3(point), Vector3(t.A),
                                                                       Vector3(t.B), Vector3(t.C));
            const auto delta = point - static_cast<glm::vec3>(nearest);
            const float distance = glm::dot(delta,delta);
            if (distance < best)
            {
                best = distance;
                result = point + t.Normal * std::max(0.f, gap - glm::dot(delta, t.Normal));
            }
        });
        return result;
    }
};
}
