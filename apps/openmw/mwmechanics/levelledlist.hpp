#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include <components/common/random/rng.hpp>

namespace ESM {
struct LevelledListBase;
class RefId;
} // namespace ESM

namespace MWMechanics {

/// Appends the entries of `list` that may be drawn for a player of `level`: every one up to it where the list
/// calculates from all levels, else those of the highest. The flag for that is another in a list of creatures.
void appendCandidates(
    const ESM::LevelledListBase& list,
    bool creature,
    std::int32_t level,
    std::vector<ESM::RefId>& candidates
);

/// @return ID of resulting item, or empty if none
ESM::RefId getLevelledItem(
    const ESM::LevelledListBase* levItem,
    bool creature,
    Common::Rng::Generator& prng,
    std::optional<std::int32_t> level = {}
);

} // namespace MWMechanics
