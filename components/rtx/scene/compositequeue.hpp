#pragma once

#include <cstddef>
#include <vector>

#include <components/rtx/containers/rowvector.hpp>
#include <components/rtx/containers/runs.hpp>

#include "scenedesc.hpp"
#include "sceneroom.hpp"
#include "texturetable.hpp"

namespace Rtx
{
    /// How many chunks one `advance` may hand to the device to flatten — a bound on what an
    /// arrival frame pays, because every composite taken is a texture stood in the array and a
    /// dispatch over a quarter of a million texels of it. The rest wait a frame each, shading from
    /// their stacks.
    inline constexpr std::size_t sCompositesPerFrame = 2;

    /// **The most waiting chunks a frame looks at**: a band's hundreds wait while their layers' files are read, and
    /// with none standing every one was taken off the ring, asked of each layer and put back, each frame. Thirty-two
    /// looks a chunk the frame may flatten, so a chunk whose last layer just stood is reached within ten frames of a
    /// ring of several hundred.
    inline constexpr std::size_t sCompositeLooksPerFrame = 32 * sCompositesPerFrame;

    /// **Whether a texture stands on the device**, which residency says and the queue asks of a chunk's layers: an
    /// interface, since what stands is decided past the scene's folder (`Residency::standsFrom`).
    class LayerStanding
    {
    public:
        /// Whether `texture` stands on the device, or never will: a layer whose file failed is flattened as what
        /// stands for it, all it will ever read, where waited for it kept its chunk in the queue for good.
        virtual bool stands(TextureIndex texture) const = 0;

        LayerStanding(const LayerStanding&) = delete;
        LayerStanding& operator=(const LayerStanding&) = delete;

    protected:
        LayerStanding() = default;
        ~LayerStanding() = default;
    };

    /// Every chunk whose ground is to be flattened (`GroundFlattening`), in the order the walks
    /// asked. A chunk that asks is given a slot and its material's `mDiffuse`, and the slot arrives
    /// at the device empty: the backend sums the chunk's own stack into it in the placement after,
    /// reading the layers' textures and masks the device already holds. Nothing is wrong while a
    /// chunk waits: it keeps `mDiffuse` unset and the shader sums its layer stack at the hit.
    ///
    /// **A chunk with a layer that reflects is given a second slot, its gloss**, as its material's
    /// `mSpecular`, baked beside the albedo from the same stack. Distant ground is seen at grazing,
    /// where a dielectric's lobe is strongest, so a flattened chunk that dropped either would part
    /// from its stack at the edge of the active grid.
    ///
    /// **No threads and no bytes**: the frame a chunk is taken on is a count, `sCompositesPerFrame`
    /// a frame in the order asked, which is the same on every run.
    ///
    /// **At most one ask a material waits**, an ask a newer one replaced being dropped before the ring grows: made
    /// with a scene's room, the ring grows only where the material table has outgrown that room itself.
    class CompositeQueue
    {
    public:
        CompositeQueue() = default;

        /// A queue with room for an ask of every material `room` holds, as a scene made with it has
        /// (`SceneDesc::getRoom`).
        explicit CompositeQueue(const SceneRoom& room);

        /// Hands the chunks this walk marked to the schedule, then takes the next few in order,
        /// and says how many. Before anything reads what arrived, because a chunk taken takes a
        /// texture slot and is an arrival like any other.
        std::size_t advance(SceneDesc& scene, const LayerStanding& standing);

    private:
        /// Which chunk asked: the material's slot and where its layers sat when it did, so a slot
        /// another chunk took over in the meantime is not handed the first one's ground.
        struct Asked
        {
            MaterialIndex mMaterial = sNoRow;
            Run mLayers;

            bool operator==(const Asked& other) const = default;
        };

        /// Puts every chunk the walk wrote that wants flattening and is not already waiting onto
        /// the schedule, off the rows the scene says it wrote and never by scanning the table.
        void gather(const SceneDesc& scene);

        /// Takes the chunks at the front of the schedule, at most `limit` of them, and says how
        /// many. A chunk taken takes a texture slot and goes onto the material that asked; one
        /// whose slot another chunk took over while it waited is dropped, and one with a layer whose
        /// texture the device has yet to be handed whole goes to the back, each looked at once and
        /// `sCompositeLooksPerFrame` of them at the most. A chunk the texture
        /// table has no room for goes back to the front, and nothing is taken again until the table makes room
        /// (`TextureTable::getRoomMade`).
        std::size_t take(SceneDesc& scene, const LayerStanding& standing, std::size_t limit);

        /// Puts `asked` at the back of the schedule. A full ring first lets go of the asks a newer one replaced, and
        /// grows where every ask it holds is still a material's.
        void wait(const Asked& asked);

        /// Puts `asked`, the ask just taken from the front, back where it stood.
        void putBack(const Asked& asked);

        /// The ask `age` places behind the oldest.
        Asked& waitingAt(std::size_t age) { return mWaiting[(mFront + age) % mWaiting.size()]; }

        /// A ring of the asks, `mCount` of them from `mFront` on, oldest first: the order the walks
        /// asked in, which is the order the device flattens in. A ring and not a `deque`, which
        /// gives a block back and takes one again as a crossing's chunks come and go.
        std::vector<Asked> mWaiting;
        std::size_t mFront = 0;
        std::size_t mCount = 0;

        /// Where in `mWaiting` each material's ask stands, `sNoPosition` where it has none: what
        /// `gather` finds a chunk asking again by, without a pass over every waiting chunk for each
        /// written one. An ask stays in the ring after a newer one replaced it, naming no material,
        /// so a material has at most one position.
        RowVector<std::uint32_t, MaterialIndex> mPositions;
        static constexpr std::uint32_t sNoPosition = ~std::uint32_t{ 0 };

        /// The texture table's refusal of a composite, which holds the schedule until the table
        /// makes room: every chunk wants one, so the next would be refused the same way.
        RefusedTakes mRefused;
    };
}
