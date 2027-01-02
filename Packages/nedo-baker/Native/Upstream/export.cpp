// Adapted from uraimo/NeDO.cpp v0.7.1 (Apache-2.0, commit 9c7ebd77db4813e1cab2c1bc62444a0c8fe61644).
// See Packages/nedo-baker/Licenses/Apache-2.0.txt and NOTICE.
#include "bake.hpp"
#include <fstream>
#include <iomanip>

namespace GameEngine::NedoBaker::Upstream {

namespace {
string number(U i, size_t width) {
  string n = std::to_string(i);
  return string(width - n.size(), '0') + n;
}
void writeObj(const fs::path &path, const Cloth &l, const float *data) {
  std::ofstream out(path);
  out << std::setprecision(9);
  for (U v = 0; v < l.pose.count; ++v, data += 3)
    out << "v " << data[0] << ' ' << data[1] << ' ' << data[2] << '\n';
  auto &tri = l.triangles;
  for (size_t t = 0; t < tri.size(); t += 3)
    out << "f " << tri[t] + 1 << ' ' << tri[t + 1] + 1 << ' ' << tri[t + 2] + 1 << '\n';
  out.close();
  check(bool(out), "Cannot write OBJ");
}
void writeCache(const fs::path &path, const Bake &b, U start, U count) {
  static_assert(std::endian::native == std::endian::little && sizeof(float) == 4);
  std::ofstream out(path, std::ios::binary);
  // PC2 version 1. Start at scene frame zero, one sample per frame.
  const U header[] = {1, count, bits(0.f), bits(1.f), b.frames};
  out.write("POINTCACHE2", 12);
  out.write(reinterpret_cast<const char *>(header), sizeof(header));
  for (U f = 0; f < b.frames; ++f)
    out.write(reinterpret_cast<const char *>(b.pose(f, start)), 12 * count);
  out.close();
  check(bool(out), "Cannot write PC2");
}
} // namespace

void exportAnimation(const Scene &s, const Bake &b, const vector<string> &args) {
  check(args.size() == 4 ||
            (args.size() == 6 && args[4] == "--format" && (args[5] == "pc2" || args[5] == "obj")),
        "Expected --export INPUT BAKE NEW_DIRECTORY [--format pc2|obj]");
  fs::path dir = args[3];
  check(!args[3].starts_with("--") && fs::create_directory(dir), "Use a new export directory");
  if (args.size() == 4)
    return exportRollout(s, b, dir);
  Json manifest = {{"format", args[5]}, {"frames", b.frames}, {"fps", b.fps},
                   {"firstFrame", 0},   {"units", "metres"},  {"layers", Json::array()}};
  U start = 0, index = 0;
  for (auto &l : s.cloth) {
    if (l.lining)
      continue;
    // Keep user-provided names in JSON only, never in filesystem paths.
    string stem = "layer-" + number(index++, 2);
    Json row = {{"name", l.name}, {"vertices", l.pose.count}};
    if (args[5] == "pc2") {
      row["mesh"] = stem + ".obj";
      row["cache"] = stem + ".pc2";
      writeObj(dir / (stem + ".obj"), l, b.pose(0, start));
      writeCache(dir / (stem + ".pc2"), b, start, l.pose.count);
    } else {
      row["sequence"] = stem + "-####.obj";
      for (U f = 0; f < b.frames; ++f)
        writeObj(dir / (stem + "-" + number(f, 4) + ".obj"), l, b.pose(f, start));
    }
    manifest["layers"].push_back(row);
    start += l.pose.count;
  }
  std::ofstream info(dir / "animation.json");
  info << manifest.dump(2) << '\n';
  info.close();
  check(bool(info), "Cannot write animation manifest");
  std::cout << manifest.dump(2) << '\n';
}
} // namespace GameEngine::NedoBaker::Upstream
