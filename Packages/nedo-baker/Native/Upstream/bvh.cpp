// Adapted from uraimo/NeDO.cpp v0.7.1 (Apache-2.0, commit 9c7ebd77db4813e1cab2c1bc62444a0c8fe61644).
// See Packages/nedo-baker/Licenses/Apache-2.0.txt and NOTICE.
// NeDO Web Sim 0.7.0 (Apache-2.0), src/core/gpu/bvhBuilder.ts.
// C++ adaptation for NeDO.cpp. See LICENSE and NOTICE.
#include "core.hpp"
#include <algorithm>
#include <array>
#include <numeric>
#include <numbers>

namespace GameEngine::NedoBaker::Upstream {

namespace {
using Vector = std::array<double, 3>;
using Point = std::array<float, 3>;
Vector difference(const float *a, const float *b) {
  return {double(a[0]) - b[0], double(a[1]) - b[1], double(a[2]) - b[2]};
}
Vector cross(Vector a, Vector b) {
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
double length(Vector v) { return std::hypot(v[0], v[1], v[2]); }
double angle(Vector a, Vector b) {
  double dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
  return std::acos(std::clamp(dot / (length(a) * length(b)), -1., 1.));
}
struct Bounds {
  Point lo{INFINITY, INFINITY, INFINITY}, hi{-INFINITY, -INFINITY, -INFINITY};
  void add(const Point &p) {
    for (int k = 0; k < 3; ++k) {
      lo[k] = std::min(lo[k], p[k]);
      hi[k] = std::max(hi[k], p[k]);
    }
  }
};
struct Face {
  Bounds box;
  Point center;
};
struct Node {
  Point lo;
  uint32_t left;
  Point hi;
  uint32_t right;
};
static_assert(sizeof(Node) == 32);
struct Builder {
  std::vector<Face> faces;
  std::vector<uint32_t> order;
  Node *nodes;
  uint32_t used = 0;
  uint32_t build(uint32_t begin, uint32_t end) {
    uint32_t index = used++;
    auto &node = nodes[index];
    Bounds box, centers;
    for (uint32_t i = begin; i < end; ++i) {
      const auto &face = faces[order[i]];
      box.add(face.box.lo);
      box.add(face.box.hi);
      centers.add(face.center);
    }
    node.lo = box.lo;
    node.hi = box.hi;
    if (end - begin <= 4) {
      node.left = begin;
      node.right = 0x80000000u | (end - begin);
      return index;
    }
    auto d = difference(centers.hi.data(), centers.lo.data());
    int axis = d[1] > d[0] && d[1] >= d[2] ? 1 : (d[2] > d[0] && d[2] > d[1] ? 2 : 0);
    double pivot = (double(centers.lo[axis]) + centers.hi[axis]) * .5;
    uint32_t mid = begin, tail = end;
    while (mid < tail) {
      if (faces[order[mid]].center[axis] < pivot)
        ++mid;
      else
        std::swap(order[mid], order[--tail]);
    }
    if (mid == begin || mid == end)
      mid = begin + (end - begin) / 2;
    node.left = build(begin, mid);
    node.right = build(mid, end);
    return index;
  }
};
} // namespace
bool Mesh::update(bool refit) {
  const auto &xyz = positions;
  const auto &tri = triangles;
  if (!previous.empty() && previous == positions)
    return false;
  previous = positions;
  size_t n = xyz.size() / 3, m = tri.size() / 3;
  // A track has fixed topology. In cached mode maintain the original leaf
  // permutation and update every bound bottom-up as the character moves.
  refit = refit && !nodes.empty();
  vector<Node> treeNodes(refit ? nodes.size() / 8 : 2 * m);
  if (!refit)
    ordered.assign(4 * m, 0);
  vertices.assign(8 * n, 0);
  auto &packed = vertices;
  auto &sorted = ordered;
  check(m && n && m * 3 == tri.size() && n * 3 == xyz.size(), "Invalid mesh dimensions");
  for (float v : xyz)
    check(std::isfinite(v), "Nonfinite collider");
  Builder tree;
  tree.nodes = treeNodes.data();
  if (!refit) {
    tree.faces.resize(m);
    tree.order.resize(m);
    std::iota(tree.order.begin(), tree.order.end(), 0);
  }
  for (size_t i = 0; i < m; ++i) {
    auto ids = std::span(tri).subspan(i * 3, 3);
    for (auto id : ids)
      check(id < n, "Collider index outside mesh");
    auto a = xyz.data() + 3 * ids[0], b = xyz.data() + 3 * ids[1], d = xyz.data() + 3 * ids[2];
    if (!refit) {
      auto &face = tree.faces[i];
      for (int k = 0; k < 3; ++k) {
        face.box.lo[k] = std::min({a[k], b[k], d[k]});
        face.box.hi[k] = std::max({a[k], b[k], d[k]});
        face.center[k] = (double(a[k]) + b[k] + d[k]) / 3;
      }
    }
    auto ab = difference(b, a), ac = difference(d, a);
    auto normal = cross(ab, ac);
    double len = length(normal);
    if (len <= 1e-12)
      continue;
    double alpha = angle(ab, ac), beta = angle(difference(a, b), difference(d, b));
    Vector angles{alpha, beta, std::max(0., std::numbers::pi - alpha - beta)};
    for (int j = 0; j < 3; ++j)
      for (int k = 0; k < 3; ++k)
        packed[8 * ids[j] + 4 + k] += normal[k] / len * angles[j];
  }
  for (size_t i = 0; i < n; ++i) {
    auto p = packed.data() + 8 * i;
    std::copy_n(xyz.data() + 3 * i, 3, p);
    double len = length({p[4], p[5], p[6]});
    if (len > 1e-12)
      for (int k = 4; k < 7; ++k)
        p[k] /= len;
    else {
      p[4] = p[6] = 0;
      p[5] = 1;
    }
  }
  if (refit) {
    std::memcpy(treeNodes.data(), nodes.data(), nodes.size() * 4);
    for (auto it = treeNodes.rbegin(); it != treeNodes.rend(); ++it) {
      Bounds box;
      if (it->right & 0x80000000u) {
        for (U j = 0; j < (it->right & 0x7fffffffu); j++)
          for (U k = 0; k < 3; k++) {
            auto v = 3 * ordered[(it->left + j) * 4 + k];
            box.add({xyz[v], xyz[v + 1], xyz[v + 2]});
          }
      } else {
        for (U child : {it->left, it->right}) {
          box.add(treeNodes[child].lo);
          box.add(treeNodes[child].hi);
        }
      }
      it->lo = box.lo;
      it->hi = box.hi;
    }
    std::memcpy(nodes.data(), treeNodes.data(), nodes.size() * 4);
    return true;
  }
  tree.build(0, m);
  for (size_t i = 0; i < m; ++i)
    std::copy_n(tri.data() + tree.order[i] * 3, 3, sorted.data() + i * 4);
  nodes.resize(tree.used * 8);
  std::memcpy(nodes.data(), treeNodes.data(), nodes.size() * 4);
  return true;
}
} // namespace GameEngine::NedoBaker::Upstream
