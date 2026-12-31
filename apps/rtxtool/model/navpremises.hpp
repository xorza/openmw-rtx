#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "runidentity.hpp"

namespace RtxTool {
/// What a run of `nav` stood under, which two records it is held to agree on but for the build.
struct NavPremises {
    /// What it did, `build` or `ask`.
    std::string_view mKind;

    /// Its build and its content.
    RunIdentity mIdentity;

    /// Whether the build keeps its asserts: a debug build's time is not one to quote.
    bool mAsserts = false;

    /// How many logical CPUs the process may use.
    std::size_t mCpus = 0;

    /// The one cell it was asked of, or empty for every one, and one place in how many.
    std::string mCell;
    std::uint32_t mEvery = 1;
};

/// The first line of the record, `{"header": …}` as `recordHeaderLine` writes a measured run's, with every premise but
/// the build under `shared`.
std::string recordHeaderLine(const NavPremises& premises);
} // namespace RtxTool
