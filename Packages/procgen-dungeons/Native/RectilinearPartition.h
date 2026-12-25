#pragma once

#include "Grid2D.h"

#include <cstdint>
#include <vector>

namespace GameEngine::ProcgenDungeons
{

struct RectilinearPartitionResult
{
    bool Valid = false;
    std::int64_t PolygonArea = 0;
    std::int64_t PartitionedArea = 0;
    int ConcaveVertexCount = 0;
    int GoodChordCount = 0;
    int MaxIndependentSetSize = 0;
    int TheoreticalMinimumCount = 0;
    std::vector<IntRect> Rectangles;
};

// Partitions a simple, hole-free, axis-aligned integer polygon into the
// minimum possible number of non-overlapping axis-aligned rectangles using
// concave-corner good chords, bipartite maximum matching (Konig's theorem),
// and maximum independent set cuts.
RectilinearPartitionResult PartitionRectilinearPolygon(const std::vector<IntPoint>& vertices);

// Independently validates that all rectangles are valid, pairwise non-overlapping,
// and sum to the exact polygon area.
bool ValidateRectilinearPartition(const RectilinearPartitionResult& result);

// Builds a sample hole-free rectilinear polygon (U-shape with inner notch) for previews and tests.
std::vector<IntPoint> BuildSampleRectilinearPolygon();

} // namespace GameEngine::ProcgenDungeons
