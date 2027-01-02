// Adapted from uraimo/NeDO.cpp v0.7.1 (Apache-2.0, commit 9c7ebd77db4813e1cab2c1bc62444a0c8fe61644).
// See Packages/nedo-baker/Licenses/Apache-2.0.txt and NOTICE.
#include "bake.hpp"
#include <fstream>

namespace GameEngine::NedoBaker::Upstream {

namespace {
// NumPy's uncompressed .npz layout: one NPY v1 array per ZIP member.
// Stream the moving body tracks directly, including repeated static poses.
class Archive {
  struct Entry {
    string name;
    U offset, size, crc;
  };
  vector<Entry> entries;
  std::ofstream out;
  U crc = 0;
  U offset() {
    auto n = std::streamoff(out.tellp());
    check(n >= 0 && n < UINT32_MAX, "Cannot write rollout (ZIP32 limit is 4 GiB)");
    return U(n);
  }
  void word(U n) { out.write(reinterpret_cast<const char *>(&n), 4); }
  void half(uint16_t n) { out.write(reinterpret_cast<const char *>(&n), 2); }
  void fields(const Entry &e) {
    half(20); // ZIP version
    half(0);
    half(0); // flags, stored
    half(0);
    half(33); // 1980-01-01
    word(e.crc);
    word(e.size);
    word(e.size);
    half(e.name.size());
    half(0);
  }

public:
  explicit Archive(const fs::path &path) : out(path, std::ios::binary) {
    static_assert(std::endian::native == std::endian::little);
    out.exceptions(std::ios::failbit | std::ios::badbit);
  }
  void bytes(const void *p, size_t n) {
    static constexpr auto table = []() {
      std::array<U, 256> a{};
      for (U i = 0; i < 256; ++i) {
        U value = i;
        for (int k = 0; k < 8; ++k)
          value = (value >> 1) ^ ((value & 1) ? 0xedb88320u : 0);
        a[i] = value;
      }
      return a;
    }();
    if (!n)
      return;
    const auto *data = static_cast<const unsigned char *>(p);
    for (size_t i = 0; i < n; ++i)
      crc = (crc >> 8) ^ table[(crc ^ data[i]) & 255];
    out.write(static_cast<const char *>(p), n);
  }
  template <class Writer>
  void array(string name, string dtype, std::initializer_list<size_t> shape, Writer emit) {
    string dims;
    for (auto n : shape)
      dims += std::to_string(n) + ",";
    string h = "{'descr': '<" + dtype + "', 'fortran_order': False, 'shape': (" + dims + "), }";
    h.append((64 - (11 + h.size()) % 64) % 64, ' ');
    h += '\n';
    Entry e{name + ".npy", offset(), 0, 0};
    word(0x04034b50);
    fields(e);
    out << e.name;
    U start = offset();
    crc = ~0u;
    bytes("\x93NUMPY\1\0", 8);
    uint16_t length = h.size();
    bytes(&length, 2);
    bytes(h.data(), h.size());
    emit();
    U end = offset();
    e.size = end - start;
    e.crc = ~crc;
    out.seekp(e.offset + 4);
    fields(e);
    out.seekp(end);
    entries.push_back(e);
  }
  void finish() {
    U start = offset();
    for (auto &e : entries) {
      word(0x02014b50);
      half(20);
      fields(e);
      half(0);
      half(0);
      half(0);
      word(0);
      word(e.offset);
      out << e.name;
    }
    U size = offset() - start;
    word(0x06054b50);
    half(0);
    half(0);
    half(entries.size());
    half(entries.size());
    word(size);
    word(start);
    half(0);
    out.close();
  }
};
} // namespace

void exportRollout(const Scene &s, const Bake &b, const fs::path &dir) {
  check(b.meta.at("substeps") == s.steps, "Rollout requires matching substeps");
  vector<int64_t> faces, bodyFaces, components, steps;
  vector<double> times;
  U bodyCount = 0, id = 0;
  for (auto &l : s.cloth)
    if (!l.lining) {
      for (auto v : l.triangles)
        faces.push_back(components.size() + v);
      components.insert(components.end(), l.pose.count, id++);
    }
  for (auto &c : s.colliders) {
    for (auto v : c.mesh.triangles)
      bodyFaces.push_back(bodyCount + v);
    bodyCount += c.pose.count;
  }
  for (U i = 0; i < b.frames; ++i) {
    steps.push_back(i * s.steps);
    times.push_back(i / b.fps);
  }
  double dt = 1. / b.fps;
  Json metadata = {
      {"case", b.meta.value("action", "cloth")},
      {"weights", b.meta.value("checkpoint", "unknown")},
      {"collision_backend", b.meta.value("collisionBackend", s.cachedBounds ? "cached" : "direct")},
      {"scale_scope", b.meta.value("scaleScope", s.scaleScope)},
      {"steps", steps.back()},
      {"total_steps", steps.back()},
      {"status", "complete"},
      {"failure", nullptr},
      {"seconds", b.meta.value("seconds", 0.)},
      {"layers", b.layers},
      {"host", b.meta.value("host", "unknown")}};
  string ascii = metadata.dump(-1, ' ', true);
  Words unicode(ascii.begin(), ascii.end());
  uint64_t size =
      uint64_t(b.frames) * bodyCount * 12 + b.xyz.size() * 4 + unicode.size() * 4 +
      (faces.size() + bodyFaces.size() + components.size() + steps.size() + times.size()) * 8;
  check(size + 65536 < UINT32_MAX, "Rollout exceeds ZIP32 limit (4 GiB)");
  Archive a(dir / "rollout.npz");
  a.array("positions", "f4", {b.frames, b.vertices, 3},
          [&] { a.bytes(b.xyz.data(), b.xyz.size() * 4); });
  a.array("body_positions", "f4", {b.frames, bodyCount, 3}, [&] {
    for (U f = 0; f < b.frames; f++)
      for (auto &c : s.colliders) {
        size_t n = size_t(c.pose.count) * 3;
        a.bytes(c.pose.data.data() + (c.pose.data.size() == n ? 0 : f * n), n * 4);
      }
  });
  a.array("faces", "i8", {faces.size() / 3, 3}, [&] { a.bytes(faces.data(), faces.size() * 8); });
  a.array("body_faces", "i8", {bodyFaces.size() / 3, 3},
          [&] { a.bytes(bodyFaces.data(), bodyFaces.size() * 8); });
  a.array("component_id", "i8", {b.vertices},
          [&] { a.bytes(components.data(), components.size() * 8); });
  a.array("saved_steps", "i8", {b.frames}, [&] { a.bytes(steps.data(), steps.size() * 8); });
  a.array("times", "f8", {b.frames}, [&] { a.bytes(times.data(), times.size() * 8); });
  a.array("dt", "f8", {}, [&] { a.bytes(&dt, 8); });
  a.array("metadata_json", "U" + std::to_string(unicode.size()), {},
          [&] { a.bytes(unicode.data(), unicode.size() * 4); });
  a.finish();
  std::ofstream plan(dir / "plan.yaml");
  plan << "render:\n  direction: [0.0, 0.0, 3.0]\n";
  plan.close();
  check(bool(plan), "Cannot write render settings");
  std::cout << metadata.dump(2) << '\n';
}
} // namespace GameEngine::NedoBaker::Upstream
