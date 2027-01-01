#pragma once

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

#include "solidfield.hpp"

namespace Nav {
/// Adds spans to an existing field in column order. Only the last column can move, and a span above its
/// top (the usual case for water) moves nothing.
class SolidOverlay {
public:
    SolidOverlay(
        const SolidField& from,
        const FieldShape& shape,
        const std::int32_t raised,
        const std::size_t spansMost
    )
        : mFrom(from)
        , mRaised(raised) {
        assert(from.mShape.mRows == shape.mRows);
        assert(from.mShape.mAcross == shape.mAcross);
        assert(raised >= 0);
        assert(from.getCount() <= spansMost);
        mField.mShape = shape;
        mField.mColumns.resize(shape.getColumnCount() + 1);
        mField.resizeSpans(spansMost);
    }

    void appendColumn() {
        assert(mColumn + 1 < mField.mColumns.size());
        mField.mColumns[mColumn] = mCount;
        const std::uint32_t end = mFrom.mColumns[mColumn + 1];
        for (std::uint32_t place = mFrom.mColumns[mColumn]; place < end; ++place) {
            assert(mFrom.mUpper[place] + mRaised <= SolidField::sHeightMost);
            assert(mCount < mField.getCount());
            mField.mLower[mCount] = static_cast<std::uint16_t>(mFrom.mLower[place] + mRaised);
            mField.mUpper[mCount] = static_cast<std::uint16_t>(mFrom.mUpper[place] + mRaised);
            mField.mAreas[mCount] = mFrom.mAreas[place];
            ++mCount;
        }
        ++mColumn;
    }

    void add(SolidSpan span, const std::int32_t climb) {
        assert(mColumn > 0);
        assert(span.mLower >= 0);
        assert(span.mLower < span.mUpper);
        assert(span.mUpper <= SolidField::sHeightMost);
        const std::uint32_t begin = mField.mColumns[mColumn - 1];
        std::uint32_t first = mCount;
        while (first > begin && std::cmp_greater_equal(mField.mUpper[first - 1], span.mLower)) {
            --first;
        }
        std::uint32_t last = first;
        while (last < mCount && std::cmp_less_equal(mField.mLower[last], span.mUpper)) {
            span.merge(mField.mLower[last], mField.mUpper[last], mField.mAreas[last], climb);
            ++last;
        }

        const std::uint32_t above = mCount - last;
        assert(first + above < mField.getCount());
        if (above != 0 && first + 1 != last) {
            shift(mField.mLower, first + 1, last, above);
            shift(mField.mUpper, first + 1, last, above);
            shift(mField.mAreas, first + 1, last, above);
        }
        mCount = first + 1 + above;
        mField.mLower[first] = static_cast<std::uint16_t>(span.mLower);
        mField.mUpper[first] = static_cast<std::uint16_t>(span.mUpper);
        mField.mAreas[first] = span.mArea;
    }

    SolidField finish() && {
        assert(mColumn + 1 == mField.mColumns.size());
        mField.mColumns.back() = mCount;
        mField.resizeSpans(mCount);
        return std::move(mField);
    }

private:
    const SolidField& mFrom;
    std::int32_t mRaised;
    SolidField mField;
    std::size_t mColumn = 0;
    std::uint32_t mCount = 0;

    template <class T>
    static void shift(
        std::vector<T>& values,
        const std::uint32_t to,
        const std::uint32_t from,
        const std::uint32_t count
    ) {
        std::memmove(values.data() + to, values.data() + from, count * sizeof(T));
    }
};
} // namespace Nav
