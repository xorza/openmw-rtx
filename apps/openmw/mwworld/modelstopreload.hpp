#pragma once

#include <vector>

#include <components/vfs/pathutil.hpp>

namespace MWWorld {
/// What a cell's preloader reads for a reference, as the records name it: whether a file stands there is the worker's
/// to ask.
struct ModelsToPreload {
    std::vector<VFS::Path::NormalizedView> mModels;

    /// Those of `mModels` an actor shows sheathed under the game's settings, in the model beside the item's own
    /// (`MWRender::getSheathedModel`), which no record names.
    std::vector<VFS::Path::NormalizedView> mSheathed;
};
} // namespace MWWorld
