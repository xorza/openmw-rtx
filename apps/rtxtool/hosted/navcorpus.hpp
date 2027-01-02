#pragma once

#include <cstdint>
#include <vector>

#include <apps/rtxtool/model/place.hpp>
#include <components/nav/corpus/tilecorpus.hpp>

namespace Threads {
class ThreadSystem;
}

namespace RtxTool {
/// One ground in `every` of those the world's tiles are built on, or of the cell at `only` where it names one, by the
/// path the game's own preparation takes to them: each once, with every size that has a tile on it, in the order of
/// their keys. The world stands.
std::vector<Nav::CorpusTile> gatherCorpus(Threads::ThreadSystem& threads, const CellAddress& only, std::uint32_t every);
} // namespace RtxTool
