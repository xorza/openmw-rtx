#include "figureof.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string_view>

#include <gtest/gtest.h>

#include <components/vitals/block.hpp>
#include <components/vitals/board.hpp>

namespace TestingOpenMW {
std::optional<double> figureOf(const Vitals::Board& board, const std::string_view name) {
    const auto block = std::make_unique<Vitals::Block>();
    board.copy(*block);
    const auto row = std::ranges::find(block->mFigures, name, &Vitals::FigureRow::mName);
    if (row == block->mFigures.end()) {
        ADD_FAILURE() << "no figure named " << name;
        return std::nullopt;
    }
    return std::isnan(row->mValue) ? std::nullopt : std::optional(row->mValue);
}
} // namespace TestingOpenMW
