// Adapted from uraimo/NeDO.cpp v0.7.1 (Apache-2.0, commit 9c7ebd77db4813e1cab2c1bc62444a0c8fe61644).
// See Packages/nedo-baker/Licenses/Apache-2.0.txt and NOTICE.
#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <map>
#include <numeric>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace GameEngine::NedoBaker::Upstream {
using namespace std::string_literals;
using std::string;
using std::vector;
using U = uint32_t;
using Words = vector<U>;
using Floats = vector<float>;
namespace fs = std::filesystem;
inline void check(bool valid, const char *message) {
  if (!valid)
    throw std::runtime_error(message);
}
inline U bits(float f) { return std::bit_cast<U>(f); }
inline float fp(U u) { return std::bit_cast<float>(u); }
inline U ceilDiv(U n, U d) { return (n + d - 1) / d; }
struct Mesh {
  Floats positions, previous;
  Words triangles, nodes, ordered;
  Floats vertices;
  bool update(bool refit = false);
};
struct Track {
  U count = 0;
  Floats data;
  void sample(U frame, double fraction, Floats &dest) const;
};
bool closedSurface(const Words &triangles);
struct Collider {
  string name;
  U filter = ~0u;
  Track pose;
  Mesh mesh;
  float friction = 1.f, queryDistance = .05f;
};
using Vec3 = std::array<float, 3>;
using Quat = std::array<float, 4>;
struct Primitive {
  U filter = ~0u;
  U type = 0;
  float radius = 0, friction = 0;
  vector<Vec3> p0, p1;
  vector<Quat> rotation;
  double pack(U frame, U sub, U steps, Words &out) const;
};
struct Cloth {
  U filter = ~0u;
  string name;
  U offset = 0, hostLayer = 0;
  Track pose;
  Floats rest, current, velocities;
  Words triangles, pins, host;
  std::array<double, 8> material{};
  bool curved = false, lining = false;
  bool animated = false, selfContact = true;
  U regularization = 1;
  float membrane = 800;
  Floats stiffness;
};
struct Spring {
  U layer, index;
  float stiffness, damping, limit;
};
struct Stitch {
  U vertex, left, right;
  float ratio, stiffness;
};
struct Attachment {
  U layer, vertex, surface, face;
  Vec3 bary, localOffset;
  float stiffness, damping, maxForce;
};
struct ExternalForce {
  U layer;
  Words vertices;
  vector<Vec3> samples;
};
struct Scene {
  U frames = 0, steps = 0, iterations = 0, verts = 0, faces = 0, edges = 0, hinges = 0, stride = 0;
  float bodyRadius = .002f, clothRadius = .002f;
  float fps = 30;
  // Resolve geometry-dependent defaults after all layers and stitches are known.
  std::optional<double> queryOverride;
  std::optional<U> ringsOverride;
  std::optional<float> bodyStiffnessOverride;
  float clothStiffness = 1000, edgeEps = 1.e-5f;
  double frictionEps = .01, datGamma = .85;
  U vtBufferSize = 262144, eeBufferSize = 655360;
  bool reuseContacts = true;
  string scaleScope = "global", initialization = "adaptive";
  U groups = 0;
  bool fp32 = false, deterministic = true, cachedBounds = false, animated = false;
  vector<Cloth> cloth;
  vector<Collider> colliders;
  vector<Primitive> primitives;
  vector<Attachment> attachments;
  vector<ExternalForce> forces;
  bool surfaceContacts() const {
    return std::any_of(primitives.begin(), primitives.end(),
                       [](const auto &p) { return p.type != 0; });
  }
  void sampleForces(U frame, U sub, Floats &out) const;
  vector<Spring> springs;
  vector<Stitch> stitches;
  vector<std::array<float, 3>> gravity;
  std::map<string, Words> buffers;
  // NeDO's two-layers preset keeps contact active next to seams.
  bool layered() const {
    return !stitches.empty() || std::count_if(cloth.begin(), cloth.end(),
                                              [](auto &l) { return !l.animated && !l.lining; }) > 1;
  }
  double queryRadius() const {
    const bool narrow = layered() && std::max(bodyRadius, clothRadius) < .008f;
    return queryOverride.value_or(narrow ? .008 : .020);
  }
  U filterRings() const { return ringsOverride.value_or(layered() ? 1 : 2); }
  float bodyStiffness() const { return bodyStiffnessOverride.value_or(layered() ? 2000.f : 1000.f); }
  void topology();
  void weights(const unsigned char *);
};
extern const unsigned char model05fp16[], model08fp16[], model05fp32[], model08fp32[];
extern const char digest05fp16[], digest08fp16[], digest05fp32[], digest08fp32[];
extern const std::map<string, const char *> shaders;
struct InlayGap {
  double p95MM, maxMM;
};
struct Result {
  Floats xyz;
  vector<InlayGap> linings;
  double setup = 0, seconds = 0, first = 0, pinMM = 0;
  string adapter;
};
Result simulate(Scene &, bool newer);
string probe(bool &fp32);
} // namespace GameEngine::NedoBaker::Upstream
