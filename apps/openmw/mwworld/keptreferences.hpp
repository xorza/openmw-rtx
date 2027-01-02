#pragma once

#include <cstddef>
#include <string>

namespace ESM {
class ESMWriter;
}

namespace MWWorld {
class CellStore;
class WorldModel;

/// What play changed of a cell's references, as a saved game holds it: what the references are brought back from, and
/// what the next save copies.
class KeptReferences {
public:
    KeptReferences() = default;

    explicit KeptReferences(const CellStore& loaded);

    /// Changes the references of `cell`, as the content has them, to what was kept of them.
    void readInto(CellStore& cell, WorldModel& world) const;

    void writeTo(ESM::ESMWriter& writer) const;

    std::size_t getBytes() const { return mSubrecords.size(); }

private:
    std::string mSubrecords;
};
} // namespace MWWorld
