// Adapted from uraimo/NeDO.cpp v0.7.1 (Apache-2.0, commit 9c7ebd77db4813e1cab2c1bc62444a0c8fe61644).
// See Packages/nedo-baker/Licenses/Apache-2.0.txt and NOTICE.
// Adapted from NeDO Web Sim 0.7 topology, filter and checkpoint packing routines.
#include "core.hpp"
#include <set>

namespace GameEngine::NedoBaker::Upstream {

namespace {
using V = std::array<double, 3>;
using Edge = std::pair<U, U>;
using Rows = vector<Words>;
double dot(V a, V b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V cross(V a, V b) {
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
double length(V a) { return std::hypot(a[0], a[1], a[2]); }
V unit(V a) {
  double l = length(a);
  check(l > 1e-14, "Degenerate cloth triangle");
  for (auto &x : a)
    x /= l;
  return a;
}
void add(Words &w, std::initializer_list<U> items) { w.insert(w.end(), items); }
void csr(std::map<string, Words> &b, string name, Rows &rows) {
  auto &ptr = b[name + "RowPtr"];
  auto &col = b[name + "ColIdx"];
  for (auto &row : rows) {
    ptr.push_back(col.size());
    std::sort(row.begin(), row.end());
    col.insert(col.end(), row.begin(), std::unique(row.begin(), row.end()));
  }
  ptr.push_back(col.size());
  if (col.empty())
    col.push_back(0);
}
// A seam endpoint welds two vertex neighborhoods. A point along an edge
// contributes to the exclusion lists of both incident faces.
void filter(Scene &s) {
  auto &b = s.buffers;
  auto &e = b["surfEdges"];
  auto &f = b["surfFaces"];
  Words parents(s.verts);
  std::iota(parents.begin(), parents.end(), 0);
  auto root = [&](U i) {
    while (i != parents[i]) {
      parents[i] = parents[parents[i]];
      i = parents[i];
    }
    return i;
  };
  for (auto st : s.stitches)
    if (st.ratio == 0 || st.ratio == 1)
      parents[root(st.ratio == 0 ? st.left : st.right)] = root(st.vertex);
  std::map<Edge, Words> along;
  for (auto st : s.stitches)
    if (st.ratio > 0 && st.ratio < 1)
      along[std::minmax(root(st.left), root(st.right))].push_back(root(st.vertex));
  Rows vf(s.verts), ve(s.verts), edgeRoots(s.edges), vt(s.verts), ee(s.edges);
  auto visit = [&](U a, U b, auto callback) {
    auto i = root(a), j = root(b);
    callback(i);
    callback(j);
    auto it = along.find(std::minmax(i, j));
    if (it != along.end())
      for (auto x : it->second)
        callback(x);
  };
  for (U i = 0; i < s.faces; i++)
    for (U j = 0; j < 3; j++)
      visit(f[i * 4 + j], f[i * 4 + (j + 1) % 3], [&](U v) { vf[v].push_back(i); });
  for (U i = 0; i < s.edges; i++)
    visit(e[i * 2], e[i * 2 + 1], [&](U v) {
      ve[v].push_back(i);
      edgeRoots[i].push_back(v);
    });
  // NeDO's two-ring filter: include faces and edges incident to a direct
  // neighbor as well as those sharing a stitched vertex. See collision/topology.py.
  Rows near(s.verts);
  if (s.filterRings() == 1) {
    for (U i = 0; i < s.verts; ++i)
      near[i].push_back(i);
  } else {
    for (auto &row : edgeRoots)
      for (U v : row)
        near[v].insert(near[v].end(), row.begin(), row.end());
  }
  for (auto &row : near) {
    std::sort(row.begin(), row.end());
    row.erase(std::unique(row.begin(), row.end()), row.end());
  }
  for (U i = 0; i < s.verts; i++)
    for (U neighbor : near[root(i)])
      for (U t : vf[neighbor])
        if (f[t * 4] != i && f[t * 4 + 1] != i && f[t * 4 + 2] != i)
          vt[i].push_back(t);
  for (U i = 0; i < s.edges; i++)
    for (U v : edgeRoots[i])
      for (U neighbor : near[v])
        for (U j : ve[neighbor]) {
          U a = e[i * 2], c = e[i * 2 + 1], d = e[j * 2], g = e[j * 2 + 1];
          if (a != d && a != g && c != d && c != g)
            ee[i].push_back(j);
        }
  csr(b, "vtFilter", vt);
  csr(b, "eeFilter", ee);
}
} // namespace
void Track::sample(U frame, double fraction, Floats &dest) const {
  if (data.size() == size_t(count) * 3) {
    dest = data;
    return;
  }
  const float *p = data.data() + (frame - 1) * 3 * count;
  dest.resize(count * 3);
  for (U i = 0; i < 3 * count; i++)
    dest[i] = double(p[i]) + fraction * (double(p[3 * count + i]) - p[i]);
}
void Scene::topology() {
  auto &b = buffers;
  check(!cloth.empty() && cloth.size() <= 32, "Expected 1 to 32 simulated meshes");
  for (auto &layer : cloth) {
    layer.offset = verts;
    U n = layer.pose.count;
    check(n && n <= (layer.animated ? 131072u : 16384u) && layer.rest.size() == 3 * n &&
              layer.triangles.size() % 3 == 0 && !layer.triangles.empty(),
          "Invalid cloth dimensions");
    verts += ceilDiv(n, 64) * 64;
    if (!layer.lining)
      stride += n * 3;
  }
  check(verts <= 131072, "Too many cloth vertices");
  for (auto name : {"posMass", "candPin", "vertProps"})
    b[name].resize(4 * verts);
  Rows graph(verts), v2f(verts), v2h(verts);
  for (U i = 0; i < verts; i++)
    graph[i].push_back(i);
  for (U id = 0; id < cloth.size(); id++) {
    const auto &layer = cloth[id];
    auto &r = layer.rest;
    auto &m = layer.material;
    U offset = layer.offset, n = layer.pose.count, padded = ceilDiv(n, 64) * 64;
    check(m[0] > 0 &&
              std::all_of(m.begin(), m.end(), [](double x) { return std::isfinite(x) && x >= 0; }),
          "Invalid material");
    add(b["bodyRanges"],
        {offset, n, U(colliders.size() + 1 + id), layer.lining ? 65535u : layer.filter});
    if (layer.animated)
      add(b["bodyParams"], {0, bits(1), bits(layer.membrane), bits(layer.regularization)});
    else
      add(b["bodyParams"], {bits(m[5]), 0, 0, 0});
    auto diff = [&](U i, U j) {
      V v;
      for (U k = 0; k < 3; ++k)
        v[k] = double(r[3 * i + k]) - r[3 * j + k];
      return v;
    };
    std::map<Edge, Words> opposite;
    Floats mass(n);
    for (size_t t = 0; t < layer.triangles.size(); t += 3) {
      auto tri = layer.triangles.data() + t;
      for (int k = 0; k < 3; k++)
        check(tri[k] < n, "Triangle index out of bounds");
      V x = diff(tri[1], tri[0]), y = diff(tri[2], tri[0]), normal = cross(x, y);
      double area = .5 * length(normal);
      V u = unit(x), v = unit(cross(unit(normal), u));
      double a = dot(u, x), q = dot(u, y), c = dot(v, x), d = dot(v, y), inv = 1 / (a * d - q * c);
      add(b["clothDmInv"], {bits(d * inv), bits(-q * inv), bits(-c * inv), bits(a * inv)});
      double bulk = m[1] + m[2];
      add(b["clothMat"],
          {bits(area), bits(m[1]), bits(bulk), bits((bulk * (1e-10 - 1) - m[1]) / 2e-10)});
      for (int k = 0; k < 3; k++) {
        U i = tri[k];
        mass[i] += area / 3;
        opposite[std::minmax(i, tri[(k + 1) % 3])].push_back(tri[(k + 2) % 3]);
        v2f[i + offset].push_back(3 * faces + k);
        b["surfFaces"].push_back(i + offset);
      }
      b["surfFaces"].push_back(id);
      faces++;
    }
    for (const auto &[edge, o] : opposite) {
      auto [a, c] = edge;
      add(b["surfEdges"], {a + offset, c + offset});
      edges++;
      graph[a + offset].push_back(c + offset);
      graph[c + offset].push_back(a + offset);
      check(o.size() <= 2, "Non-manifold edge");
      if (o.size() == 1 || layer.animated)
        continue;
      U ids[] = {o[0], o[1], a, c};
      for (int k = 0; k < 4; k++) {
        b["hinges"].push_back(ids[k] + offset);
        v2h[ids[k] + offset].push_back(4 * hinges + k);
      }
      auto l = cross(diff(a, o[0]), diff(c, o[0])), h = cross(diff(c, o[1]), diff(a, o[1])),
           dir = diff(c, a);
      double angle = 0;
      if (layer.curved && std::min({length(l), length(h), length(dir)}) >= 1e-6) {
        l = unit(l);
        h = unit(h);
        angle = std::atan2(dot(unit(dir), cross(l, h)), dot(l, h));
      }
      add(b["hingeMat"], {bits(length(dir) * m[3]), bits(angle), 0, 0});
      hinges++;
    }
    for (U i = 0; i < padded; i++) {
      U j = (i + offset) * 4;
      if (i < n) {
        check(mass[i] > 0, "Unreferenced cloth vertex");
        for (U k = 0; k < 3; k++)
          b["posMass"][j + k] = b["candPin"][j + k] = bits(layer.pose.data[3 * i + k]);
        b["posMass"][j + 3] =
            layer.animated ? bits(-std::max(layer.stiffness.at(i), 1.e-20f)) : bits(mass[i] * m[0]);
        b["vertProps"][j] = bits(m[7]);
        b["vertProps"][j + 1] = bits(m[4]);
        b["vertProps"][j + 2] = bits(m[6]);
      } else
        b["posMass"][j + 3] = bits(1);
      b["candPin"][j + 3] =
          (i < n ? (layer.lining || !layer.selfContact ? 0x90000000u : 0xd0000000u) : 0x30008001u) |
          (id << 16) | (id << 1);
    }
    for (U p : layer.pins) {
      check(p < n, "Pin out of range");
      b["candPin"][4 * (offset + p) + 3] |= 1;
    }
  }
  check(faces <= 250000 && edges <= 400000, "Cloth exceeds capacity");
  for (auto st : stitches) {
    check(st.vertex < verts && st.left < verts && st.right < verts && st.ratio >= 0 &&
              st.ratio <= 1 && st.stiffness >= 0,
          "Invalid stitch");
    add(b["stitchesBuf"],
        {st.vertex, st.left, st.right, 1, bits(st.ratio), bits(st.stiffness), 0, 0});
  }
  // Keep the output and collision mesh order stable. Only the neural reduction
  // needs a vertex permutation when disconnected panels share a layer.
  auto &ranges = b["groupRanges"];
  if (scaleScope == "layer") {
    for (auto &l : cloth)
      add(ranges, {l.offset, 64 * ceilDiv(l.pose.count, 64), 0, 0});
  } else if (scaleScope == "global") {
    add(ranges, {0, verts, 0, 0});
    for (U v = 0; v < verts; v++)
      b["candPin"][4 * v + 3] &= ~0x7ffeu;
  } else {
    vector<bool> seen(verts);
    Words indices;
    for (auto &l : cloth)
      for (U v = l.offset; v < l.offset + l.pose.count; v++) {
        if (seen[v])
          continue;
        U start = indices.size(), id = ranges.size() / 4;
        check(id < 4096, "Too many connected components");
        indices.push_back(v);
        seen[v] = true;
        for (U k = start; k < indices.size(); k++) {
          U curr = indices[k];
          auto &flags = b["candPin"][4 * curr + 3];
          flags = (flags & ~0x7ffeu) | (id << 1);
          for (U neighbor : graph[curr])
            if (!seen[neighbor]) {
              seen[neighbor] = true;
              indices.push_back(neighbor);
            }
        }
        add(ranges, {start, U(indices.size() - start), 0, 0});
      }
    groups = ranges.size() / 4;
    ranges.insert(ranges.end(), indices.begin(), indices.end());
    ranges.resize(ceilDiv(ranges.size(), 4) * 4);
  }
  if (scaleScope != "component")
    groups = ranges.size() / 4;
  if (animated) {
    auto &prev = b["animPrevTarget"];
    prev = b["posMass"];
    for (U i = 0; i < verts; i++)
      prev[4 * i + 3] = 0;
  }
  for (U i = 0; i < attachments.size(); i++) {
    auto &a = attachments[i];
    auto &surface = cloth.at(a.surface);
    auto t = &surface.triangles.at(3 * a.face);
    add(b["surfaceAttachments"],
        {surface.offset + t[0], surface.offset + t[1], surface.offset + t[2], U(springs.size() + i),
         bits(a.bary[0]), bits(a.bary[1]), bits(a.bary[2]), bits(1), bits(a.localOffset[0]),
         bits(a.localOffset[1]), bits(a.localOffset[2]), 0});
  }
  b["clothFaces"] = b["surfFaces"];
  b["refPos"] = b["posMass"];
  csr(b, "graph", graph);
  csr(b, "v2f", v2f);
  csr(b, "v2h", v2h);
  filter(*this);
}
// The checkpoint stores row-major matrices. GPU kernels consume
// transposed blocks and padded xyz outputs, with a float scale head.
template <class T> static vector<T> packWeights(const unsigned char *model) {
  static_assert(std::endian::native == std::endian::little);
  check(std::memcmp(model, "NEDW", 4) == 0, "Invalid NEDW checkpoint");
  vector<T> in(113574), w(113672);
  std::memcpy(in.data(), model + 32, in.size() * sizeof(T));
  std::copy_n(in.begin(), 103680, w.begin());
  auto transpose = [&](U from, U to, U rows, U cols, U stride) {
    for (U i = 0; i < rows; i++)
      for (U j = 0; j < cols; j++)
        w[to + j * stride + i] = in[from + i * cols + j];
  };
  transpose(0, 0, 96, 9, 96);
  for (auto i : {960, 10464, 19968, 29184, 38400, 47616, 94368})
    transpose(i, i, 96, 96, 96);
  transpose(57216, 57216, 96, 384, 96);
  transpose(103680, 103680, 3, 96, 4);
  std::copy_n(in.begin() + 103968, 3, w.begin() + 104064);
  transpose(103971, 104068, 96, 96, 96);
  std::copy_n(in.begin() + 113187, 96, w.begin() + 113284);
  transpose(113283, 113380, 3, 96, 3);
  std::copy_n(in.begin() + 113571, 3, w.begin() + 113668);
  return w;
}

void Scene::weights(const unsigned char *model) {
  check(model[8] == (fp32 ? 0 : 1), "Incorrect NEDW precision");
  auto &full = buffers["nedo-weights-fp32"];
  if (fp32) {
    full = packWeights<U>(model);
  } else {
    auto w = packWeights<uint16_t>(model);
    auto &half = buffers["nedo-weights-f16"];
    half.resize(w.size() / 2);
    std::memcpy(half.data(), w.data(), w.size() * 2);
    full.reserve(w.size());
    for (auto h : w) {
      int exp = (h >> 10) & 31;
      int frac = h & 1023;
      float val = std::ldexp(float(frac + (exp ? 1024 : 0)), (exp ? exp : 1) - 25);
      full.push_back(bits(h & 32768 ? -val : val));
    }
  }
  float scale;
  std::memcpy(&scale, model + 24, 4);
  U value = bits(std::log(double(scale)));
  for (size_t i = 0; i < groups; i++)
    add(buffers["groupState"], {value, value, value, bits(1)});
}

bool closedSurface(const Words &triangles) {
  std::map<Edge, U> uses;
  for (size_t t = 0; t < triangles.size(); t += 3)
    for (int k = 0; k < 3; ++k)
      ++uses[std::minmax(triangles[t + k], triangles[t + (k + 1) % 3])];
  return std::all_of(uses.begin(), uses.end(), [](auto &kv) { return kv.second == 2; });
}
} // namespace GameEngine::NedoBaker::Upstream
