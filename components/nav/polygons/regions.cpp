// Copyright (c) 2009-2010 Mikko Mononen memon@inside.org
//
// This software is provided 'as-is', without any express or implied
// warranty.  In no event will the authors be held liable for any damages
// arising from the use of this software.
// Permission is granted to anyone to use this software for any purpose,
// including commercial applications, and to alter it and redistribute it
// freely, subject to the following restrictions:
// 1. The origin of this software must not be misrepresented; you must not
//    claim that you wrote the original software. If you use this software
//    in a product, an acknowledgment in the product documentation would be
//    appreciated but is not required.
// 2. Altered source versions must be plainly marked as such, and must not be
//    misrepresented as being the original software.
// 3. This notice may not be removed or altered from any source distribution.
//
// This is an altered version of Recast (github.com/recastnavigation/recastnavigation), and not the original.

#include "regions.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "openfield.hpp"

namespace Nav {
namespace {
constexpr std::uint32_t sNone = OpenField::sNone;

bool isBorder(const std::uint16_t region) {
    return (region & OpenField::sBorderRegion) != 0;
}

/// Whether `region` is one of the tile's own, neither none nor the border's.
bool isInside(const std::uint16_t region) {
    return region != 0 && !isBorder(region);
}

/// Gives the ground of columns `[firstColumn, lastColumn)` and rows `[firstRow, lastRow)` to a region of the border.
void paintBorder(
    OpenField& field,
    const std::int32_t firstColumn,
    const std::int32_t lastColumn,
    const std::int32_t firstRow,
    const std::int32_t lastRow,
    const std::uint16_t region
) {
    for (std::int32_t row = firstRow; row < lastRow; ++row) {
        const std::uint32_t end = field.mColumns[field.mShape.getColumn(lastColumn - 1, row) + 1];
        for (std::uint32_t place = field.mColumns[field.mShape.getColumn(firstColumn, row)]; place < end; ++place) {
            if (field.mAreas[place] != 0) {
                field.mRegions[place] = static_cast<std::uint16_t>(region | OpenField::sBorderRegion);
            }
        }
    }
}

constexpr std::uint16_t sMany = 0xffff;

/// Cuts the ground inside the border into regions row by row: a run goes on with the region before it where the two
/// meet no other. So a region has one place a column at the most. The number past the last region, or nothing for too
/// many.
std::optional<std::uint16_t> sweepRows(OpenField& field) {
    const std::int32_t border = field.mShape.mBorder;
    auto* const regions = field.mRegions.data();
    const auto* const areas = field.mAreas.data();
    const auto* const neighbours = field.mNeighbours.data();
    const auto* const columns = field.mColumns.data();
    // Whether the ground at `place` goes on from what is past its side `direction`, and of which region that is.
    const auto getJoined = [&](const std::uint32_t place, const std::size_t direction) {
        const std::uint32_t beside = neighbours[place][direction];
        return beside != sNone && areas[beside] == areas[place] ? regions[beside] : std::uint16_t{ 0 };
    };

    // Each sweep records the first region it meets in the previous row. Each region records
    // the first sweep that met it. A second distinct match in either direction breaks the join.
    std::vector<std::uint16_t> sweeps;
    std::vector<std::uint16_t> met(1);
    for (std::int32_t row = border; row < field.mShape.mRows - border; ++row) {
        sweeps.assign(1, 0);
        const std::uint32_t begin = columns[field.mShape.getColumn(border, row)];
        const std::uint32_t end = columns[field.mShape.getColumn(field.mShape.mAcross - border, row)];
        for (std::uint32_t place = begin; place < end; ++place) {
            if (areas[place] == 0) {
                continue;
            }
            std::uint16_t own = getJoined(place, 0);
            if (own == 0) {
                if (sweeps.size() == OpenField::sBorderRegion) {
                    return std::nullopt;
                }
                own = static_cast<std::uint16_t>(sweeps.size());
                sweeps.push_back(0);
            }
            if (const std::uint16_t before = getJoined(place, 3); before != 0) {
                std::uint16_t& first = sweeps[own];
                if (first == 0) {
                    first = before;
                    met[before] = met[before] == 0 ? own : sMany;
                } else if (first != before) {
                    first = sMany;
                }
            }
            regions[place] = own;
        }

        for (std::size_t i = 1; i < sweeps.size(); ++i) {
            const std::uint16_t before = sweeps[i];
            if (before != 0 && before != sMany && met[before] == i) {
                // Only a continued region can be met again on the next row.
                met[before] = 0;
                continue;
            }
            if (met.size() == OpenField::sBorderRegion) {
                return std::nullopt;
            }
            sweeps[i] = static_cast<std::uint16_t>(met.size());
            met.push_back(0);
        }
        for (std::uint32_t place = begin; place < end; ++place) {
            regions[place] = sweeps[regions[place]];
        }
    }
    return static_cast<std::uint16_t>(met.size());
}

/// A region of the sweeps, as the layers are made of them.
struct Piece {
    /// Columns with more than one floor, consecutive ones together.
    struct Run {
        std::size_t mBegin;
        std::size_t mEnd;
    };

    std::vector<Run> mRuns;

    /// Those beside it, each once.
    std::vector<std::uint16_t> mBeside;
    std::int32_t mGround = 0;
    std::uint8_t mArea = 0;
    std::uint16_t mLayer = 0;
    bool mReachesBorder = false;
};

void addOnce(std::vector<std::uint16_t>& regions, const std::uint16_t region) {
    if (std::ranges::find(regions, region) == regions.end()) {
        regions.push_back(region);
    }
}

std::vector<Piece> gatherPieces(OpenField& field, const std::uint16_t count) {
    const auto* const regions = field.mRegions.data();
    const auto* const areas = field.mAreas.data();
    const auto* const neighbours = field.mNeighbours.data();
    const auto* const columns = field.mColumns.data();
    std::vector<Piece> pieces(count);
    // Joining pieces can erase a boundary, but can never put one inside a piece.
    field.mEdges.assign(field.getCount(), 0);
    auto* const edges = field.mEdges.data();
    const FieldShape& shape = field.mShape;
    for (std::int32_t row = shape.mBorder; row < shape.mRows - shape.mBorder; ++row) {
        const std::size_t last = shape.getColumn(shape.mAcross - shape.mBorder, row);
        for (std::size_t column = shape.getColumn(shape.mBorder, row); column < last; ++column) {
            const std::uint32_t begin = columns[column];
            const std::uint32_t end = columns[column + 1];
            for (std::uint32_t place = begin; place < end; ++place) {
                const std::uint16_t region = regions[place];
                if (region == 0) {
                    continue;
                }
                Piece& piece = pieces[region];
                if (piece.mGround == 0) {
                    piece.mArea = areas[place];
                }
                ++piece.mGround;
                if (end - begin > 1) {
                    if (piece.mRuns.empty() || piece.mRuns.back().mEnd != column) {
                        piece.mRuns.push_back({ column, column + 1 });
                    } else {
                        ++piece.mRuns.back().mEnd;
                    }
                }
                for (const std::uint32_t beside : neighbours[place]) {
                    if (beside == sNone) {
                        edges[place] = OpenField::sCheckSides;
                        continue;
                    }
                    if (regions[beside] == region) {
                        continue;
                    }
                    edges[place] = OpenField::sCheckSides;
                    if (isBorder(regions[beside])) {
                        piece.mReachesBorder = true;
                    } else if (regions[beside] != 0) {
                        addOnce(piece.mBeside, regions[beside]);
                    }
                }
            }
        }
    }
    return pieces;
}

/// The layer of a region that is dropped.
constexpr std::uint16_t sDropped = 0xffff;

/// Drops each island with less than `groundLeast`, but for one that reaches the border: how large that is cannot be
/// told here. **An island is all that is joined, of whatever regions**: one of them that is small may be the way
/// between two that are not.
void dropIslands(std::vector<Piece>& pieces, const std::int32_t groundLeast) {
    std::vector<bool> isSeen(pieces.size());
    std::vector<std::uint16_t> island;
    for (std::size_t first = 1; first < pieces.size(); ++first) {
        if (isSeen[first]) {
            continue;
        }
        isSeen[first] = true;
        island.assign(1, static_cast<std::uint16_t>(first));
        std::int32_t ground = 0;
        bool reachesBorder = false;
        for (std::size_t at = 0; at < island.size(); ++at) {
            const Piece& piece = pieces[island[at]];
            ground += piece.mGround;
            reachesBorder |= piece.mReachesBorder;
            for (const std::uint16_t beside : piece.mBeside) {
                if (!isSeen[beside]) {
                    isSeen[beside] = true;
                    island.push_back(beside);
                }
            }
        }
        if (ground < groundLeast && !reachesBorder) {
            for (const std::uint16_t region : island) {
                pieces[region].mLayer = sDropped;
            }
        }
    }
}

/// Gives each region a layer: that of one beside it of its area, unless it lies over something of that layer. The last
/// layer.
std::uint16_t joinLayers(std::vector<Piece>& pieces, const std::size_t columns) {
    std::uint16_t last = 0;
    std::vector<std::uint16_t> joined;
    // Only the current layer can grow. Stamp its columns instead of comparing every pair of floors in a column.
    std::vector<std::uint16_t> occupied(columns);
    const auto mark = [&](const Piece& piece) {
        for (const auto& run : piece.mRuns) {
            std::fill_n(occupied.data() + run.mBegin, run.mEnd - run.mBegin, last);
        }
    };
    const auto overlaps = [&](const Piece& piece) {
        for (const auto& run : piece.mRuns) {
            auto* const end = occupied.data() + run.mEnd;
            if (std::find(occupied.data() + run.mBegin, end, last) != end) {
                return true;
            }
        }
        return false;
    };
    for (std::size_t first = 1; first < pieces.size(); ++first) {
        if (pieces[first].mLayer != 0) {
            continue;
        }
        pieces[first].mLayer = ++last;
        joined.assign(1, static_cast<std::uint16_t>(first));
        mark(pieces[first]);
        for (std::size_t at = 0; at < joined.size(); ++at) {
            const Piece& piece = pieces[joined[at]];
            for (const std::uint16_t beside : piece.mBeside) {
                Piece& other = pieces[beside];
                if (other.mLayer != 0 || other.mArea != piece.mArea || overlaps(other)) {
                    continue;
                }
                other.mLayer = last;
                joined.push_back(beside);
                mark(other);
            }
        }
    }
    return last;
}
} // namespace

bool cutRegions(OpenField& field, const RegionSettings& settings) {
    field.mRegions.assign(field.getCount(), 0);
    // Leave the border unassigned while sweeping so no interior region can continue from it.
    const std::optional<std::uint16_t> count = sweepRows(field);
    const std::int32_t border = field.mShape.mBorder;
    if (border > 0) {
        const std::int32_t across = field.mShape.mAcross;
        const std::int32_t rows = field.mShape.mRows;
        paintBorder(field, 0, border, 0, rows, 1);
        paintBorder(field, across - border, across, 0, rows, 2);
        paintBorder(field, 0, across, 0, border, 3);
        paintBorder(field, 0, across, rows - border, rows, 4);
    }
    if (!count.has_value()) {
        return false;
    }
    std::vector<Piece> pieces = gatherPieces(field, *count);
    dropIslands(pieces, settings.mGroundLeast);
    field.mLastRegion = joinLayers(pieces, field.mShape.getColumnCount());
    for (std::uint16_t& region : field.mRegions) {
        if (isInside(region)) {
            const std::uint16_t layer = pieces[region].mLayer;
            region = layer == sDropped ? std::uint16_t{ 0 } : layer;
        }
    }
    return true;
}
} // namespace Nav
