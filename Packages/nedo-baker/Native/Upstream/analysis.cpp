// Adapted from uraimo/NeDO.cpp v0.7.1 (Apache-2.0, commit 9c7ebd77db4813e1cab2c1bc62444a0c8fe61644).
// See Packages/nedo-baker/Licenses/Apache-2.0.txt and NOTICE.
#include "bake.hpp"
#include "geometry.hpp"

namespace GameEngine::NedoBaker::Upstream {

namespace {
using namespace geometry;
using Edge = std::pair<U, U>;
std::map<Edge, U> edges(const Words &tri) {
  std::map<Edge, U> uses;
  for (size_t t = 0; t < tri.size(); t += 3)
    for (int k = 0; k < 3; k++)
      ++uses[std::minmax(tri[t + k], tri[t + (k + 1) % 3])];
  return uses;
}

double gap(const Primitive &shape, U f, Point p) {
  auto a = point(shape.p0[f].data()), b = point(shape.p1[f].data());
  if (shape.type == 0)
    return p.dot(a) - b.x;
  if (shape.type == 1)
    return (p - a).length() - shape.radius;
  if (shape.type == 2)
    return segmentDelta(p, a, b).length() - shape.radius;
  const auto &q = shape.rotation[f];
  Point v = point(q.data()), d = p - a;
  // Inverse quaternion rotation into the collider's local space.
  Point r = d + v.cross(v.cross(d) - d * q[3]) * 2;
  if (shape.type == 3) {
    Point h{std::abs(r.x) - b.x, std::abs(r.y) - b.y, std::abs(r.z) - b.z};
    Point outside{std::max(0., h.x), std::max(0., h.y), std::max(0., h.z)};
    return outside.length() + std::min(0., std::max({h.x, h.y, h.z}));
  }
  double radial = std::hypot(r.x, r.z) - shape.radius, axial = std::abs(r.y) - b.x;
  return std::hypot(std::max(0., radial), std::max(0., axial)) +
         std::min(0., std::max(radial, axial));
}

struct Metric {
  vector<double> samples;
  double maximum = 0;
  U frame = 0, index = 0;
  void add(double d, U f, U i) {
    if (samples.empty() || d > maximum) {
      maximum = d;
      frame = f;
      index = i;
    }
    samples.push_back(d);
  }
  Json report() {
    if (samples.empty())
      return nullptr;
    auto it = samples.begin() + std::ptrdiff_t(.99 * (samples.size() - 1));
    std::nth_element(samples.begin(), it, samples.end());
    return {{"p99", *it}, {"max", maximum}, {"frame", frame}, {"vertex", index}};
  }
};
struct Contact {
  double minimum = INFINITY;
  uint64_t inside = 0;
  U frame = 0, vertex = 0, obstacle = 0;
  bool primitive = false;
  void add(double mm, U f, U v, U i, bool analytic) {
    if (mm < 0)
      ++inside;
    if (mm < minimum) {
      minimum = mm;
      frame = f;
      vertex = v;
      obstacle = i;
      primitive = analytic;
    }
  }
  double depth() const { return std::max(0., -minimum); }
  Json report() const {
    if (!std::isfinite(minimum))
      return nullptr;
    return {
        {"minGapMM", minimum},     {"maxPenetrationMM", depth()},
        {"insideSamples", inside}, {"frame", frame},
        {"vertex", vertex},        {primitive ? "analyticCollider" : "triangleCollider", obstacle}};
  }
};

struct Layer {
  const Cloth &cloth;
  U start;
  Surface surface;
  vector<std::pair<Edge, double>> lengths;
  Metric strain, acceleration, jitter;
  Contact contact;
  double surfaceDepth = 0;
  Json surfacePeak = nullptr;

  // An obstacle can cut through a triangle with all three corners clear.
  template <class Gap>
  double sample(U frame, U id, bool analytic, const Words &candidates, Gap distance) {
    constexpr int n = 30;
    double deepest = 0;
    for (U face : candidates) {
      auto t = surface.face(face);
      for (int i = 0; i <= n; ++i)
        for (int j = 0; j <= n - i; ++j) {
          double u = double(i) / n, v = double(j) / n;
          Point p = t.v[0] + (t.v[1] - t.v[0]) * u + (t.v[2] - t.v[0]) * v;
          double depth = -1000 * distance(p);
          deepest = std::max(deepest, depth);
          if (depth > surfaceDepth) {
            surfaceDepth = depth;
            surfacePeak = {{"frame", frame},
                           {"face", face},
                           {analytic ? "analyticCollider" : "triangleCollider", id},
                           {"barycentric", {double(n - i - j) / n, u, v}},
                           {"depthMM", depth}};
          }
        }
    }
    return deepest;
  }

  Layer(const Cloth &c, U offset) : cloth(c), start(offset), surface(c.triangles) {
    for (auto &[edge, uses] : edges(c.triangles)) {
      auto [a, b] = edge;
      double length = (point(c.rest.data() + 3 * a) - point(c.rest.data() + 3 * b)).length();
      check(length > 0, "Zero length rest edge");
      lengths.emplace_back(edge, length);
    }
  }
  Json inspect(const Bake &b, U f, const Scene &s, const vector<Surface> &obstacles,
               const Words &closed) {
    auto xyz = b.pose(f, start);
    surface.update(xyz);
    auto pos = [&](U i) { return point(xyz + 3 * i); };
    double stretch = 0, noise = 0, accel = 0;
    for (U i = 0; i < lengths.size(); ++i) {
      auto [edge, rest] = lengths[i];
      double d = 100 * std::abs((pos(edge.first) - pos(edge.second)).length() / rest - 1);
      if (f)
        strain.add(d, f, i);
      stretch = std::max(stretch, d);
    }
    Contact current;
    for (U i = 0; i < cloth.pose.count; ++i) {
      Point p = pos(i);
      if (f > 0 && f + 1 < b.frames) {
        auto at = [&](U frame) { return point(b.pose(frame, start + i)); };
        Point before = at(f - 1), after = at(f + 1);
        double a = ((before - p) + (after - p)).length() * b.fps * b.fps;
        acceleration.add(a, f, i);
        accel = std::max(accel, a);
        // Fourth difference normalized to the amplitude of alternating +/- motion.
        if (f >= 2 && f + 2 < b.frames) {
          Point high = (at(f - 2) - p) + (at(f + 2) - p) - ((before - p) + (after - p)) * 4;
          double j = high.length() * (1000. / 16);
          jitter.add(j, f, i);
          noise = std::max(noise, j);
        }
      }
      auto record = [&](double d, U id, bool analytic) {
        current.add(1000 * d, f, i, id, analytic);
        contact.add(1000 * d, f, i, id, analytic);
      };
      for (U k = 0; k < obstacles.size(); ++k)
        record(obstacles[k].gap(p, closed[k]), k, false);
      for (U k = 0; k < s.primitives.size(); ++k)
        record(gap(s.primitives[k], f, p), k, true);
    }
    Json row = {{"vertexContact", current.report()}};
    double surfaceMM = 0;
    for (U k = 0; k < s.primitives.size(); ++k) {
      const auto &shape = s.primitives[k];
      if (!shape.type)
        continue; // A plane's minimum gap is always at a corner.
      Words candidates;
      auto distance = [&](Point p) { return gap(shape, f, p); };
      for (U face = 0; face < cloth.triangles.size() / 3; ++face) {
        auto tri = surface.face(face);
        auto center = (tri.v[0] + tri.v[1] + tri.v[2]) * (1. / 3);
        // Signed distance can decrease by at most the distance travelled.
        double d = distance(center);
        for (auto v : tri.v)
          if (d <= 0 || (v - center).norm2() >= d * d) {
            candidates.push_back(face);
            break;
          }
      }
      surfaceMM = std::max(surfaceMM, sample(f, k, true, candidates, distance));
    }
    if (surfaceMM > 0)
      row["surfaceDepthMM"] = surfaceMM;
    if (f)
      row["maxStrainPct"] = stretch;
    if (f > 0 && f + 1 < b.frames)
      row["maxAccelerationMS2"] = accel;
    if (f >= 2 && f + 2 < b.frames)
      row["maxJitterMM"] = noise;
    return row;
  }

  Json report() {
    auto stretch = strain.report();
    stretch.erase("vertex");
    stretch["edge"] = lengths[strain.index].first;
    return {{"strainPct", stretch},
            {"accelerationMS2", acceleration.report()},
            {"jitterMM", jitter.report()},
            {"vertexContact", contact.report()},
            {"surfacePeak", surfacePeak},
            {"maxPenetrationMM", std::max(surfaceDepth, contact.depth())}};
  }
};
} // namespace

int analyze(const Scene &s, const Bake &b, const vector<string> &args) {
  ReportOptions options(args);
  vector<Layer> layers;
  U start = 0;
  for (auto &c : s.cloth)
    if (!c.lining) {
      layers.emplace_back(c, start);
      start += c.pose.count;
    }
  vector<Surface> obstacles;
  Words closed;
  Json info = Json::array();
  for (auto &c : s.colliders) {
    bool solid = closedSurface(c.mesh.triangles);
    info.push_back({{"index", obstacles.size()}, {"closed", solid}});
    closed.push_back(solid);
    obstacles.emplace_back(c.mesh.triangles);
  }
  if (options.limits.contains("--max-jitter-mm"))
    check(s.frames >= 5, "Jitter needs five frames");
  if (options.limits.contains("--max-penetration-mm"))
    check((!closed.empty() || !s.primitives.empty()) &&
              std::find(closed.begin(), closed.end(), 0) == closed.end(),
          "Penetration limit requires closed or analytic obstacles");
  Json report = {{"frames", s.frames},
                 {"fps", s.fps},
                 {"triangleColliders", info},
                 {"analyticColliders", s.primitives.size()}};
  uint64_t self = 0, between = 0, body = 0;
  U affected = 0;
  Json first = nullptr;
  for (U f = 0; f < s.frames; ++f) {
    for (U i = 0; i < obstacles.size(); ++i) {
      const auto &track = s.colliders[i].pose;
      size_t stride = 3 * track.count;
      obstacles[i].update(track.data.data() + (track.data.size() == stride ? 0 : f * stride));
    }
    Json row = {{"frame", f}};
    uint64_t count = 0;
    for (U i = 0; i < layers.size(); ++i) {
      auto &l = layers[i];
      row["layers"][l.cloth.name] = l.inspect(b, f, s, obstacles, closed);
      auto checkPair = [&](const Surface &other, uint64_t &total, U id, bool obstacle) {
        U a = 0, b = 0;
        Words crossed;
        auto n = l.surface.count(other, a, b, obstacle && closed[id] ? &crossed : nullptr);
        if (!crossed.empty()) {
          auto &value = row["layers"][l.cloth.name]["surfaceDepthMM"];
          double depth =
              l.sample(f, id, false, crossed, [&](Point p) { return other.gap(p, true); });
          if (value.is_null() || depth > value.get<double>())
            value = depth;
        }
        if (n && first.is_null()) {
          first = {{"frame", f}, {"layer", l.cloth.name}, {"face", a}, {"otherFace", b}};
          if (obstacle)
            first["triangleCollider"] = id;
          else
            first["otherLayer"] = layers[id].cloth.name;
        }
        total += n;
        count += n;
      };
      checkPair(l.surface, self, i, false);
      for (U j = 0; j < i; ++j)
        checkPair(layers[j].surface, between, j, false);
      for (U j = 0; j < obstacles.size(); ++j)
        checkPair(obstacles[j], body, j, true);
    }
    affected += count > 0;
    if (options.perFrame) {
      row["crossings"] = count;
      report["perFrame"].push_back(std::move(row));
    }
  }
  double stretch = 0, noise = 0, depth = 0;
  for (auto &l : layers) {
    report["layers"][l.cloth.name] = l.report();
    stretch = std::max(stretch, l.strain.maximum);
    noise = std::max(noise, l.jitter.maximum);
    depth = std::max({depth, l.contact.depth(), l.surfaceDepth});
  }
  report["crossings"] = {{"total", self + between + body}, {"self", self},
                         {"betweenLayers", between},       {"obstacles", body},
                         {"framesAffected", affected},     {"first", first}};

  return options.write(report, {{"--max-strain-pct", stretch},
                                {"--max-jitter-mm", noise},
                                {"--max-penetration-mm", depth},
                                {"--max-crossings", double(self + between + body)}});
}
} // namespace GameEngine::NedoBaker::Upstream
