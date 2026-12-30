#pragma once

#include <optional>

#include <osg/Vec3f>

#include <apps/rtxtool/model/walk.hpp>
#include <components/esm/refid.hpp>

namespace RtxTool {
/// Who walks as each `WalkerSize`: found in the content that is loaded, among what walks, carries no script and is of a
/// size the navigator takes.
class WalkerChoice {
public:
    /// Who walks as `size` for a run that stands at `where`, or no one where the content has none.
    ///
    /// The first call measures every creature of the content, which loads its model.
    ESM::RefId choose(WalkerSize size, const osg::Vec3f& where);

private:
    struct Content {
        ESM::RefId mSmallest;
        ESM::RefId mLargest;
        ESM::RefId mPerson;
    };

    static Content measure();

    std::optional<Content> mContent;
};
} // namespace RtxTool
