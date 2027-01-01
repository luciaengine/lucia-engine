#include "PlantBuilder.h"

#include "ConceptRules.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <nlohmann/json.hpp>

namespace GameEngine::ProcThreeTree
{
namespace
{
using Mathematics::Vector3;
constexpr float kPi = std::numbers::pi_v<float>;

// Each arc carries a lobe or a rounded sinus. Distance along the midrib
// advances independently so the lip can turn back toward the petiole.
Mathematics::Vector2 OakMargin(float t)
{
    using Mathematics::Vector2;
    static const Vector2 arcs[] = {
        {0,0}, {0.016f,0.27f}, {-0.039f,0.69f}, {0.063f,0.822f},
        {0.175f,1.08f}, {0.116f,0.39f}, {0.173f,0.468f},
        {0.227f,0.61f}, {0.235f,1.01f}, {0.354f,0.965f},
        {0.379f,0.95f}, {0.397f,1.05f}, {0.455f,0.988f},
        {0.554f,0.88f}, {0.363f,0.393f}, {0.433f,0.319f},
        {0.507f,0.248f}, {0.558f,0.696f}, {0.687f,0.723f},
        {0.728f,0.73f}, {0.709f,0.68f}, {0.747f,0.67f},
        {0.88f,0.636f}, {0.706f,0.185f}, {0.774f,0.20f},
        {0.802f,0.213f}, {0.903f,0.352f}, {0.946f,0.192f},
        {0.961f,0.147f}, {1,0.174f}, {1,0}
    };
    constexpr int count = (std::size(arcs) - 1) / 3;
    const int arc = std::min(int(t * count), count - 1);
    const auto* p = arcs + 3 * arc;
    const float v = t * count - arc, u = 1 - v;
    return p[0] * (u*u*u) + p[1] * (3*u*u*v) + p[2] * (3*u*v*v) + p[3] * (v*v*v);
}
}

void PlantBuilder::Connect(Mesh& mesh, int columns, bool reverse)
{
    const auto stride = static_cast<uint32_t>(columns + 1);
    const auto first = static_cast<uint32_t>(mesh.Vertices.size()) - stride * 2;
    for (uint32_t a = first; a < first + stride - 1; ++a)
    {
        const auto b = a + 1;
        const auto c = a + stride;
        const auto d = c + 1;
        if (reverse)
            mesh.Indices.insert(mesh.Indices.end(), {a,c,b, b,c,d});
        else
            mesh.Indices.insert(mesh.Indices.end(), {a,b,c, b,d,c});
    }
}

PlantBuilder::PlantBuilder(GeneratedAsset& asset, const VegetationPaint& paint, const nlohmann::json& recipe)
    : Density(recipe.at("density").get<float>() * (0.69f + ConceptFor(recipe.at("specimen").get<int>()).Coverage * 0.007f)), Shape(recipe.at("shape").get<float>()),
      Detail(recipe.at("detail").get<float>()), m_Asset(asset), m_Paint(paint),
      m_Random(recipe.at("seed").get<int>() + ConceptFor(recipe.at("specimen").get<int>()).BranchOffset),
      m_Specimen(recipe.at("specimen").get<int>()), m_Recipe(recipe), m_Size(recipe.at("size").get<float>()), m_Spread(m_Size * (0.5f + Shape * 0.5f))
{
}

float PlantBuilder::Random(float low, float high)
{
    // Use the generator bits directly so the same scene grows identically across standard libraries.
    return std::lerp(low, high, static_cast<float>(m_Random() >> 8) * (1.0f / 16777216.0f));
}

void PlantBuilder::Begin(Paint paint, uint32_t rgb)
{
    const auto index = static_cast<int>(paint);
    m_Tile = {float(index % 4), float(index / 4)};
    Tint(paint == Paint::Spots ? 0xfff4df : rgb);
    m_Phase = Random(0.0f, 1.0f);
}

void PlantBuilder::Tint(uint32_t rgb)
{
    const uint32_t color = m_Paint.Tint(rgb);
    m_Color = ColorSRGB::FromSRGB255((color >> 16) & 255, (color >> 8) & 255, color & 255).ToLinear();
}

void PlantBuilder::Point(Mesh& mesh, Vector3 position, Vector3 normal, Mathematics::Vector2 uv, float weight)
{
    normal.x *= m_Size / m_Spread;
    normal = normal.NormalizeOr({0, 1, 0});
    Vertex& vertex = mesh.Vertices.emplace_back();
    vertex.Position[0] = position.x * m_Spread;
    vertex.Position[1] = position.y * m_Size;
    vertex.Position[2] = position.z * m_Size;
    for (int i = 0; i < 3; ++i)
        vertex.Normal[i] = normal[i];
    vertex.TexCoords[0] = (m_Tile.x + 0.02f + std::clamp(uv.x, 0.0f, 1.0f) * 0.96f) * 0.25f;
    vertex.TexCoords[1] = (m_Tile.y + 0.02f + std::clamp(uv.y, 0.0f, 1.0f) * 0.96f) * 0.25f;
    mesh.TexCoords1.insert(mesh.TexCoords1.end(), {std::clamp(weight, 0.0f, 1.0f), m_Phase});
    mesh.Color0.insert(mesh.Color0.end(), {m_Color.r, m_Color.g, m_Color.b, 1.0f});
}

void PlantBuilder::Collider(Vector3 start, Vector3 end, float radius)
{
    start.x *= m_Spread / m_Size;
    end.x *= m_Spread / m_Size;
    m_Asset.Colliders.push_back({"trunk", start * m_Size, end * m_Size, radius * m_Size});
}

// A bend lengthens the outside of a root and compresses its inside. Fit
// the chart to the final triangle lengths, keeping the wrap and ends fixed.
// Each one-ring has the six neighbors emitted by Connect.
void PlantBuilder::FitBarkChart(Mesh& mesh, size_t first, int rows, int sides)
{
    using Mathematics::Vector2;
    if (rows < 2)
        return;
    const int stride = sides + 1;
    const int offsets[] = {1, stride, stride - 1, -1, -stride, 1 - stride, 1};
    auto* vertices = mesh.Vertices.data() + first;
    const auto position = [](const Vertex& v) { return Vector3{v.Position[0], v.Position[1], v.Position[2]}; };
    const auto uv = [](const Vertex& v) { return Vector2{v.TexCoords[0], v.TexCoords[1]}; };
    const auto cross = [](Vector2 a, Vector2 b) { return a.x * b.y - a.y * b.x; };

    // Express a corner in the basis of its opposite edge. Its height and
    // offset in that basis describe the shape independent of texture scale.
    struct Corner
    {
        Vector2 Shape[6];
    };
    std::vector<Corner> corners((rows - 1) * (sides - 1));
    for (int i = 1; i < rows; ++i)
        for (int j = 1; j < sides; ++j)
        {
            const auto* v = vertices + i * stride + j;
            auto& target = corners[(i - 1) * (sides - 1) + j - 1];
            for (int k = 0; k < 6; ++k)
            {
                const auto a = position(v[offsets[k]]);
                const auto e = position(v[offsets[k + 1]]) - a;
                const auto d = position(*v) - a;
                const float scale = 1 / std::max(e.LengthSquared(), 1e-16f);
                target.Shape[k] = {Vector3::Dot(e, d) * scale, Vector3::Cross(e, d).Length() * scale};
            }
        }

    // Minimize area-weighted angular distortion. For local UV coordinates
    // (x,y) and surface coordinates (u,v) the energy is proportional to
    // ((x-u)^2 + y^2 + v^2) / y. Limit the step before any edge can flip.
    const int passes = std::clamp(rows / 3, 5, 16);
    for (int pass = 0; pass < passes; ++pass)
        for (int n = 0; n < int(corners.size()); ++n)
        {
            const int index = pass % 2 ? int(corners.size()) - 1 - n : n;
            auto* v = vertices + (index / (sides - 1) + 1) * stride + index % (sides - 1) + 1;
            const auto here = uv(*v);
            Vector2 gradient, barriers[6];
            float curvature = 0;
            for (int k = 0; k < 6; ++k)
            {
                const auto a = uv(v[offsets[k]]);
                const auto e = uv(v[offsets[k + 1]]) - a;
                const auto d = here - a;
                const float area = cross(e, d);
                if (area <= 1e-15f)
                {
                    curvature = 0;
                    break;
                }
                const auto shape = corners[index].Shape[k];
                const float edge = e.x * e.x + e.y * e.y;
                const float shear = (d.x * e.x + d.y * e.y - shape.x * edge) / area;
                const float height = shape.y * edge / area;
                const float ratio = shear * shear + height * height;
                const Vector2 normal{-e.y, e.x};
                gradient = gradient + e * (2 * shear) + normal * (1 - ratio);
                curvature += (1 + ratio) * edge / area;
                barriers[k] = normal * (1 / area);
            }
            if (curvature <= 0)
                continue;
            const auto step = gradient * (-0.84f / curvature);
            float limit = 1;
            for (const auto& barrier : barriers)
                limit = std::max(limit, -2 * (step.x * barrier.x + step.y * barrier.y));
            v->TexCoords[0] = here.x + step.x / limit;
            v->TexCoords[1] = here.y + step.y / limit;
        }
}

// Index the flutes and bends before growing limbs reallocates the buffers.
void PlantBuilder::IndexTrunk(int rows, int sides, int fixedRows)
{
    const auto& vertices = m_Asset.Wood.Vertices;
    const auto first = vertices.size() - size_t(rows + 1) * (sides + 1);
    FitBarkChart(m_Asset.Wood, first + fixedRows * (sides + 1), rows - fixedRows, sides);
    m_Bole = {static_cast<uint32_t>(first), m_Asset.Wood.Indices.size() - rows * sides * 6, rows, sides, fixedRows};
    constexpr int kPatch = 6;
    for (int r = 0; r < rows; r += kPatch)
        for (int s = 0; s < sides; s += kPatch)
        {
            TrunkPatch patch{Mathematics::AABB::Empty(), first + r * (sides + 1) + s,
                             sides + 1, std::min(kPatch, rows - r), std::min(kPatch, sides - s)};
            for (int i = 0; i <= patch.Rows; ++i)
                for (int j = 0; j <= patch.Columns; ++j)
                {
                    const auto& p = vertices[patch.First + i * patch.Stride + j].Position;
                    patch.Bounds.Expand(Vector3{p[0], p[1], p[2]});
                }
            m_Trunk.push_back(patch);
        }
}

// Lay a saddle between a hole in the parent and the first exposed child
// ring. Both rims keep their original indices. The arc-length merge at the
// outer edge allows the two stems to have different tessellation levels.
bool PlantBuilder::JoinLimb(uint32_t first, size_t index, int rows, int sides, float radius)
{
    auto& mesh = m_Asset.Wood;
    const auto position = [&](uint32_t i) {
        const auto& p = mesh.Vertices[i].Position;
        return Vector3{p[0], p[1], p[2]};
    };
    const auto normal = [&](uint32_t i) {
        const auto& n = mesh.Vertices[i].Normal;
        return Vector3{n[0], n[1], n[2]};
    };
    const auto parent = [&](int r, int j) { return m_Bole.First + r * (m_Bole.Sides + 1) + j; };
    const auto branch = [&](int r, int j) { return first + r * (sides + 1) + j; };
    std::vector<Vector3> axis(rows + 1);
    for (int i = 0; i <= rows; ++i)
    {
        Vector3 sum{};
        for (int j = 0; j < sides; ++j)
            sum = sum + position(branch(i, j));
        axis[i] = sum * (1.0f / sides);
    }

    // Find an outward crossing on the actual fluted surface. Exclude the
    // lifted passage and both cap rims. A grazing twig retains its own bark.
    int row = 0, col = 0, exit = 0;
    float best = radius * radius;
    for (int r = m_Bole.Fixed + 1; r < m_Bole.Rows; ++r)
        for (int j = 1; j < m_Bole.Sides; ++j)
        {
            const auto v = parent(r, j);
            const auto p = position(v);
            if ((p - axis[0]).Length() > radius * 9)
                continue;
            for (int i = 1; i < rows; ++i)
            {
                const auto d = axis[i] - axis[i - 1];
                const float length = d.Length();
                if (length < 0.00001f || Vector3::Dot(normal(v), d) < 0.22f * length)
                    continue;
                const float f = std::clamp(Vector3::Dot(p - axis[i - 1], d) / (length * length), 0.0f, 1.0f);
                const auto delta = p - axis[i - 1] - d * f;
                const float error = Vector3::Dot(delta, delta);
                if (error < best)
                {
                    best = error;
                    row = r;
                    col = j;
                    exit = i;
                }
            }
        }
    if (!exit)
        return false;
    const auto center = parent(row, col);
    const auto origin = position(center);
    while (exit < rows && Vector3::Dot(axis[exit] - origin, normal(center)) < radius * 1.22f)
        ++exit;
    if (exit >= rows || (axis[exit] - origin).Length() > 3.5f * radius)
        return false;

    const auto reach = [&](int dr, int dj) {
        int n = 1;
        while (row + dr * n > m_Bole.Fixed && row + dr * n < m_Bole.Rows &&
               col + dj * n > 0 && col + dj * n < m_Bole.Sides &&
               (position(parent(row + dr * n, col + dj * n)) - origin).Length() < radius * 1.12f)
            ++n;
        return n;
    };
    const int bottom = row - reach(-1, 0), top = row + reach(1, 0);
    const int left = col - reach(0, -1), right = col + reach(0, 1);
    const auto cell = [&](int r, int j) { return m_Bole.Index + (r * m_Bole.Sides + j) * 6; };
    for (const auto& gap : m_Cuts)
        for (int i = bottom; i < top; ++i)
            if (gap.first < cell(i, right) && gap.second > cell(i, left))
                return false;

    std::vector<uint32_t> rim;
    for (int j = left; j < right; ++j)
        rim.push_back(parent(bottom, j));
    for (int i = bottom; i < top; ++i)
        rim.push_back(parent(i, right));
    for (int j = right; j > left; --j)
        rim.push_back(parent(top, j));
    for (int i = top; i > bottom; --i)
        rim.push_back(parent(i, left));
    const auto spoke = [&](uint32_t i) { return (position(i) - origin).NormalizeOr({}); };
    const auto seam = (position(branch(exit, 0)) - axis[exit]).NormalizeOr({});
    std::rotate(rim.begin(), std::max_element(rim.begin(), rim.end(), [&](uint32_t a, uint32_t b) {
        return Vector3::Dot(spoke(a), seam) < Vector3::Dot(spoke(b), seam);
    }), rim.end());
    const int count = static_cast<int>(rim.size());
    rim.push_back(rim.front());
    std::vector<float> arc(count + 1);
    for (int i = 1; i <= count; ++i)
        arc[i] = arc[i - 1] + (position(rim[i]) - position(rim[i - 1])).Length();
    if (arc.back() < radius * 3)
        return false;
    for (auto& f : arc)
        f /= arc.back();

    for (int i = bottom; i < top; ++i)
        m_Cuts.emplace_back(cell(i, left), cell(i, right));
    m_Cuts.emplace_back(index, index + exit * sides * 6);
    const auto cap = index + rows * sides * 6;
    m_Cuts.emplace_back(cap, cap + 3 * (sides - 2));

    // Carry grain across the saddle in both charts. Switch the primary
    // chart only inside the band shaded entirely from the second one.
    float length = 0;
    for (int i = 1; i <= rows; ++i)
        length += (axis[i] - axis[i - 1]).Length();
    const float rate = (mesh.Vertices[branch(rows, 0)].TexCoords[1] -
                        mesh.Vertices[branch(0, 0)].TexCoords[1]) / length;
    const float span = (axis[exit] - origin).Length() * rate;
    // Each child sample needs its own parent coordinate, including on
    // low-detail stems where the rim has fewer vertices than the limb.
    int edge = 0;
    for (int j = 0; j <= sides; ++j)
    {
        const float u = float(j) / sides;
        while (edge + 1 < count && arc[edge + 1] < u)
            ++edge;
        const float f = (u - arc[edge]) / std::max(0.000001f, arc[edge + 1] - arc[edge]);
        for (int k = 0; k < 2; ++k)
        {
            const float uv = std::lerp(mesh.Vertices[rim[edge]].TexCoords[k], mesh.Vertices[rim[edge + 1]].TexCoords[k], f);
            mesh.TexCoords1[2 * branch(exit, j) + k] = std::lerp(uv, mesh.Vertices[center].TexCoords[k], 0.86f);
        }
    }
    std::vector<uint32_t> prev = rim;
    for (float t : {0.19f, 0.398f, 0.40f, 0.58f, 0.79f})
    {
        std::vector<uint32_t> next;
        for (int i = 0; i <= count; ++i)
        {
            const auto a = rim[i];
            const int j = std::min(int(arc[i] * sides), sides - 1);
            const auto b = branch(exit, j);
            const float f = arc[i] * sides - j;
            const auto end = position(b) * (1 - f) + position(b + 1) * f;
            const auto n = normal(a);
            const auto m = (normal(b) * (1 - f) + normal(b + 1) * f).NormalizeOr(n);
            // Start radially inward along the lip, then turn parallel to the
            // limb. The two controls stay inside the convex hull of each
            // sector even on the short, shaded side of an oblique fork.
            const auto start = position(a);
            const auto shoulder = start * 0.66f + origin * 0.34f;
            const auto heel = end - (axis[exit] - origin) * 0.43f;
            const float u = 1 - t;
            const auto p = (start * u + shoulder * (3 * t)) * (u * u) +
                           (end * t + heel * (3 * u)) * (t * t);
            const auto smooth = (n * (u * u) + m * (t * t)).NormalizeOr(n);
            Vertex vertex{};
            for (int k = 0; k < 3; ++k)
            {
                vertex.Position[k] = p[k];
                vertex.Normal[k] = smooth[k];
                const float tint = std::lerp(mesh.Color0[4 * b + k], mesh.Color0[4 * (b + 1) + k], f);
                mesh.Color0.push_back(std::lerp(mesh.Color0[4 * a + k], tint, t));
            }
            mesh.Color0.push_back(std::clamp((t - 0.4f) / 0.6f, 0.0f, 1.0f));
            for (int k = 0; k < 2; ++k)
            {
                const float trunk = std::lerp(mesh.Vertices[a].TexCoords[k], mesh.Vertices[center].TexCoords[k], t * 0.86f);
                const float limb = std::lerp(mesh.Vertices[b].TexCoords[k], mesh.Vertices[b + 1].TexCoords[k], f);
                const float child = k ? std::max(0.005f, limb - (1 - t) * span) : limb;
                vertex.TexCoords[k] = t < 0.4f ? trunk : child;
                mesh.TexCoords1.push_back(trunk);
                mesh.TexCoords1[2 * a + k] = mesh.Vertices[a].TexCoords[k];
            }
            next.push_back(static_cast<uint32_t>(mesh.Vertices.size()));
            mesh.Vertices.push_back(vertex);
            if (i)
                mesh.Indices.insert(mesh.Indices.end(), {prev[i-1],prev[i],next[i-1], prev[i],next[i],next[i-1]});
        }
        prev.swap(next);
    }
    int i = 0, j = 0;
    while (i < count || j < sides)
    {
        const auto end = branch(exit, j);
        if (j == sides || (i < count && arc[i + 1] * sides < j + 1))
        {
            mesh.Indices.insert(mesh.Indices.end(), {prev[i],prev[i+1],end});
            ++i;
        }
        else
        {
            mesh.Indices.insert(mesh.Indices.end(), {prev[i],end+1,end});
            ++j;
        }
    }
    return true;
}

// Keep offsets stable until all stems and their dependent growth are done.
void PlantBuilder::FinishCollars()
{
    if (m_Cuts.empty())
        return;
    auto& indices = m_Asset.Wood.Indices;
    std::sort(m_Cuts.begin(), m_Cuts.end());
    size_t dst = 0, src = 0;
    for (const auto& cut : m_Cuts)
    {
        while (src < cut.first)
            indices[dst++] = indices[src++];
        src = cut.second;
    }
    while (src < indices.size())
        indices[dst++] = indices[src++];
    indices.resize(dst);

    // Remove the hidden disks and buried rings from exports and bounds.
    auto& mesh = m_Asset.Wood;
    std::vector<uint32_t> remap(mesh.Vertices.size());
    for (auto v : indices)
        remap[v] = 1;
    uint32_t used = 0;
    for (size_t i = 0; i < remap.size(); ++i)
    {
        if (!remap[i])
            continue;
        if (used != i)
        {
            mesh.Vertices[used] = mesh.Vertices[i];
            std::copy_n(mesh.TexCoords1.data() + 2 * i, 2, mesh.TexCoords1.data() + 2 * used);
            std::copy_n(mesh.Color0.data() + 4 * i, 4, mesh.Color0.data() + 4 * used);
        }
        remap[i] = used++;
    }
    for (auto& v : indices)
        v = remap[v];
    mesh.Vertices.resize(used);
    mesh.TexCoords1.resize(2 * used);
    mesh.Color0.resize(4 * used);
    m_Cuts.clear();
}

// The bark shader reads the parent grain from UV1 and its inverse weight
// from vertex alpha. On either side of contact, fade over one branch radius.
void PlantBuilder::BlendCollar(size_t first, size_t firstIndex, float radius)
{
    auto& mesh = m_Asset.Wood;
    const auto position = [&](size_t i) {
        const auto& p = mesh.Vertices[i].Position;
        return Vector3{p[0], p[1], p[2]};
    };
    const float width = radius * m_Size;
    const float reach = width * 1.75f;
    auto bounds = Mathematics::AABB::Empty();
    for (size_t i = first; i < mesh.Vertices.size(); ++i)
        bounds.Expand(position(i));
    bounds.Inflate({reach, reach, reach});
    std::vector<const TrunkPatch*> nearby;
    for (const auto& patch : m_Trunk)
        if (!Mathematics::AABB::Intersection(bounds, patch.Bounds).IsEmpty())
            nearby.push_back(&patch);
    for (size_t i = first; i < mesh.Vertices.size(); ++i)
    {
        const auto p = position(i);

        float best = reach * reach;
        size_t corners[3]{};
        Vector3 hit;
        const auto consider = [&](size_t a, size_t b, size_t c) {
            const auto q = Mathematics::ClosestPointOnTriangle(p, position(a), position(b), position(c));
            const float distance = (q - p).LengthSquared();
            if (distance < best)
            {
                best = distance;
                hit = q;
                corners[0] = a;
                corners[1] = b;
                corners[2] = c;
            }
        };
        for (const auto* candidate : nearby)
        {
            const auto& patch = *candidate;
            const auto& box = patch.Bounds;
            const Vector3 closest{std::clamp(p.x, box.min.x, box.max.x), std::clamp(p.y, box.min.y, box.max.y),
                                  std::clamp(p.z, box.min.z, box.max.z)};
            if ((p - closest).LengthSquared() >= best)
                continue;
            for (int r = 0; r < patch.Rows; ++r)
                for (int j = 0; j < patch.Columns; ++j)
                {
                    const auto a = patch.First + r * patch.Stride + j;
                    const auto c = a + patch.Stride;
                    consider(a, a + 1, c);
                    consider(a + 1, c + 1, c);
                }
        }
        if (corners[0] == corners[1])
            continue;

        const auto a = position(corners[0]);
        const auto ab = position(corners[1]) - a, ac = position(corners[2]) - a;
        const auto area = Vector3::Cross(ab, ac);
        const float total = area.LengthSquared();
        if (total < 1e-20f)
            continue;
        const float b = Vector3::Dot(Vector3::Cross(hit - a, ac), area) / total;
        const float c = Vector3::Dot(Vector3::Cross(ab, hit - a), area) / total;
        const float weights[] = {1 - b - c, b, c};
        Vector3 normal{}, tint{};
        Mathematics::Vector2 uv{};
        for (int j = 0; j < 3; ++j)
        {
            const auto& v = mesh.Vertices[corners[j]];
            uv = uv + Mathematics::Vector2{v.TexCoords[0], v.TexCoords[1]} * weights[j];
            for (int k = 0; k < 3; ++k)
            {
                normal[k] += v.Normal[k] * weights[j];
                tint[k] += mesh.Color0[4 * corners[j] + k] * weights[j];
            }
        }
        // Project an extra band beyond the fade so the last blended
        // triangle still samples the bark tile at all three corners.
        mesh.TexCoords1[i * 2] = uv.x;
        mesh.TexCoords1[i * 2 + 1] = uv.y;
        const float t = std::clamp((std::sqrt(best) / width - 0.13f) / 0.92f, 0.0f, 1.0f);
        const float blend = 1 - t * t * (3 - 2 * t);
        auto& v = mesh.Vertices[i];
        const Vector3 child{v.Normal[0], v.Normal[1], v.Normal[2]};
        normal = (normal * blend + child * (1 - blend)).NormalizeOr(child);
        for (int k = 0; k < 3; ++k)
        {
            v.Normal[k] = normal[k];
            auto& channel = mesh.Color0[4 * i + k];
            channel = std::lerp(channel, tint[k], blend);
        }
        mesh.Color0[4 * i + 3] = 1 - blend;
    }

    // Reject triangles that straddle the back seam or outgrow the padding
    // at low detail. Interpolating across them would sample unrelated paint.
    for (size_t i = firstIndex; i < mesh.Indices.size(); i += 3)
    {
        const auto* triangle = mesh.Indices.data() + i;
        const float u = mesh.TexCoords1[2 * triangle[0]];
        for (int j = 0; j < 3; ++j)
        {
            const float parentU = mesh.TexCoords1[2 * triangle[j]];
            if (parentU == 0 || std::abs(parentU - u) > 0.12f)
            {
                for (int k = 0; k < 3; ++k)
                    mesh.Color0[4 * triangle[k] + 3] = 1;
                break;
            }
        }
    }
}

void PlantBuilder::Stem(const std::vector<Vector3>& path, float baseRadius, float tipRadius, uint32_t color,
                        Paint paint, int sides, float flex)
{
    if (path.size() < 2)
        return;
    Begin(paint, color);
    Mesh& mesh = flex > 0 ? m_Asset.Foliage : m_Asset.Wood;
    const bool bark = paint == Paint::Bark || paint == Paint::Birch;
    const bool rooted = std::abs(path.front().y) < 0.0001f && path[1].y > baseRadius * 0.44f;
    const bool canopy = paint == Paint::Bark && m_Specimen > 0 && m_Specimen < 99 && m_Specimen % 9 < 4;
    const bool timber = canopy && baseRadius > 0.185f && path.size() >= 3;
    const int steps = path.size() < 3 ? 1 : timber ? 3 + int(Detail * 11) :
        sides >= 9 ? 1 + int(Detail * 8) : (sides >= 6 ? 1 + int(Detail * 3) : 1);
    if (timber)
        sides += 4;
    sides = std::max(3, int(std::round(sides * (0.36f + Detail))));
    const int last = static_cast<int>(path.size()) - 1;
    const int count = last * steps;
    const auto first = static_cast<uint32_t>(mesh.Vertices.size());
    const auto firstIndex = mesh.Indices.size();
    // Narrow branches use a smaller section of the grain. Use the existing
    // phase as its origin so the placement of later growth stays unchanged.
    const bool oak = m_Specimen == 0 && paint == Paint::Bark;
    const bool alongGrain = oak || canopy;
    const bool buttress = (oak || (timber && path.front().y > 0)) && path.back().y == 0;
    const auto woodColor = m_Color;
    float length = 0;
    for (size_t i = 1; i < path.size(); ++i)
        length += (path[i] - path[i - 1]).Length();
    const float span = std::clamp(0.12f + length * 0.179f, 0.21f, 1.0f);
    const float origin = oak ? Random(0, 1 - span) : m_Phase * (1 - span);
    float distance = 0;
    // Keep a minimum number of texels on fine shoots. Full wraps are
    // reserved for stems with a repeating pattern around their section.
    const bool wrapped = paint == Paint::Cactus;
    const float girth = kPi * (baseRadius + tipRadius);
    const float density = alongGrain ? span / std::max(0.001f, length) : 1 / std::max({length, girth, 0.001f});
    const float extent = wrapped ? 1 : alongGrain ? span : std::clamp(length * density, 0.052f, 1.0f);
    const float start = alongGrain ? origin : m_Phase * (1 - extent);
    Vector3 previous, firstAxis, lastAxis;
    float previousRadius = 0;
    float arc = 0;
    Vector3 right;
    for (int row = 0; row <= count; ++row)
    {
        const int i = std::min(row / steps, last - 1);
        const float u = float(row - steps * i) / steps;
        const float v = float(row) / count;
        const auto& a = path[i];
        const auto& b = path[i + 1];
        if (alongGrain && i && row == i * steps)
            distance += (a - path[i - 1]).Length();

        const auto incoming = (b - path[std::max(i - 1, 0)]) * 0.5f;
        const auto outgoing = (path[std::min(i + 2, last)] - a) * 0.5f;
        const auto cubic = (a - b) * 2 + incoming + outgoing;
        const auto quadratic = (b - a) * 3 - incoming * 2 - outgoing;
        const auto center = a + ((cubic * u + quadratic) * u + incoming) * u;
        auto axis = ((cubic * (3 * u) + quadratic * 2) * u + incoming).NormalizeOr({0, 1, 0});
        // Retain girth at the knee of a root. Turn its section toward
        // the ground to meet the soil with a broad, level contact patch.
        const float taper = buttress ? v * v * (1.84f - 0.84f * v) : v;
        float radius = std::max(0.00005f, std::lerp(baseRadius, tipRadius, taper));
        if (timber && !rooted && baseRadius > tipRadius)
        {
            // Ease an embedded branch into its parent. A full-size first ring
            // near the surface would protrude like the sawn end of a log.
            const float entry = std::min(1.0f, (distance + u * (b - a).Length()) / baseRadius);
            radius *= 0.24f + 0.76f * std::sqrt(entry * (2 - entry));
        }
        if (bark && steps > 1)
        {
            // A wide trunk would otherwise fold through itself at a tight turn.
            // Ease the ring frame through the corner while keeping branch anchors fixed.
            const float weight = std::clamp(radius / std::max((b - a).Length(), 0.001f), 0.0f, 0.85f);
            const float turn = u * u * (3 - 2 * u);
            const auto broad = (incoming * (1 - turn) + outgoing * turn).NormalizeOr(axis);
            axis = (axis * (1 - weight) + broad * weight).NormalizeOr(axis);
        }
        if (buttress && row > count - steps)
        {
            const float turn = u * u * (3 - 2 * u);
            axis = (axis * (1 - turn) + Vector3{0,-turn,0}).NormalizeOr({0,-1,0});
        }
        if (rooted && row < steps)
        {
            const float blend = float(row) / steps;
            axis = (axis * blend + Vector3{0, 1 - blend, 0}).NormalizeOr({0, 1, 0});
        }
        if (row == 0)
            right = std::abs(axis.x) > 0.9f ? Vector3{0, 0, 1} : Vector3{1, 0, 0};
        const auto across = Vector3::Cross(axis, right).NormalizeOr({0, 0, 1});
        right = Vector3::Cross(across, axis).NormalizeOr({1, 0, 0});
        if (row)
        {
            const auto delta = center - previous;
            const float taperDelta = radius - previousRadius;
            arc += std::sqrt(Vector3::Dot(delta, delta) + taperDelta * taperDelta);
        }
        previous = center;
        previousRadius = radius;
        const float width = wrapped ? 1 : std::clamp(2 * kPi * radius * density, 0.032f, 1.0f);
        const float offset = (1 - width) * (0.25f + 0.5f * m_Phase);
        for (int j = 0; j <= sides; ++j)
        {
            const float s = float(j) / sides;
            const float angle = (j == sides ? 0 : 2 * kPi * s) + (bark ? 0.62f * v : 0.0f);
            const float ridge = bark ? 1 + 0.09f * std::cos(angle * 5 - 2 * v) + 0.04f * std::sin(angle * 3 + v)
                                        + (buttress ? 0.066f * std::sin(angle * 8 + 4 * v + m_Phase) : 0) : 1;
            const auto normal = right * std::cos(angle) + across * std::sin(angle);
            auto position = center + normal * (radius * ridge);
            if (buttress)
            {
                // Spread the buried ring along the direction of growth.
                // This rounds the visible heel before the root enters the soil.
                const float ground = 1 - std::clamp(center.y / (radius * 1.41f), 0.0f, 1.0f);
                const auto direction = Vector3{b.x - a.x,0,b.z - a.z}.NormalizeOr({1,0,0});
                const float flare = std::abs(Vector3::Dot(normal, direction)) * ground * ground;
                position.x += normal.x * (radius * 0.73f * flare);
                position.z += normal.z * (radius * 0.42f * flare);
                // The underside of the arch receives little direct light.
                const float shade = std::clamp(0.94f + 0.83f * normal.y - 0.24f * ground, 0.21f, 1.41f);
                m_Color = {woodColor.r * shade, woodColor.g * shade, woodColor.b * shade, 1};
            }
            if (rooted || (bark && center.y >= 0))
                position.y = std::max(0.0f, position.y);
            auto surfaceNormal = normal;
            if (timber)
            {
                const float taperSlope = (baseRadius - tipRadius) / std::max(0.01f, length);
                surfaceNormal = normal + axis * taperSlope;
            }
            Point(mesh, position, surfaceNormal, {offset + s * width, 0}, flex * v);
            mesh.Vertices.back().TexCoords[1] = arc;
        }
        if (row)
            Connect(mesh, sides);
        if (row == 0)
            firstAxis = axis;
        lastAxis = axis;
    }
    // Normalize by the sampled curve, not the number of control points.
    for (int row = 0; row <= count; ++row)
    {
        const auto ring = first + row * (sides + 1);
        const float t = arc > 0 ? mesh.Vertices[ring].TexCoords[1] / arc : float(row) / count;
        const float grain = (m_Tile.y + 0.02f + 0.96f * (start + extent * t)) * 0.25f;
        for (int j = 0; j <= sides; ++j)
            mesh.Vertices[ring + j].TexCoords[1] = grain;
    }
    const bool mainTrunk = timber && rooted && !first && flex == 0;
    if (mainTrunk)
        IndexTrunk(count, sides);
    const bool attached = !mainTrunk && (timber || (oak && baseRadius > 0.19f)) && flex == 0 && !m_Trunk.empty();
    if (attached && (buttress || rooted))
        BlendCollar(first, firstIndex, baseRadius);

    // End grain needs its own disk. The side ring has a constant V and
    // cannot carry a two-dimensional texture or a cap normal.
    for (const bool tip : {false, true})
    {
        const auto cap = first + (tip ? count * (sides + 1) : 0);
        const auto base = static_cast<uint32_t>(mesh.Vertices.size());
        const float faceRadius = std::clamp((tip ? tipRadius : baseRadius) * density, 0.034f, 0.42f);
        for (int j = 0; j < sides; ++j)
        {
            const float angle = 2 * kPi * j / sides;
            Point(mesh, {}, tip ? lastAxis : firstAxis * -1,
                  {0.5f + faceRadius * std::cos(angle), 0.5f + faceRadius * std::sin(angle)}, tip ? flex : 0);
            std::copy_n(mesh.Vertices[cap + j].Position, 3, mesh.Vertices.back().Position);
        }
        for (uint32_t j = 1; j + 1 < static_cast<uint32_t>(sides); ++j)
            if (tip)
                mesh.Indices.insert(mesh.Indices.end(), {base, base+j, base+j+1});
            else
                mesh.Indices.insert(mesh.Indices.end(), {base, base+j+1, base+j});
    }
    if (!mainTrunk && bark && (buttress || rooted || timber || baseRadius >= 0.1f))
        FitBarkChart(mesh, first, count, sides);
    if (attached && !buttress && !rooted && !JoinLimb(first, firstIndex, count, sides, baseRadius * m_Size))
        BlendCollar(first, firstIndex, baseRadius);
    // Use the finished root rings so the moss sits on the surface even
    // when the stem turns or changes girth. Keep the growth stream intact.
    if (buttress && flex == 0 && sides >= 5 && baseRadius > 0.13f && m_Phase > 0.18f)
    {
        const int habitat = SpecimenHabitat(m_Specimen);
        if (habitat == 0 || habitat == 1 || habitat == 3 || habitat == 5 || habitat == 6 || habitat == 10)
            RootMoss(first, sides, count, baseRadius, habitat);
    }
}

void PlantBuilder::RootMoss(size_t first, int sides, int rows, float radius, int habitat)
{
    auto& mesh = m_Asset.Wood;
    const auto tile = m_Tile;
    const auto color = m_Color;
    m_Tile = {3, 0};
    const bool marsh = habitat == 3 || habitat == 10;
    Tint(marsh ? 0x346541 : 0x535e10);
    const auto shade = m_Color;
    Tint(marsh ? 0x9fbc49 : 0xb9c929);
    const auto sun = m_Color;
    const int start = int(rows * (0.13f + m_Phase * 0.28f));
    const int stop = std::min(rows, std::max(start + 2, int(rows * (0.69f + m_Phase * 0.23f))));
    const auto mat = mesh.Vertices.size();
    const int width = 3 + int(Detail * 4);
    float crest = 0;
    for (int i = start; i <= stop; ++i)
    {
        const auto ring = first + i * (sides + 1);
        // Follow the upward normal continuously through the wrap.
        float highest = -2;
        int top = 0;
        for (int j = 0; j < sides; ++j)
        {
            const float up = mesh.Vertices[ring + j].Normal[1];
            if (up > highest)
            {
                highest = up;
                top = j;
            }
        }
        crest = i == start ? float(top) : crest + std::clamp(std::remainder(top - crest, float(sides)), -0.65f, 0.65f);
        const float t = float(i - start) / (stop - start);
        const float wave = std::sin(19 * t + 6 * m_Phase);
        const float swell = std::sqrt(4 * t * (1 - t)) * (0.83f + 0.17f * wave);
        const float drift = 0.035f * std::sin(7 * t + m_Phase * 8);
        for (int j = -width; j <= width; ++j)
        {
            const float f = float(j) / width;
            const float edge = 1 - f * f;
            const float fringe = 0.033f * std::sin(27 * t + 4 * f + 9 * m_Phase);
            const float angle = crest / sides + drift + f * (0.009f + (0.139f + fringe) * swell);
            const float u = (angle - std::floor(angle)) * sides;
            const int index = std::min(int(u), sides - 1);
            const auto& a = mesh.Vertices[ring + index];
            const auto& b = mesh.Vertices[ring + index + 1];
            Vector3 point, normal;
            for (int k = 0; k < 3; ++k)
            {
                point[k] = std::lerp(a.Position[k], b.Position[k], u - index) / (k ? m_Size : m_Spread);
                normal[k] = std::lerp(a.Normal[k], b.Normal[k], u - index);
            }
            const float tip = std::sin(7 * f - 31 * t + 3 * wave);
            const float pile = swell * edge * (0.163f + 0.041f * tip);
            point = point + normal * ((pile - 0.032f) * radius);
            point.y = std::max(0.0f, point.y);
            const float light = std::clamp(0.04f + 0.81f * edge * swell + 0.13f * tip - 0.19f * normal.x, 0.0f, 1.0f);
            m_Color = {std::lerp(shade.r, sun.r, light), std::lerp(shade.g, sun.g, light),
                       std::lerp(shade.b, sun.b, light), 1};
            Point(mesh, point, normal, {0.14f * m_Phase + t * 0.85f, 0.5f + f * (0.047f + 0.167f * swell)}, 0);
        }
        if (i != start)
            Connect(mesh, 2 * width);
    }
    MossFringe(mat, stop - start, width, radius * 0.38f, marsh);
    m_Color = color;
    m_Tile = tile;
}

// Sample across the finished mat, including its margins. Keep this detail
// stream independent of the tree so a finer fringe never rerolls the crown.
void PlantBuilder::MossFringe(size_t first, int rows, int half, float size, bool marsh)
{
    if (rows < 2)
        return;
    const auto random = m_Random;
    const auto phase = m_Phase;
    const auto color = m_Color;
    const auto tile = m_Tile;
    const auto& mat = m_Asset.Wood.Vertices;
    const int count = 2 + int(rows * (0.22f + 0.58f * Detail));
    for (int i = 0; i < count; ++i)
    {
        const float t = (i + Random(0.13f, 0.87f)) / count;
        const int row = std::clamp(int(t * rows + 0.5f), 1, rows - 1);
        const int col = std::clamp(int(Random(1, 2 * half)), 1, 2 * half - 1);
        const auto& v = mat[first + row * (2 * half + 1) + col];
        const Vector3 base{v.Position[0] / m_Spread, v.Position[1] / m_Size, v.Position[2] / m_Size};
        const Vector3 n{v.Normal[0], v.Normal[1], v.Normal[2]};
        const float length = size * Random(0.46f, 1.18f) * std::sqrt(4 * t * (1 - t));
        if (base.y < 0.76f * length)
            continue;
        const float lean = n.x + Random(-0.74f, 0.74f);
        MossCushion(base, Vector3{0.78f, 0.64f, 0.72f} * length, lean,
                    marsh ? 0x3f641f : 0x4c5c0c, marsh ? 0x9ebd43 : 0xd4db25, n);
    }
    m_Phase = phase;
    m_Color = color;
    m_Tile = tile;
    m_Random = random;
}

// Copy the terminal ring so the cap has a disk chart and a face normal of its own.
void PlantBuilder::CloseWoodTip(int sides, Vector3 normal)
{
    auto& wood = m_Asset.Wood;
    const auto end = static_cast<uint32_t>(wood.Vertices.size());
    for (int j = 0; j < sides; ++j)
    {
        const float angle = 2 * kPi * j / sides;
        Point(wood, {}, normal, {0.5f + 0.05f * std::cos(angle), 0.5f + 0.05f * std::sin(angle)}, 0);
        std::copy_n(wood.Vertices[end - sides - 1 + j].Position, 3, wood.Vertices.back().Position);
    }
    for (uint32_t j = 1; j + 1 < static_cast<uint32_t>(sides); ++j)
        wood.Indices.insert(wood.Indices.end(), {end, end + j, end + j + 1});
}

void PlantBuilder::Oval(Vector3 center, Vector3 radii, uint32_t color, Paint paint, int sides, float flex)
{
    Begin(paint, color);
    Mesh& mesh = flex > 0.0f ? m_Asset.Foliage : m_Asset.Wood;
    sides = std::max(4, int(std::round((sides >= 8 ? sides + 4 : sides) * (0.36f + Detail))));
    const int rows = std::max(3, sides / 2);
    const auto tint = m_Color;
    const bool cushion = paint == Paint::Moss;
    const float phase = m_Phase * 2 * kPi;
    for (int i = 0; i <= rows; ++i)
    {
        const float v = float(i) / rows;
        const float lat = (v - 0.5f) * kPi;
        const float thickness = radii.y / std::max(0.0001f, std::min(radii.x, radii.z));
        const float disk = 0.5f + std::copysign(0.5f * (1 - std::cbrt(std::max(0.0f, std::cos(lat)))), lat);
        const float latitude = std::lerp(disk, v, std::clamp(thickness * 2.7f, 0.0f, 1.0f));
        for (int j = 0; j <= sides; ++j)
        {
            const float u = float(j) / sides;
            const float theta = u * kPi * 2;
            const float wave = cushion ? std::cos(theta * 3 + phase + 4 * v) + 0.61f * std::sin(5 * theta - phase) : 0;
            const float ridge = paint == Paint::Cactus ? 1.0f + 0.085f * std::cos(theta * 8) : 1 + 0.118f * wave;
            const Vector3 dir{std::cos(lat) * std::cos(theta) * ridge, std::sin(lat),
                              -std::cos(lat) * std::sin(theta) * ridge};
            const Vector3 delta{dir.x * radii.x, dir.y * radii.y, dir.z * radii.z};
            const Vector3 normal{dir.x * radii.y * radii.z, dir.y * radii.x * radii.z, dir.z * radii.y * radii.x};
            if (cushion)
            {
                // Darken the recessed skirt. Scatter the top highlights across
                // the lobes instead of shading each tuft as a smooth sphere.
                const float light = std::clamp(0.31f + 1.09f * v - 0.19f * dir.x + wave * 0.16f * std::cos(lat), 0.25f, 1.58f);
                m_Color = {tint.r * light * light, tint.g * light, tint.b * (0.91f + 0.09f * light), 1};
            }
            const float along = cushion ? m_Phase * 0.46f + latitude * 0.52f : latitude;
            Point(mesh, center + delta, normal, {u,along}, flex * (0.45f + 0.55f * v));
        }
        if (i)
            Connect(mesh, sides);
    }
}

void PlantBuilder::Leaf(Vector3 start, Vector3 tip, float halfWidth, uint32_t color, Paint paint,
                        float bow, float roll)
{
    Begin(paint, color);
    ++m_Asset.Stats.Leaves;
    // Use this blade's existing phase so changing the margin never moves
    // a later branch. Vary the paint around the midrib, keeping it centered.
    const float phase = 2 * kPi * m_Phase;
    const float bias = std::sin(phase);
    const float sweep = std::cos(phase);
    const bool petal = paint == Paint::Petal;
    const float variety = petal ? 0.58f : 1.0f;
    halfWidth *= 1 + variety * (0.13f * bias + 0.064f * std::sin(3 * phase));
    bow *= 1 + 0.21f * sweep * variety;
    const float base = (0.051f + 0.048f * sweep) * variety;
    const float top = 1 - (0.079f + 0.073f * bias) * variety;
    const auto chart = [&](float u, float v) {
        const float side = (u - 0.5f) * (0.91f + 0.086f * std::sin(2 * phase));
        return Mathematics::Vector2{0.5f + side, std::lerp(base, top, v)};
    };
    const auto axis = (tip - start).NormalizeOr({0, 1, 0});
    const auto side = Vector3::Cross(axis, {0, 0, 1}).NormalizeOr({1, 0, 0});
    const auto across = side * std::cos(roll) + Vector3::Cross(axis, side) * std::sin(roll);
    const auto forward = Vector3::Cross(axis, across);
    Mesh& mesh = m_Asset.Foliage;
    const float length = std::max((tip - start).Length(), 0.0001f);
    const float uvWidth = std::clamp(2 * halfWidth / length, 0.045f, 1.0f);
    const float curl = halfWidth * Random(-0.2f, 0.25f);
    const bool oak = paint == Paint::Leaf && m_Specimen == 0;
    if (m_Specimen == 29 && paint == Paint::Grass)
    {
        // A screw-palm blade leaves the rosette almost upright and curls down
        // past the crown. Transport the folded section around that whole arc.
        const auto up = Vector3{0, 1, 0};
        const auto lateral = Vector3::Cross(axis, up).NormalizeOr(side);
        const auto delta = tip - start;
        const int rows = 8 + int(22 * Detail);
        for (int i = 0; i <= rows; ++i)
        {
            const float t = float(i) / rows;
            const float arc = t * (1 - t) * 4;
            const float sweep = t * t * (3 - 2 * t);
            const auto offset = Vector3{delta.x, 0, delta.z};
            const auto center = start + offset * sweep + up * (delta.y * t + arc * bow) + lateral * (arc * curl);
            const auto tangent = (offset * (1.5f * arc) + up * delta.y +
                (up * bow + lateral * curl) * (4 - 8 * t)).NormalizeOr(axis);
            const auto face = Vector3::Cross(tangent, lateral).NormalizeOr(forward);
            const float twist = roll + 0.38f * (t - 0.5f);
            const auto rib = lateral * std::cos(twist) + face * std::sin(twist);
            const auto normal = Vector3::Cross(tangent, rib).NormalizeOr(face);
            const float width = halfWidth * (0.74f + 0.37f * arc) * (1.002f - t * t);
            for (int j = -2; j <= 2; ++j)
            {
                const float f = j * 0.5f;
                const auto point = center + rib * (f * width) + normal * (width * (1 - std::abs(f)) * 0.31f);
                Point(mesh, point, normal + rib * (0.53f * f), chart(0.5f + f * width / (length + bow), t), t);
            }
            if (i)
                Connect(mesh, 4, true);
        }
        return;
    }
    if (Detail < 0.14f && !oak)
    {
        // A folded kite keeps the base, tip, midpoint bow and wind weights at minimum detail.
        const auto mid = (start + tip) * 0.5f + Vector3{0, bow, 0} + forward * curl;
        const auto first = static_cast<uint32_t>(mesh.Vertices.size());
        Point(mesh, start, forward, chart(0.5f, 0), 0);
        Point(mesh, mid - across * halfWidth, forward, chart(0.5f - 0.5f * uvWidth, 0.5f), 0.5f);
        Point(mesh, mid + across * halfWidth, forward, chart(0.5f + 0.5f * uvWidth, 0.5f), 0.5f);
        Point(mesh, tip, forward, chart(0.5f, 1), 1);
        mesh.Indices.insert(mesh.Indices.end(), {first, first + 1, first + 2, first + 1, first + 3, first + 2});
        return;
    }
    const bool blade = paint == Paint::Grass || paint == Paint::Pine;
    const bool maple = paint == Paint::Leaf && m_Specimen == 2 && halfWidth > 0.12f;
    const bool plush = paint == Paint::Moss;
    const bool round = paint == Paint::Leaf && (m_Specimen == 9 || m_Specimen == 11 || m_Specimen == 27 ||
                       m_Specimen == 28 || m_Specimen == 61 || m_Specimen == 81);
    const bool heart = paint == Paint::Leaf && (m_Specimen == 16 ||
                       m_Specimen == 30 || m_Specimen == 34 || m_Specimen == 92);
    const float refinement = Detail * Detail;
    // Small background sprays share the same margin, with fewer subdivisions
    // across the blade. Keep more rows along the lobes than across the fold.
    const int leafRows = 10 * (1 + int((halfWidth > 0.255f ? 6.5f : 4.7f) * Detail));
    const bool shoot = paint == Paint::Moss && (m_Specimen == 6 || m_Specimen == 99);
    const bool broad = !blade && !shoot && halfWidth > 0.065f && m_Specimen > 0 && m_Specimen < 99;
    const int rows = oak ? leafRows : shoot ? 2 + int(5 * refinement) : heart ? 10 + int(22 * Detail) :
                     broad ? 4 + int(refinement * (maple ? 24 : 15)) : 2 + int(refinement * (blade ? 6 : 11));
    const int oakHalf = 1 + int(Detail * (halfWidth > 0.255f ? 2.8f : 1.24f));
    const int half = oak ? oakHalf : heart ? 3 + int(6 * Detail) : broad ? 1 + int(Detail * 2.4f) : !blade && halfWidth > 0.065f ? 1 + int(refinement * 2.0f) : 1;
    for (int i = 0; i <= rows; ++i)
    {
        const float v = float(i) / rows;
        const float bulge = v * (1 - v) * 4;
        const float scallop = std::sin(phase + (10 + 3 * bias) * v);
        if (oak)
        {
            const auto margin = OakMargin(v);
            for (int j = -half; j <= half; ++j)
            {
                const float f = float(j) / half;
                const float skew = f * (0.044f + 0.21f * curl / halfWidth);
                const float spine = v - 0.085f * bulge;
                const float along = std::lerp(spine, margin.x, std::abs(f)) + skew * bulge;
                // Fill individual sinuses on one side of younger blades.
                const float lobe = 0.927f + 0.069f * scallop + 0.085f * sweep * f;
                const float sinus = std::max(0.0f, 0.84f * bulge - margin.y);
                const float fill = 0.39f + 0.34f * std::sin(phase + 15 * v + f * 1.9f);
                const float lateral = f * (0.002f + margin.y * lobe + sinus * fill);
                const float arch = along * (1 - along) * 4;
                const auto center = start + (tip - start) * along + Vector3{0,bow,0} * arch;
                const float rise = curl * arch + halfWidth * (0.14f * arch - 0.12f * lateral * lateral);
                const auto point = center + across * (lateral * halfWidth) + forward * rise;
                const auto normal = forward + across * (0.32f * lateral) + axis * (0.61f * along - 0.22f);
                Point(mesh, point, normal, chart(0.5f + lateral * 0.46f, 0.04f + 0.92f * along), along);
            }
            if (i)
                Connect(mesh, 2 * half, true);
            continue;
        }
        // Keep the vein continuous. The two margins can carry different botanical profiles.
        float profile = std::pow(bulge, 0.78f) * (1.23f - v * 0.46f);
        if (paint == Paint::Grass)
            profile = 1 - v * v;
        else if (paint == Paint::Petal)
            profile = std::sqrt(bulge) * (0.46f + v);
        else if (maple)
            profile = bulge * (1.45f - v) * (1.26f - 0.61f * std::abs(std::sin(v * 3 * kPi)));
        else if (heart)
            profile = std::sqrt(bulge) * (1 - v) * (1.49f + 0.057f * std::sin(7 * kPi * v));
        else if (round || plush)
            profile = std::sqrt(bulge) * (0.67f + 0.54f * v) * (1 + 0.047f * std::sin(13 * v + 3 * m_Phase));
        const float fullness = 1 + variety * (0.094f * scallop + 0.18f * sweep * (v - 0.5f));
        const float width = halfWidth * (profile * fullness + 0.008f);
        const auto center = start + (tip - start) * v + Vector3{0, bow, 0} * bulge
                          + (forward * curl + across * (0.19f * halfWidth * sweep * variety)) * bulge;
        for (int j = -half; j <= half; ++j)
        {
            const float edge = float(j) / half;
            const float notch = heart ? 0.58f * std::pow(1 - v, 3.0f) * std::sin(std::abs(edge) * 2.26f) : 0;
            const float asymmetry = 1 + edge * variety * (0.084f * bias + 0.051f * scallop);
            const auto point = center + across * (edge * width * asymmetry) + forward * ((1 - edge * edge) * width * (0.28f + 0.097f * bias))
                               - axis * (notch * width);
            const auto normal = forward + across * (0.62f * edge) + axis * (v - 0.45f);
            // Keep the midrib narrow at the base without pinching the side veins into the tip.
            const float ratio = blade || shoot ? uvWidth : std::sqrt(uvWidth);
            const float span = std::clamp((profile + 0.008f) * ratio, 0.004f, 1.0f);
            const float side = plush ? edge * span * 0.13f + 0.18f + 0.64f * m_Phase : 0.5f + edge * 0.5f * span;
            const float along = plush ? 0.18f + 0.39f * m_Phase + 0.32f * v :
                                heart ? 0.32f + 0.67f * (v - notch * width / length) : v;
            Point(mesh, point, normal, chart(side, along), v);
        }
        if (i)
            Connect(mesh, 2 * half, true);
    }
}

void PlantBuilder::BananaBud(Vector3 anchor)
{
    Begin(Paint::Petal, 0x9e275e);
    const auto purple = m_Color;
    const int segments = 22 + 11 * int(8 * Detail);
    const int steps = 7 + int(15 * Detail);
    auto& mesh = m_Asset.Foliage;
    for (int i = 0; i <= steps; ++i)
    {
        const float v = float(i) / steps;
        const float swelling = std::sin(kPi * v);
        const float radius = 0.39f * std::max(0.0f, swelling) * (1.36f - 0.91f * v);
        for (int j = 0; j <= segments; ++j)
        {
            const float u = float(j) / segments;
            const float a = j == segments ? 0 : 2 * kPi * u;
            const float rib = a * 11 + 0.81f * v;
            const float shade = 0.99f + 0.26f * std::cos(rib) + 0.23f * std::sin(a);
            const Vector3 out{std::cos(a), 0, std::sin(a)};
            const auto point = anchor + out * (radius * (1 + 0.044f * std::cos(rib))) - Vector3{0, v * 1.54f, 0};
            const auto normal = out + Vector3{-out.z, 0, out.x} * (0.37f * std::sin(rib)) +
                                Vector3{0, 0.95f * std::cos(kPi * v) - 0.22f, 0};
            m_Color = {purple.r * shade, purple.g * shade, purple.b * shade, 1};
            Point(mesh, point, normal, {u, v}, 0.07f + 0.025f * v);
        }
        if (i)
            Connect(mesh, segments);
    }
}

void PlantBuilder::BananaBlade(Vector3 start, Vector3 elbow, Vector3 tip, float halfWidth, uint32_t color)
{
    // Both halves share the same curved, raised midrib and wind phase. The
    // outer edges open independently where the blade splits along a vein.
    Begin(Paint::Grass, color);
    ++m_Asset.Stats.Leaves;
    Mesh& mesh = m_Asset.Foliage;
    const auto green = m_Color;
    Tint(0xe2df48);
    const auto yellow = m_Color;
    const auto chord = tip - start;
    const float arch = std::clamp(1.09f - 1.24f * chord.NormalizeOr({0, 1, 0}).y, 0.0f, 1.0f);
    const float twist = Random(-0.19f, 0.19f);
    const float phase = m_Phase * 2 * kPi;
    const int panels = halfWidth < 0.2f ? 3 : 5 + int(Random(0.0f, 1.99f));
    const int rows = 4 + 2 * int(Detail * 5);
    const int columns = 4 + int(Detail * 7);
    // Sample the same centerline on either side to avoid cracks. Stagger
    // the splits by varying their sweep away from the centerline.
    // Use the physical distance down the midrib for both halves. A long
    // blade takes a narrow strip of the grass tile, even at the split tips.
    const auto midrib = [&](float t) {
        return start * ((1 - t) * (1 - t)) + elbow * (2 * t * (1 - t)) + tip * (t * t);
    };
    float distance[33]{};
    for (int i = 1; i <= 32; ++i)
        distance[i] = distance[i - 1] + (midrib(i / 32.0f) - midrib((i - 1) / 32.0f)).Length();
    const float reach = std::max(0.001f, distance[32]);
    float edges[7]{};
    for (int i = 1; i < panels; ++i)
        edges[i] = (i + Random(-0.19f, 0.19f)) / panels;
    edges[panels] = 1;
    for (float side : {-1.0f, 1.0f})
    {
        const bool far = chord.x * side < 0;
        const float fold = far ? -1.32f * arch - 0.17f : 0.31f * arch + 0.074f;
        float tear = 1;
        for (int panel = 0; panel < panels; ++panel)
        {
            const float split = panel + 1 == panels ? 1.0f :
                Random(0.0f, 1.0f) < 0.24f ? 0.86f : Random(0.106f, 0.621f);
            const float lift = Random(-0.12f, 0.12f);
            const float paint = Random(0.91f, 1.12f);
            for (int i = 0; i <= rows; ++i)
            {
                const float f = float(i) / rows;
                const float t = std::lerp(edges[panel], edges[panel + 1], f);
                const float swell = 4 * t * (1 - t);
                const float width = halfWidth * (0.009f + std::pow(swell, 0.49f) * (1.051f - 0.13f * t));
                const auto center = midrib(t);
                const int step = std::min(31, int(t * 32));
                const float station = std::lerp(distance[step], distance[step + 1], 32 * t - step) / reach;
                const auto axis = ((elbow - start) * (1 - t) + (tip - elbow) * t).NormalizeOr({0, 1, 0});
                const auto across = Vector3::Cross(axis, {0, 0, 1}).NormalizeOr({1, 0, 0});
                const auto face = Vector3::Cross(axis, across);
                const float angle = fold + twist * (2 * t - 1) + 0.144f * std::sin(5 * t + phase);
                const auto out = across * (side * std::cos(angle)) + face * std::sin(angle);
                const auto normal = Vector3::Cross(axis, out) * side;
                const float fluting = std::cos(f * 6 * kPi);
                const float rip = f < 0.5f ? tear : split;
                const float corner = std::abs(1 - 2 * f);
                for (int j = 0; j <= columns; ++j)
                {
                    // A narrow pair of columns colors the vein and its shaded lip
                    // at every level of detail. The cut starts beyond this lip.
                    const float rib = 0.068f - 0.046f * t;
                    const float s = j == 0 ? 0.0f : std::lerp(rib, 1.0f, float(j - 1) / (columns - 1));
                    const float open = rip < 1 ? std::max(0.0f, (s - rip) / (1 - rip)) * corner * corner : 0.0f;
                    const float notch = open * (f < 0.5f ? 0.067f : -0.046f);
                    const float margin = 1 + s * s * (0.043f * std::sin(t * 40 + phase) - 0.093f * open * open);
                    const float arc = (0.31f * s - (0.126f + 0.052f * side) * s * s) * swell + notch;
                    const float curl = s * (0.16f - 0.39f * s + 0.022f * fluting) + lift * open;
                    // On the inside of a tight arch, narrow the margin before it folds through itself.
                    const float turn = std::max(0.0f, Vector3::Dot(out, start + tip - elbow * 2));
                    const auto tangent = (elbow - start) * (1 - t) + (tip - elbow) * t;
                    const float room = std::max(0.001f, Vector3::Dot(tangent, tangent));
                    const float span = width * std::clamp(room / (room + 0.46f * turn * width), 0.31f, 1.0f);
                    const auto point = center + (out * (s * margin) + axis * arc + normal * curl) * span;
                    const auto n = normal + out * (0.78f * s - 0.16f) + axis * (0.11f * fluting);
                    const float glow = (far ? 0.83f : 1.12f) * (0.72f + t * 0.6f) * paint;
                    const float light = glow * (1 + 0.104f * fluting + 0.29f * s * s);
                    const float gold = j == 0 ? 1.0f : j == 1 ? 0.049f : 0.087f * s * s + 0.074f * open;
                    m_Color = {std::lerp(green.r * light, yellow.r, gold),
                               std::lerp(green.g * light, yellow.g, gold),
                               std::lerp(green.b * light, yellow.b, gold), 1};
                    // Align the grain with each arching cross vein.
                    const float acrossVein = std::min(0.41f, span / reach) * s;
                    Point(mesh, point, n, {0.064f + 0.872f * station, 0.43f + acrossVein}, t);
                }
                if (i)
                    Connect(mesh, columns, side > 0);
            }
            tear = split;
        }
    }
}

void PlantBuilder::Cap(Vector3 center, Vector3 radii, uint32_t color, uint32_t gillColor,
                       Paint paint, float wave, float tilt)
{
    const bool cracked = m_Specimen == 49 && paint == Paint::Spots;
    const bool spotted = paint == Paint::Spots && !cracked;
    const int segments = 12 + int(Detail * (spotted ? 130 : 68));
    const int rows = 4 + int(Detail * 16);
    const float phase = Random(0, 2 * kPi);
    Mesh& mesh = m_Asset.Foliage;
    for (const bool lower : {false, true})
    {
        Begin(lower ? Paint::Gills : paint, lower ? gillColor : color);
        m_Phase = phase / (2 * kPi);
        for (int i = 0; i <= rows; ++i)
        {
            const float v = float(i) / rows;
            const float r = std::sin(v * (0.5f * kPi));
            const float dome = std::cos(v * (0.5f * kPi));
            for (int j = 0; j <= segments; ++j)
            {
                const float u = float(j) / segments;
                const float angle = j == segments ? 0 : u * 2 * kPi;
                const float ripple = wave * std::sin(angle * 6 + phase);
                const float radial = r * (1 + ripple * 0.45f);
                const float fold = lower ? std::sin(angle * 24 + phase + 1.8f * r) : 0.0f;
                const float relief = fold * r * (1 - r);
                const float elevation = lower ? -0.48f * (1 - r) - 0.21f * relief :
                                        paint == Paint::Rings ? 0.34f * (1 - r * r) : dome;
                const float cant = spotted ? 0.18f * std::cos(angle) : 0;
                const Vector3 delta{radii.x * radial * std::cos(angle),
                                    radii.y * elevation + radii.x * r * (ripple * r + cant + tilt * std::sin(angle)),
                                    radii.z * radial * std::sin(angle)};
                const float slope = lower ? 0.29f : r;
                const float flute = lower ? 0.58f * std::cos(angle * 24 + phase + 1.8f * r) : 0;
                const Vector3 normal{slope * std::cos(angle) - flute * std::sin(angle), lower ? -1.0f : dome,
                                     slope * std::sin(angle) + flute * std::cos(angle) + (lower ? tilt : -tilt * dome)};
                // Disk charts keep spots and leaf veins continuous at the pole.
                // Gills need angular U, with a shorter radial step at the lip.
                const bool disk = !lower && (paint == Paint::Spots || paint == Paint::Leaf);
                const float radialUV = spotted ? v : r;
                const float depth = lower || paint == Paint::Rings ? r : std::lerp(r, v, 0.52f);
                const Mathematics::Vector2 uv = disk ?
                    Mathematics::Vector2{0.5f + 0.5f * radialUV * std::cos(angle), 0.5f + 0.5f * radialUV * std::sin(angle)} :
                    Mathematics::Vector2{u, std::sqrt(depth)};
                Point(mesh, center + delta, normal, uv, r * 0.14f);
                if (spotted && lower)
                {
                    // Warm transmitted light distinguishes each radial fin under the brim.
                    auto* tint = mesh.Color0.data() + mesh.Color0.size() - 4;
                    const float ridge = (0.5f + 0.5f * fold) * r;
                    tint[0] = tint[0] * 1.38f + 0.6f * ridge;
                    tint[1] = tint[1] * 1.48f + 0.35f * ridge;
                    tint[2] += 0.16f * ridge;
                }
            }
            if (i)
                Connect(mesh, segments, lower);
        }
    }
}

void PlantBuilder::Flower(Vector3 center, float radius, uint32_t color, int petals, uint32_t heart)
{
    const float angle = Random(0, kPi);
    for (int i = 0; i < petals; ++i)
    {
        const float theta = angle + i * (2 * kPi / petals);
        const Vector3 axis{std::cos(theta), std::sin(theta), Random(-0.45f, 0.1f)};
        Leaf(center, center + axis * radius, radius * 2.0f / petals, color, Paint::Petal, radius * 0.05f);
    }
    Oval(center + Vector3{0,0,-0.15f} * radius, Vector3{0.25f,0.25f,0.15f} * radius, heart, Paint::Fruit, 8, 0.1f);
}
}
