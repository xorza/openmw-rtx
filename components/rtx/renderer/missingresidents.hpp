#pragma once

#include <algorithm>
#include <cstdint>

namespace Rtx
{
    /// **Residents the plan gives something that stand nothing yet, by why**, of the tiers a count is taken over,
    /// what is shown or what is near (`ResidencyReport::mMissingShown`, `mMissingNear`): what a frame that draws the
    /// whole world has none of, where a raise still on its way draws what stands below it, and what a wait that
    /// stalls names (`Residency`).
    struct MissingResidents
    {
        /// Textures whose texels were asked of the feed and have not come.
        std::uint32_t mAsked = 0;

        /// Textures whose texels came and wait for room in the arena or for the upload's share.
        std::uint32_t mArrived = 0;

        /// Textures not asked yet: a file's while the feed is out of credit; a sprite's light bake while its source
        /// stands at another level; a ground composite while a layer stands nothing; a bake or a composite ready to be
        /// made with no room for it.
        std::uint32_t mUnaskedFiles = 0;
        std::uint32_t mUnaskedBakes = 0;
        std::uint32_t mUnaskedComposites = 0;
        std::uint32_t mUnaskedForRoom = 0;

        /// Meshes placing nothing.
        std::uint32_t mMeshes = 0;

        /// Of those, the ones the hand-over found no room for, and of these the ones of a large class, which stands in
        /// a block of its own.
        std::uint32_t mMeshesForRoom = 0;
        std::uint32_t mMeshesForRoomLarge = 0;

        constexpr std::uint32_t textures() const
        {
            return mAsked + mArrived + mUnaskedFiles + mUnaskedBakes + mUnaskedComposites + mUnaskedForRoom;
        }

        constexpr std::uint32_t total() const { return textures() + mMeshes; }

        /// The most of each kind the two count.
        friend constexpr MissingResidents most(const MissingResidents& left, const MissingResidents& right)
        {
            static_assert(sizeof(MissingResidents) == 9 * sizeof(std::uint32_t), "a kind the most leaves out");
            return MissingResidents{ .mAsked = std::max(left.mAsked, right.mAsked),
                .mArrived = std::max(left.mArrived, right.mArrived),
                .mUnaskedFiles = std::max(left.mUnaskedFiles, right.mUnaskedFiles),
                .mUnaskedBakes = std::max(left.mUnaskedBakes, right.mUnaskedBakes),
                .mUnaskedComposites = std::max(left.mUnaskedComposites, right.mUnaskedComposites),
                .mUnaskedForRoom = std::max(left.mUnaskedForRoom, right.mUnaskedForRoom),
                .mMeshes = std::max(left.mMeshes, right.mMeshes),
                .mMeshesForRoom = std::max(left.mMeshesForRoom, right.mMeshesForRoom),
                .mMeshesForRoomLarge = std::max(left.mMeshesForRoomLarge, right.mMeshesForRoomLarge) };
        }

        bool operator==(const MissingResidents& other) const = default;
    };
}
