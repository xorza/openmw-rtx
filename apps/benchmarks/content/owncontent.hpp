#pragma once

#include <filesystem>

namespace MWWorld {
/// A small content file made up here, for a run that names none: 64 cells outdoors of 64 chairs each. Gone with this.
class OwnContent {
public:
    OwnContent();
    ~OwnContent();
    OwnContent(const OwnContent&) = delete;
    OwnContent& operator=(const OwnContent&) = delete;

    const std::filesystem::path& getFile() const { return mFile; }

private:
    std::filesystem::path mFile;
};
} // namespace MWWorld
