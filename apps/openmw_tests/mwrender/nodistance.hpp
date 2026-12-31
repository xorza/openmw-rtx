#pragma once

#include <glm/vec2.hpp>

#include <apps/openmw/mwrender/rtx/world/tracedterrain.hpp>
#include <components/rtx/mirror/cells/predictedbands.hpp>

namespace MWRender::Testing {
/// A ring that stands no ground past the loaded cells.
struct NoDistance final : StandingGround {
    bool standsGround(const glm::ivec2&) const override { return false; }

    const Rtx::HeldCell* heldCellAt(const glm::ivec2&) const override { return nullptr; }

    Rtx::PredictedBands& getPredictedBands() const override { return mBands; }

    mutable Rtx::PredictedBands mBands;
};
} // namespace MWRender::Testing
