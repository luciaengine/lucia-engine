// Adapted from uraimo/NeDO.cpp v0.7.1 (Apache-2.0, commit 9c7ebd77db4813e1cab2c1bc62444a0c8fe61644).
// See Packages/nedo-baker/Licenses/Apache-2.0.txt and NOTICE.
#include "input.hpp"
#include <fstream>
#include <set>

namespace GameEngine::NedoBaker::Upstream {

namespace {
U integer(const Json &v, size_t limit) {
  check(v.is_number_integer() && v >= 0 && v < limit, "Integer outside allowed range");
  return v.get<U>();
}
float scalar(const Json &v, float minimum = 0) {
  check(v.is_number(), "Expected a number");
  float x = v.get<float>();
  check(std::isfinite(x) && x >= minimum, "Invalid numeric value");
  return x;
}
template <size_t N> std::array<float, N> point(const Json &v) {
  check(v.is_array() && v.size() == N, "Wrong vector dimension");
  std::array<float, N> result;
  for (size_t k = 0; k < N; k++)
    result[k] = scalar(v[k], -1.e12f);
  return result;
}
template <size_t N> vector<std::array<float, N>> track(const Json &v, U frames) {
  check(v.is_array() && !v.empty(), "Expected vector or per-frame track");
  if (!v.front().is_array())
    return vector<std::array<float, N>>(frames, point<N>(v));
  check(v.size() == frames, "Expected one vector per frame");
  vector<std::array<float, N>> result;
  for (auto &row : v)
    result.push_back(point<N>(row));
  return result;
}
template <size_t N> void normalize(std::array<float, N> &q) {
  double len = std::sqrt(std::inner_product(q.begin(), q.end(), q.begin(), 0.0));
  check(len > 1e-8 && std::isfinite(len), "Zero normal or quaternion");
  for (auto &x : q)
    x /= len;
}
Primitive primitive(const Json &o, U frames) {
  const vector<string> kinds = {"plane", "sphere", "capsule", "box", "cylinder"};
  auto it = std::find(kinds.begin(), kinds.end(), o.at("type").get<string>());
  check(it != kinds.end(), "Unknown analytic collider");
  Primitive p;
  p.filter = collisionFilter(o);
  p.type = it - kinds.begin();
  p.friction = scalar(o.value("friction", .3f));
  p.p1.resize(frames);
  p.rotation.resize(frames, {0, 0, 0, 1});
  if (p.type == 0) {
    auto normal = point<3>(o.at("normal"));
    normalize(normal);
    p.p0.assign(frames, normal);
    auto offset = o.value("offset", Json(0));
    if (offset.is_array())
      check(offset.size() == frames, "Invalid plane offset track");
    for (U i = 0; i < frames; i++)
      p.p1[i][0] = scalar(offset.is_array() ? offset[i] : offset, -1.e12f);
  } else {
    p.p0 = track<3>(o.at(p.type == 2 ? "a" : "center"), frames);
    if (p.type != 3)
      p.radius = scalar(o.at("radius"), 1.e-8f);
    if (p.type == 2) {
      p.p1 = track<3>(o.at("b"), frames);
      for (U i = 0; i < frames; i++)
        check(p.p0[i] != p.p1[i], "Collapsed capsule");
    }
    if (p.type == 3) {
      auto half = point<3>(o.at("halfExtents"));
      for (float x : half)
        check(x > 0, "Invalid box extents");
      p.p1.assign(frames, half);
    }
    if (p.type == 4)
      p.p1.assign(frames, {scalar(o.at("halfHeight"), 1.e-8f), 0, 0});
  }
  if (o.contains("rotation")) {
    check(p.type == 3 || p.type == 4, "Rotation requires a box or cylinder");
    p.rotation = track<4>(o.at("rotation"), frames);
    for (auto &q : p.rotation)
      normalize(q);
  }
  return p;
}
void vertices(const Json &v, U n, Floats &dest) {
  check(v.is_array() && v.size() == n, "Invalid vertex count");
  for (auto &p : v) {
    auto a = point<3>(p);
    dest.insert(dest.end(), a.begin(), a.end());
  }
}
void mesh(Scene &s, const Json &o, Json &meta, size_t &total) {
  string name = o.at("name"), type = o.at("type");
  bool rigid = type == "trimesh", animated = type == "animated";
  check(rigid || type == "cloth" || animated, "Unknown mesh type");
  auto &pos = o.at("positions");
  check(pos.size() >= 3 && pos.size() <= (rigid      ? 1000000u
                                          : animated ? 131072u
                                                     : 16384u),
        "Invalid mesh size");
  U n = pos.size();
  Track t;
  t.count = n;
  bool moving = o.contains("targets");
  total += size_t(n) * 12 * (moving ? s.frames : 1);
  check(total <= 1024ull * 1024 * 1024, "Scene tracks too large");
  vertices(pos, n, t.data);
  if (moving) {
    auto &targets = o.at("targets");
    check(targets.is_array() && targets.size() == s.frames - 1,
          "Expected targets for frames 1 through frames-1");
    for (auto &frame : targets)
      vertices(frame, n, t.data);
  }
  Words tri;
  auto &faces = o.at("triangles");
  check(faces.is_array() && !faces.empty() && faces.size() <= (rigid ? 1000000u : 250000u),
        "Invalid face count");
  for (auto &face : faces) {
    check(face.is_array() && face.size() == 3, "Expected a triangle");
    for (auto &v : face)
      tri.push_back(integer(v, n));
  }
  if (rigid) {
    check(s.colliders.size() < 16, "Too many triangle colliders");
    auto &c = s.colliders.emplace_back();
    readCollider(c, name, o, s.bodyRadius);
    c.pose = std::move(t);
    c.mesh.triangles = std::move(tri);
    return;
  }
  U id = s.cloth.size();
  check(id < 32, "Too many simulated meshes");
  Cloth &l = s.cloth.emplace_back();
  l.filter = collisionFilter(o);
  l.name = name;
  l.pose = std::move(t);
  l.triangles = std::move(tri);
  if (id)
    l.offset = s.cloth[id - 1].offset + 64 * ceilDiv(s.cloth[id - 1].pose.count, 64);
  if (o.contains("rest"))
    vertices(o.at("rest"), n, l.rest);
  else
    l.rest.assign(l.pose.data.begin(), l.pose.data.begin() + 3 * n);
  l.curved = o.value("preserveRestCurvature", false);
  l.selfContact = o.value("selfContact", !animated);
  if (o.contains("pins")) {
    check(o["pins"].is_array(), "Invalid pins");
    for (auto &p : o["pins"])
      l.pins.push_back(integer(p, n));
  }
  if (animated) {
    l.animated = s.animated = true;
    l.material = {1, 0, 0, 0, scalar(o.value("friction", .5f)), 0, .3, 0};
    string reg = o.value("regularization", "membrane");
    check(reg == "membrane" || reg == "laplacian" || reg == "none", "Unknown body regularization");
    l.regularization = reg == "membrane" ? 1 : reg == "laplacian" ? 2 : 0;
    l.membrane = scalar(o.value("membraneStiffness", 800.f));
    l.stiffness.assign(n, scalar(o.value("targetStiffness", 100.f)));
    if (o.contains("vertexStiffnessScale")) {
      auto &sc = o.at("vertexStiffnessScale");
      check(sc.is_array() && sc.size() == n, "Expected a stiffness scale per vertex");
      for (U i = 0; i < n; i++) {
        l.stiffness[i] *= scalar(sc[i]);
        check(std::isfinite(l.stiffness[i]), "Invalid target stiffness");
      }
    }
  } else {
    if (o.contains("velocities"))
      vertices(o.at("velocities"), n, l.velocities);
    const auto m = o.value("material", Json::object());
    l.material = {m.value("density", .2),
                  m.value("triKe", 10.),
                  m.value("triKa", 20.),
                  m.value("edgeKe", .001),
                  m.value("friction", .6),
                  m.value("strainDamping", 0.),
                  m.value("clothFriction", m.value("friction", .6)),
                  m.value("dampingRate", 0.)};
  }
  meta["material"][name] = l.material;
  if (o.contains("stays"))
    for (auto &a : o.at("stays")) {
      check(a.is_array() && a.size() == 4, "Invalid stay");
      s.springs.push_back({id, integer(a[0], n), scalar(a[1]), scalar(a[2]), scalar(a[3])});
    }
  if (o.contains("stitches"))
    for (auto &a : o.at("stitches")) {
      check(a.is_array() && a.size() == 5, "Invalid stitch");
      s.stitches.push_back({l.offset + integer(a[0], n), l.offset + integer(a[1], n),
                            l.offset + integer(a[2], n), scalar(a[3]), scalar(a[4])});
    }
}
} // namespace

U collisionFilter(const Json &o) {
  U group = integer(o.value("collisionGroup", Json(65535)), 65536);
  U mask = integer(o.value("collisionMask", Json(65535)), 65536);
  return group | (mask << 16);
}

void Scene::sampleForces(U frame, U sub, Floats &out) const {
  out.assign(4 * verts, 0.f);
  const float t = float(sub + 1) / steps;
  for (const auto &load : forces) {
    auto &mesh = cloth[load.layer];
    Vec3 force = load.samples.front();
    if (load.samples.size() > 1)
      for (U k = 0; k < 3; ++k)
        force[k] = std::lerp(load.samples[frame - 1][k], load.samples[frame][k], t);
    auto apply = [&](U v) {
      for (U k = 0; k < 3; ++k) {
        float &value = out[4 * (mesh.offset + v) + k];
        value += force[k];
        check(std::isfinite(value), "External force overflow");
      }
    };
    if (load.vertices.empty()) {
      for (U i = 0; i < mesh.pose.count; ++i)
        apply(i);
    } else {
      for (U i : load.vertices)
        apply(i);
    }
  }
}

// Match the seven vec4 records consumed by the swept DAT and energy kernels.
// Compute both ends from the same frame interval to avoid accumulating drift.
double Primitive::pack(U frame, U sub, U steps, Words &out) const {
  auto sample = [&](const auto &values, U step) {
    auto a = values[frame - 1], b = values[frame];
    if constexpr (std::tuple_size_v<decltype(a)> == 4) {
      if (std::inner_product(a.begin(), a.end(), b.begin(), 0.f) < 0)
        for (auto &x : b)
          x = -x;
    }
    for (size_t k = 0; k < a.size(); k++)
      a[k] = std::lerp(a[k], b[k], float(step) / steps);
    if constexpr (std::tuple_size_v<decltype(a)> == 4)
      normalize(a);
    return a;
  };
  out.insert(out.end(), {bits(type), bits(1), bits(friction), bits(radius)});
  auto a = sample(p0, sub + 1), b = sample(p1, sub + 1), prevA = sample(p0, sub),
       prevB = sample(p1, sub);
  auto q = sample(rotation, sub + 1), prevQ = sample(rotation, sub);
  auto append = [&](const Vec3 &x, const Vec3 &y) {
    out.insert(out.end(),
               {bits(x[0]), bits(x[1]), bits(x[2]), filter, bits(y[0]), bits(y[1]), bits(y[2]), 0});
  };
  append(a, b);
  append(prevA, prevB);
  for (auto &quat : {q, prevQ})
    for (float x : quat)
      out.push_back(bits(x));
  auto distance = [](Vec3 x, Vec3 y) {
    return std::hypot(double(x[0]) - y[0], double(x[1]) - y[1], double(x[2]) - y[2]);
  };
  double arc = 0;
  if (q != prevQ) {
    double dot = std::inner_product(q.begin(), q.end(), prevQ.begin(), 0.);
    arc =
        2 * std::acos(std::min(1., std::abs(dot))) * (radius + std::max({.15f, b[0], b[1], b[2]}));
  }
  return std::max({distance(a, prevA), distance(b, prevB), arc});
}

void readCollider(Collider &c, const string &name, const Json &o, float radius) {
  c.name = name;
  c.filter = collisionFilter(o);
  if (o.contains("friction"))
    c.friction = scalar(o.at("friction"));
  if (o.contains("queryDistance"))
    c.queryDistance = scalar(o.at("queryDistance"));
  check(c.queryDistance >= radius, "queryDistance must be at least bodyRadius");
}

void readOptions(Scene &s, const Json &j) {
  s.fps = scalar(j.value("fps", Json(s.fps)), 1);
  check(s.fps <= 1000, "Invalid fps");
  if (j.contains("queryRadius")) {
    const auto &v = j.at("queryRadius");
    check(v.is_number() && std::isfinite(v.get<float>()) &&
              v.get<float>() > std::max(s.clothRadius, s.bodyRadius),
          "queryRadius must exceed both contact radii");
    s.queryOverride = v.get<double>();
  }
  if (j.contains("filterRings")) {
    auto &v = j.at("filterRings");
    check(v.is_number_integer() && (v == 1 || v == 2), "filterRings must be 1 or 2");
    s.ringsOverride = v.get<U>();
  }
  if (j.contains("bodyContactStiffness"))
    s.bodyStiffnessOverride = scalar(j.at("bodyContactStiffness"));
  if (j.contains("clothContactStiffness"))
    s.clothStiffness = scalar(j.at("clothContactStiffness"));
  if (j.contains("edgeEps"))
    s.edgeEps = scalar(j.at("edgeEps"));
  if (j.contains("frictionEps")) {
    auto &v = j.at("frictionEps");
    check(v.is_number() && std::isfinite(v.get<float>()) && v.get<float>() > 0,
          "frictionEps must be positive");
    s.frictionEps = v.get<double>();
  }
  if (j.contains("datGamma")) {
    auto &v = j.at("datGamma");
    check(v.is_number() && v.get<float>() > 0 && v.get<float>() < 1,
          "datGamma must be between 0 and 1, exclusive");
    s.datGamma = v.get<double>();
  }
  s.reuseContacts = j.value("reuseContacts", s.reuseContacts);
  // One indirect dispatch uses 64 threads per group and at most 65535 groups.
  auto capacity = [&](const char *key, U fallback) {
    auto v = j.value(key, Json(fallback));
    if (!v.is_number_integer() || v < 1 || v > 65535 * 64)
      throw std::runtime_error(string(key) + " must be an integer from 1 to 4194240");
    return v.get<U>();
  };
  s.vtBufferSize = capacity("vtBufferSize", s.vtBufferSize);
  s.eeBufferSize = capacity("eeBufferSize", s.eeBufferSize);
  s.scaleScope = j.value("scaleScope", s.scaleScope);
  check(s.scaleScope == "component" || s.scaleScope == "layer" || s.scaleScope == "global",
        "Unknown scaleScope");
  s.initialization = j.value("initialization", "adaptive");
  check(s.initialization == "adaptive" || s.initialization == "inertial" ||
            s.initialization == "gravity",
        "Unknown initialization");
  string backend = j.value("collisionBackend", "direct");
  check(backend == "direct" || backend == "cached", "Unknown collisionBackend");
  s.cachedBounds = backend == "cached";
  if (j.contains("seat")) {
    check(j["seat"].is_array() && j["seat"].size() == s.frames && j["seat"][0].is_array(),
          "Expected a seat center for every frame");
    s.primitives.push_back(primitive({{"type", "cylinder"},
                                      {"center", j["seat"]},
                                      {"radius", .152},
                                      {"halfHeight", .030},
                                      {"friction", .29}},
                                     s.frames));
  }
  if (j.contains("colliders")) {
    const auto &cs = j.at("colliders");
    check(cs.is_array() && cs.size() + s.primitives.size() <= 128, "Invalid analytic colliders");
    for (auto &o : cs)
      s.primitives.push_back(primitive(o, s.frames));
  }
  auto id = [&](const string &name) {
    for (U i = 0; i < s.cloth.size(); i++)
      if (s.cloth[i].name == name && !s.cloth[i].lining)
        return i;
    throw std::runtime_error("Unknown simulated mesh: " + name);
  };
  if (j.contains("externalForces")) {
    const auto &loads = j.at("externalForces");
    check(loads.is_array() && loads.size() <= 4096, "Invalid externalForces");
    size_t count = 0;
    for (const auto &o : loads) {
      auto &load = s.forces.emplace_back();
      load.layer = id(o.at("mesh"));
      U n = s.cloth[load.layer].pose.count;
      if (o.contains("vertices")) {
        const auto &indices = o.at("vertices");
        check(indices.is_array() && !indices.empty() && indices.size() <= n,
              "Invalid force vertices");
        std::set<U> seen;
        for (const auto &index : indices) {
          U vertex = integer(index, n);
          check(seen.insert(vertex).second, "Duplicate force vertex");
          load.vertices.push_back(vertex);
        }
      }
      count += load.vertices.empty() ? n : load.vertices.size();
      check(count <= 1048576, "Too many external force targets");
      const auto &v = o.at("force");
      load.samples = track<3>(v, v.is_array() && !v.empty() && v.front().is_array() ? s.frames : 1);
    }
  }
  if (!j.contains("attachments"))
    return;
  auto &list = j.at("attachments");
  check(list.is_array() && list.size() <= 131072, "Invalid attachments");
  for (auto &o : list) {
    U l = id(o.at("mesh")), host = id(o.at("surface"));
    check(l != host, "Use distinct meshes for surface attachment");
    auto &a = s.attachments.emplace_back();
    a.layer = l;
    a.surface = host;
    a.vertex = integer(o.at("vertex"), s.cloth[l].pose.count);
    a.face = integer(o.at("face"), s.cloth[host].triangles.size() / 3);
    a.bary = point<3>(o.at("barycentric"));
    check(*std::min_element(a.bary.begin(), a.bary.end()) >= 0 &&
              std::abs(std::accumulate(a.bary.begin(), a.bary.end(), 0.) - 1) < 1.e-5,
          "Invalid barycentric weights");
    a.localOffset = o.contains("offset") ? point<3>(o.at("offset")) : Vec3{};
    a.stiffness = scalar(o.at("stiffness"));
    a.damping = scalar(o.value("damping", 0.f));
    a.maxForce = scalar(o.value("maxForce", 0.f));
    check(a.stiffness > 0 || a.damping > 0, "Attachment has no force");
  }
}

Scene loadScene(const fs::path &path, Json &metadata) {
  check(fs::file_size(path) <= 128 * 1024 * 1024, "Oversized scene");
  auto j = Json::parse(std::ifstream(path));
  check(j.at("format") == "nedo.scene/1", "Expected format nedo.scene/1");
  Scene s;
  s.frames = integer(j.at("frames"), 10001);
  s.steps = integer(j.value("substeps", Json(10)), 101);
  s.iterations = integer(j.value("iterations", Json(30)), 101);
  check(s.frames >= 2 && s.steps && s.iterations, "Invalid frames or solver settings");
  s.gravity = track<3>(j.value("gravity", Json{0, -9.81, 0}), s.frames);
  s.bodyRadius = scalar(j.value("bodyRadius", s.bodyRadius), 1.e-8f);
  s.clothRadius = scalar(j.value("clothRadius", s.clothRadius), 1.e-8f);
  check(j.contains("queryRadius") || std::max(s.clothRadius, s.bodyRadius) < .020f,
        "Set a larger queryRadius for contact radii of 20 mm or more");
  size_t bytes = 0;
  std::set<string> names;
  check(j.at("meshes").is_array(), "Expected a meshes array");
  for (auto &o : j.at("meshes")) {
    string name = o.at("name");
    check(!name.empty() && names.insert(name).second, "Mesh names must be nonempty and unique");
    mesh(s, o, metadata, bytes);
  }
  readOptions(s, j);
  return s;
}
} // namespace GameEngine::NedoBaker::Upstream
