// Adapted from uraimo/NeDO.cpp v0.7.1 (Apache-2.0, commit 9c7ebd77db4813e1cab2c1bc62444a0c8fe61644).
// See Packages/nedo-baker/Licenses/Apache-2.0.txt and NOTICE.
#pragma once
#include "core.hpp"

namespace GameEngine::NedoBaker::Upstream {

// Double precision queries for saved poses. This BVH keeps original face IDs
// for reports and refits the same split tree at each frame.
namespace geometry {
struct Point {
  double x, y, z;
  Point operator+(Point b) const { return {x + b.x, y + b.y, z + b.z}; }
  Point operator-(Point b) const { return {x - b.x, y - b.y, z - b.z}; }
  Point operator*(double k) const { return {x * k, y * k, z * k}; }
  double dot(Point b) const { return x * b.x + y * b.y + z * b.z; }
  Point cross(Point b) const { return {y * b.z - z * b.y, z * b.x - x * b.z, x * b.y - y * b.x}; }
  double norm2() const { return dot(*this); }
  double length() const { return std::sqrt(norm2()); }
  double axis(int i) const { return i == 0 ? x : i == 1 ? y : z; }
};
inline Point point(const float *p) { return {p[0], p[1], p[2]}; }
inline Point segmentDelta(Point p, Point a, Point b) {
  Point e = b - a, q = p - a;
  return e.norm2() ? q - e * std::clamp(q.dot(e) / e.norm2(), 0., 1.) : q;
}
struct Triangle {
  Point v[3];
  // Moller-Trumbore. Strict segment endpoints exclude touching faces.
  bool hit(Point p, Point dir, double limit, bool *ambiguous = nullptr) const {
    Point a = v[1] - v[0], b = v[2] - v[0], s = p - v[0], h = dir.cross(b);
    double det = a.dot(h);
    if (det == 0)
      return false;
    Point q = s.cross(a);
    double u = s.dot(h) / det, w = dir.dot(q) / det, t = b.dot(q) / det;
    if (t <= 0 || t >= limit)
      return false;
    double edge = std::min({u, w, 1 - u - w});
    if (ambiguous && std::abs(edge) < 1e-10)
      *ambiguous = true;
    return edge >= 0;
  }
  bool crosses(const Triangle &b) const {
    for (int i = 0; i < 3; i++) {
      int j = (i + 1) % 3;
      if (hit(b.v[i], b.v[j] - b.v[i], 1) || b.hit(v[i], v[j] - v[i], 1))
        return true;
    }
    return false;
  }
  double distance2(Point p) const {
    Point a = v[1] - v[0], b = v[2] - v[0], q = p - v[0], n = a.cross(b);
    double u = q.cross(b).dot(n), w = a.cross(q).dot(n), det = n.norm2();
    if (det > 0 && u >= 0 && w >= 0 && u + w <= det)
      return q.dot(n) * q.dot(n) / det;
    return std::min({segmentDelta(p, v[0], v[1]).norm2(), segmentDelta(p, v[1], v[2]).norm2(),
                     segmentDelta(p, v[2], v[0]).norm2()});
  }
};
struct Box {
  Point lo{INFINITY, INFINITY, INFINITY}, hi{-INFINITY, -INFINITY, -INFINITY};
  void add(Point p) {
    lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
    hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
  }
  bool overlaps(const Box &b) const {
    return lo.x <= b.hi.x && hi.x >= b.lo.x && lo.y <= b.hi.y && hi.y >= b.lo.y && lo.z <= b.hi.z &&
           hi.z >= b.lo.z;
  }
  bool ray(Point p, Point dir) const {
    double near = 0, far = INFINITY;
    // All ray directions used for parity have strictly positive components.
    for (int k = 0; k < 3; k++) {
      near = std::max(near, (lo.axis(k) - p.axis(k)) / dir.axis(k));
      far = std::min(far, (hi.axis(k) - p.axis(k)) / dir.axis(k));
    }
    return near <= far;
  }
  double distance2(Point p) const {
    Point q{std::clamp(p.x, lo.x, hi.x), std::clamp(p.y, lo.y, hi.y), std::clamp(p.z, lo.z, hi.z)};
    return (p - q).norm2();
  }
};

class Surface {
  struct Node {
    Box bounds;
    U start, end, left = 0, right = 0;
  };
  const Words &indices;
  const float *xyz = nullptr;
  vector<Node> nodes;
  Words order;

  U build(U begin, U end) {
    U id = nodes.size();
    nodes.push_back({{}, begin, end});
    Box bounds;
    for (U i = begin; i < end; i++)
      for (Point p : face(order[i]).v)
        bounds.add(p);
    nodes[id].bounds = bounds;
    if (end - begin > 6) {
      U mid = begin + (end - begin) / 2;
      Point d = bounds.hi - bounds.lo;
      int axis = d.y > d.x && d.y >= d.z ? 1 : d.z > d.x ? 2 : 0;
      auto center = [&](U i) {
        auto t = face(i);
        return (t.v[0] + t.v[1] + t.v[2]).axis(axis);
      };
      std::nth_element(order.begin() + begin, order.begin() + mid, order.begin() + end,
                       [&](U i, U j) { return center(i) < center(j); });
      nodes[id].left = build(begin, mid);
      nodes[id].right = build(mid, end);
    }
    return id;
  }
  bool adjacent(U a, U b) const {
    for (U i = 0; i < 3; i++)
      for (U j = 0; j < 3; j++)
        if (indices[3 * a + i] == indices[3 * b + j])
          return true;
    return false;
  }
  void nearest(U id, Point p, double &best) const {
    auto &n = nodes[id];
    if (!n.left) {
      for (U k = n.start; k < n.end; k++)
        best = std::min(best, face(order[k]).distance2(p));
      return;
    }
    U a = n.left, b = n.right;
    double da = nodes[a].bounds.distance2(p), db = nodes[b].bounds.distance2(p);
    if (da > db) {
      std::swap(a, b);
      std::swap(da, db);
    }
    if (da < best)
      nearest(a, p, best);
    if (db < best)
      nearest(b, p, best);
  }
  U hits(U id, Point p, Point dir, bool &ambiguous) const {
    auto &n = nodes[id];
    if (!n.bounds.ray(p, dir))
      return 0;
    if (n.left)
      return hits(n.left, p, dir, ambiguous) + hits(n.right, p, dir, ambiguous);
    U count = 0;
    for (U k = n.start; k < n.end; k++)
      count += face(order[k]).hit(p, dir, INFINITY, &ambiguous);
    return count;
  }
  U crossings(U id, const Triangle &t, const Box &bounds, U self, U &first) const {
    auto &n = nodes[id];
    if (!n.bounds.overlaps(bounds))
      return 0;
    if (n.left) {
      U count = crossings(n.left, t, bounds, self, first);
      return count + crossings(n.right, t, bounds, self, first);
    }
    U count = 0;
    for (U i = n.start; i < n.end; i++) {
      U j = order[i];
      if (self != UINT32_MAX && (j <= self || adjacent(j, self)))
        continue;
      if (t.crosses(face(j))) {
        first = std::min(first, j);
        ++count;
      }
    }
    return count;
  }

public:
  explicit Surface(const Words &tri) : indices(tri), order(tri.size() / 3) {
    std::iota(order.begin(), order.end(), 0);
  }
  Triangle face(U i) const {
    auto ids = indices.data() + 3 * i;
    return {{point(xyz + 3 * ids[0]), point(xyz + 3 * ids[1]), point(xyz + 3 * ids[2])}};
  }
  void update(const float *p) {
    if (xyz == p)
      return;
    xyz = p;
    if (nodes.empty()) {
      build(0, order.size());
      return;
    }
    for (auto it = nodes.rbegin(); it != nodes.rend(); ++it) {
      Box box;
      if (it->left) {
        box = nodes[it->left].bounds;
        box.add(nodes[it->right].bounds.lo);
        box.add(nodes[it->right].bounds.hi);
      } else {
        for (U k = it->start; k < it->end; k++)
          for (Point v : face(order[k]).v)
            box.add(v);
      }
      it->bounds = box;
    }
  }
  double gap(Point p, bool closed) const {
    double d = INFINITY;
    nearest(0, p, d);
    d = std::sqrt(d);
    if (!closed || d < 1.e-10 || nodes[0].bounds.distance2(p) > 0)
      return d;
    // Retry with another direction if a ray grazes a shared edge.
    for (Point dir :
         {Point{1, .031417, .097173}, Point{.138321, 1, .081219}, Point{.223719, .114113, 1}}) {
      bool ambiguous = false;
      bool inside = hits(0, p, dir, ambiguous) % 2;
      if (!ambiguous)
        return inside ? -d : d;
    }
    throw std::runtime_error("Ambiguous triangle obstacle interior");
  }
  uint64_t count(const Surface &other, U &a, U &b, Words *crossed) const {
    uint64_t result = 0;
    if (!nodes[0].bounds.overlaps(other.nodes[0].bounds))
      return 0;
    for (U i = 0; i < order.size(); i++) {
      Triangle t = face(i);
      Box box;
      for (Point p : t.v)
        box.add(p);
      U first = UINT32_MAX;
      U n = other.crossings(0, t, box, this == &other ? i : UINT32_MAX, first);
      if (!result && n) {
        a = i;
        b = first;
      }
      if (n && crossed)
        crossed->push_back(i);
      result += n;
    }
    return result;
  }
};
} // namespace geometry
} // namespace GameEngine::NedoBaker::Upstream
