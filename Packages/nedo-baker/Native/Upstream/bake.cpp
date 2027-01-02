// Adapted from uraimo/NeDO.cpp v0.7.1 (Apache-2.0, commit 9c7ebd77db4813e1cab2c1bc62444a0c8fe61644).
// See Packages/nedo-baker/Licenses/Apache-2.0.txt and NOTICE.
#include "bake.hpp"
#include <fstream>
#include <set>

namespace GameEngine::NedoBaker::Upstream {

namespace {
U positive(const Json &v, U bound) {
  check(v.is_number_integer() && v >= 1 && v <= bound, "Invalid result count");
  return v.get<U>();
}
void compatible(const Json &a, const Json &b) {
  for (auto key : {"inputs", "counts", "material", "full"})
    if (a.contains(key) && b.contains(key))
      check(a.at(key) == b.at(key), "Incompatible simulation metadata");
}
} // namespace

Bake::Bake(const fs::path &directory) {
  auto path = directory / "web-dat.f32";
  meta = Json::parse(std::ifstream(directory / "web-dat.json"));
  frames = positive(meta.at("frames"), 10000);
  fps = meta.value("fps", 30.);
  check(fps >= 1 && fps <= 1000, "Invalid sample rate");
  auto size = fs::file_size(path);
  check(frames >= 2 && size && size <= 96000000 && size % (12 * frames) == 0,
        "Invalid result size");
  vertices = size / (12 * frames);
  if (meta.contains("vertices"))
    check(meta.at("vertices") == vertices, "Result size disagrees with vertex count");
  layers = meta.at("layers").get<vector<string>>();
  check(!layers.empty() && layers.size() <= 32 &&
            std::set<string>(layers.begin(), layers.end()).size() == layers.size(),
        "Invalid result layers");
  if (meta.contains("counts")) {
    const auto &sizes = meta.at("counts");
    check(sizes.is_array() && sizes.size() == layers.size(), "Invalid layer counts");
    for (auto &v : sizes)
      counts.push_back(positive(v, vertices));
    check(std::accumulate(counts.begin(), counts.end(), 0u) == vertices,
          "Layer counts disagree with result");
  } else if (layers.size() == 1) {
    counts.push_back(vertices);
  }
  xyz.resize(size / 4);
  check(
      bool(std::ifstream(path, std::ios::binary).read(reinterpret_cast<char *>(xyz.data()), size)),
      "Cannot read position stream");
  for (auto x : xyz)
    check(std::isfinite(x), "Nonfinite position");
}

void Bake::match(const Scene &s, const Json &input) const {
  check(frames == s.frames && vertices * 3 == s.stride && fps == s.fps,
        "Wrong scene dimensions or fps");
  compatible(meta, input);
  U start = 0, index = 0;
  for (auto &l : s.cloth) {
    if (l.lining)
      continue;
    check(index < layers.size() && layers[index] == l.name &&
              (counts.empty() || counts[index] == l.pose.count),
          "Wrong layer order or size");
    check(std::equal(l.pose.data.begin(), l.pose.data.begin() + 3 * l.pose.count, pose(0, start)),
          "Different starting pose");
    start += l.pose.count;
    ++index;
  }
  check(index == layers.size(), "Wrong layer count");
}

ReportOptions::ReportOptions(const vector<string> &args) {
  bool compare = args[0] == "--compare";
  for (size_t i = 3; i < args.size(); ++i) {
    const auto &key = args[i];
    if (key == "--per-frame") {
      check(!perFrame, "Duplicate --per-frame");
      perFrame = true;
      continue;
    }
    bool valid = compare ? key == "--threshold-mm" || key == "--max-mm" || key == "--rms-mm"
                         : key == "--max-crossings" || key == "--max-penetration-mm" ||
                               key == "--max-strain-pct" || key == "--max-jitter-mm";
    if (!valid)
      throw std::runtime_error("Unknown option: " + key);
    check(++i < args.size(), "Missing numeric value");
    auto value = Json::parse(args[i], nullptr, false);
    check(value.is_number() && value >= 0, "Expected a nonnegative number");
    double x = value.get<double>();
    if (key == "--threshold-mm") {
      check(thresholds.size() < 32, "Too many thresholds");
      thresholds.push_back(x);
    } else {
      check(key != "--max-crossings" || std::floor(x) == x, "Expected an integer crossing limit");
      check(limits.emplace(key, x).second, "Duplicate limit");
    }
  }
}

int ReportOptions::write(Json &report, const std::map<string, double> &values) const {
  bool pass = true;
  for (auto &[key, limit] : limits) {
    double value = values.at(key);
    bool ok = value <= limit;
    report["limits"][key] = {{"value", value}, {"limit", limit}, {"passed", ok}};
    pass &= ok;
  }
  if (!limits.empty())
    report["passed"] = pass;
  std::cout << report.dump(2) << '\n';
  return pass ? 0 : 3;
}

namespace {
// Preserve the first occurrence of a tied maximum even when combining layers.
struct Distances {
  vector<double> samples;
  double sum = 0, maximum = 0;
  U peakFrame = 0, peakVertex = 0;
  Words affected;
  void add(double d, U frame, U vertex) {
    samples.push_back(d);
    sum += d * d;
    if (d > maximum) {
      maximum = d;
      peakFrame = frame;
      peakVertex = vertex;
    }
  }
  void finishFrame(std::span<const double> limits, double worst) {
    affected.resize(limits.size());
    for (size_t i = 0; i < limits.size(); ++i)
      affected[i] += worst > limits[i];
  }
  double rms() const { return std::sqrt(sum / samples.size()); }
  Json report(const Bake &layout, const vector<double> &limits) {
    std::sort(samples.begin(), samples.end());
    auto percentile = [&](double q) {
      double p = q * (samples.size() - 1);
      return std::lerp(samples[size_t(p)], samples[size_t(std::ceil(p))], p - std::floor(p));
    };
    Json peak = nullptr;
    if (maximum > 0) {
      peak = {{"frame", peakFrame}, {"globalVertex", peakVertex}};
      U start = 0;
      for (U i = 0; i < layout.counts.size(); ++i) {
        if (peakVertex < start + layout.counts[i]) {
          peak["layer"] = layout.layers[i];
          peak["vertex"] = peakVertex - start;
          break;
        }
        start += layout.counts[i];
      }
    }
    Json out = {{"samples", samples.size()}, {"rmsMM", rms()},   {"p95MM", percentile(.95)},
                {"p99MM", percentile(.99)},  {"maxMM", maximum}, {"peak", peak}};
    for (size_t i = 0; i < limits.size(); ++i) {
      auto count = samples.end() - std::upper_bound(samples.begin(), samples.end(), limits[i]);
      out["thresholds"].push_back(
          {{"mm", limits[i]}, {"samplesAbove", count}, {"framesAbove", affected[i]}});
    }
    return out;
  }
};
} // namespace

int compareBakes(const vector<string> &args) {
  check(args.size() >= 3, "Expected two bake directories");
  ReportOptions options(args);
  Bake a(args[1]), b(args[2]);
  for (auto key : {"frames", "layers", "iterations", "substeps"})
    check(a.meta.at(key) == b.meta.at(key), "Different simulations");
  check(a.vertices == b.vertices && a.fps == b.fps, "Different sample sizes or rates");
  compatible(a.meta, b.meta);
  check(std::equal(a.pose(0), a.pose(1), b.pose(0)), "Different starting pose");
  // Legacy streams may lack counts. Still provide whole-frame metrics in that case.
  const Bake &layout = a.counts.empty() ? b : a;
  const auto &limits = options.thresholds;
  Distances all;
  all.samples.reserve(size_t(a.frames - 1) * a.vertices);
  vector<Distances> layers(layout.counts.size());
  Json frames = Json::array();
  for (U f = 1; f < a.frames; ++f) {
    Distances frame;
    Json row = Json::object();
    U end = 0;
    for (U i = 0; i < std::max<size_t>(1, layers.size()); ++i) {
      Distances part;
      U start = end;
      end += layers.empty() ? a.vertices : layout.counts[i];
      for (U v = start; v < end; ++v) {
        auto x = a.pose(f, v), y = b.pose(f, v);
        double d = 1000 * std::hypot(double(x[0]) - y[0], double(x[1]) - y[1], double(x[2]) - y[2]);
        all.add(d, f, v);
        frame.add(d, f, v);
        if (!layers.empty()) {
          layers[i].add(d, f, v);
          part.add(d, f, v);
        }
      }
      if (!layers.empty()) {
        layers[i].finishFrame(limits, part.maximum);
        if (options.perFrame)
          row["layers"][layout.layers[i]] = part.report(layout, {});
      }
    }
    all.finishFrame(limits, frame.maximum);
    if (options.perFrame) {
      row.update(frame.report(layout, {}));
      row["frame"] = f;
      frames.push_back(std::move(row));
    }
  }
  auto out = all.report(layout, limits);
  for (U i = 0; i < layers.size(); ++i)
    out["layers"][layout.layers[i]] = layers[i].report(layout, limits);
  if (options.perFrame)
    out["perFrame"] = std::move(frames);
  return options.write(out, {{"--max-mm", all.maximum}, {"--rms-mm", all.rms()}});
}
} // namespace GameEngine::NedoBaker::Upstream
