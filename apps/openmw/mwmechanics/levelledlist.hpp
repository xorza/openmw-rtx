#pragma once

#include <cstdint>
#include <optional>

#include <components/common/random/rng.hpp>

namespace ESM {
struct LevelledListBase;
class RefId;
} // namespace ESM

namespace MWMechanics {

/// @return ID of resulting item, or empty if none
ESM::RefId getLevelledItem(
    const ESM::LevelledListBase* levItem,
    bool creature,
    Common::Rng::Generator& prng,
    std::optional<std::int32_t> level = {}
);

} // namespace MWMechanics
