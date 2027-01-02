#pragma once

#include <span>
#include <string>
#include <string_view>

#include <apps/rtxtool/instruments/resourcecaches.hpp>
#include <components/contentstore/store.hpp>
#include <components/disk/use.hpp>
#include <components/platform/process.hpp>
#include <components/rtx/mirror/cells/contentmemory.hpp>
#include <components/rtx/preprocess/passkit/texelreads.hpp>
#include <components/rtx/renderer/devicetraffic.hpp>
#include <components/rtx/renderer/framereport.hpp>
#include <components/rtx/renderer/renderer.hpp>
#include <components/rtx/residency/residency.hpp>
#include <components/threads/use.hpp>

#include "counters.hpp"
#include "frameuse.hpp"
#include "placefigures.hpp"
#include "residencymost.hpp"

namespace RtxTool {
/// One place as the report prints it: what it stood in, what it was built out of, the four
/// distributions, the device's own account, the clock and the frame rate.
///
/// **Built whole and returned rather than streamed**, because the game logs its report and a
/// table split across log lines by a timestamp apiece is not one. Frames drawn for another `use` than their
/// times say so above the table.
std::string describePlace(const BenchPlace& place, FrameUse use);

/// What the host holds of the content as the line under a place's heaps says it, the line
/// whole; nothing where the mirror holds nothing.
std::string describeHostHeld(const Rtx::ContentMemory& content);

/// What the game holds beside the renderer as one line, or nothing where it holds no cell.
std::string describeGameHeld(const GameHeld& game);

/// What the ring holds against what stands by distance, as one line, or nothing where it holds no placement.
std::string describeRingStanding(const Rtx::RingStanding& ring);

/// The asks for the files' headers' texels by why, with their bytes, as one line, or nothing where none was asked.
std::string describeTexelReads(const Rtx::TexelReads& reads);

/// A place's residency at its most, one line; nothing for a place that took no frame.
std::string describeResidency(const ResidencyMost& most);

/// **What crossed to the device and back over a span**, a line that opens with `lead`: what residency's frames
/// issued, uploaded and copied in all, what the host staged for the device's buffers and its images, and the
/// images read back; nothing where nothing crossed and no frame closed.
std::string describeTraffic(
    std::string_view lead,
    const Rtx::ResidencyTotals& residency,
    const Rtx::DeviceTraffic& device
);

/// What the content store read and wrote over a span, a line that opens with `lead`, or nothing where it was
/// asked nothing.
std::string describeStore(std::string_view lead, const ContentStore::Stats& store);

/// What the process held of the system's memory, as the line under a place's heaps says it.
std::string describeHostMemory(const HostMemory& host);

/// **What the process took over a span**, a line that opens with `lead`, the span's name and the line's indent:
/// the processors it kept busy, its faults, what its calls read and wrote and what of it reached storage, and its
/// switches. `spent` is a reading from the process's start, or two readings' difference (`Usage::since`).
std::string describeSpent(std::string_view lead, const Platform::Process::Usage& spent);

/// **Everything spent over a span, as the lines under a place say it**, the first opening with `lead`, the span's
/// name: what the process took and the machine stalled on, what crossed to the device, the texels asked, the
/// store's reads and writes and the caches' asks against what they hold (`held`), each only where there is
/// something to say. `spent` is two readings' difference (`Counters::since`).
std::string describeCounted(std::string_view lead, const Counters& spent, const CachesHeld& held);

/// **What the threads waited for and did over a place**, a line of each kind under the place's others, the first three
/// of each (`Threads::ThreadsUse::describe`).
std::string describeThreads(const Threads::ThreadsUse& use);
std::string describeDisk(const Disk::DiskUse& use);

/// What the machine waited on memory and storage for and swapped between two readings, a line that opens with
/// `lead`, or nothing where every figure would read as nought: no stall of half a millisecond and no twentieth
/// of a MiB swapped.
std::string describeStalled(std::string_view lead, const Platform::Process::MachineStalls& stalled);

/// What `wrote` holds as a report says it: the stores in all, and each module's after a colon, with where it
/// first stored one where the census said.
std::string describeNotFinite(const Rtx::NotFinite& wrote);

/// What the renderer kept of a frame that stored a value not finite, as a file says it: the frame, each
/// image's first texel not finite, and each image's window around the centre a row a line, a texel's four
/// components apart from the next by a bar, as floats or, for an image of words, as words. A texel past the
/// frame's edge is a dash.
std::string describeNotFiniteFrame(const Rtx::NotFiniteFrame& kept);

/// What a whole run came to, under the places. Empty for a run of one place, which has already
/// said everything this would.
std::string describeTotal(std::span<const BenchPlace> places);
} // namespace RtxTool
