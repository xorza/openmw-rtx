#pragma once

#include <optional>
#include <string_view>

#include <glm/vec3.hpp>

#include <apps/rtxtool/model/walk.hpp>
#include <components/esm/refid.hpp>
#include <components/nav/types/agentbounds.hpp>

namespace RtxTool {
/// Who walks as each `WalkerSize`: found in the content that is loaded, among what walks, carries no script and is of a
/// size the navigator takes.
class WalkerChoice {
public:
    struct Chosen {
        ESM::RefId mId;

        /// What it paths at indoors.
        Nav::AgentBounds mBounds;
    };

    /// Who walks as `size`, or no one where the content has none. Not the largest of a place, which is asked with it.
    ///
    /// The first call measures every creature of the content, which loads its model.
    std::optional<Chosen> choose(WalkerSize size);

    /// Who walks as `walker`, a size by its name or a creature's or a person's id, or no one where the content has
    /// none.
    std::optional<Chosen> choose(std::string_view walker);

    /// The largest creature that walks about `where`, or a person where none does.
    std::optional<Chosen> chooseLargestAbout(const glm::vec3& where);

private:
    struct Content {
        std::optional<Chosen> mSmallest;
        std::optional<Chosen> mPerson;
        std::optional<Chosen> mLargest;
    };

    static Content measure();

    std::optional<Content> mContent;
};
} // namespace RtxTool
