#pragma once

#include <string>
#include <vector>

#include <components/nav/corpus/tilecorpus.hpp>

namespace Nav::Benches {
/// Tiles that a bench builds together, and answers for a mesh of them at the average.
struct Workload {
    std::string mName;
    std::vector<CorpusTile> mTiles;
};

/// The content's own tiles where `OPENMW_NAV_BENCH_TILES` names a file of them (`nav --tiles`), or else a made scene of
/// each kind that holds the time of a content's preparation, near the median of its kind in triangles and polygons
/// (`.notes/research/2026-12-31-what-a-navigators-tile-costs.md`).
///
/// Throws `std::runtime_error` where the file is no corpus.
std::vector<Workload> readWorkloads();
} // namespace Nav::Benches
