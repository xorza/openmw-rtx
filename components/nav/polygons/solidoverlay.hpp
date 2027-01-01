#pragma once

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

#include <components/common/bytes/bytebuffer.hpp>

#include "solidfield.hpp"

namespace Nav {
/// Appends whole columns in order. Only a second overlay on the same column can move spans already written.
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

    /// A sheet clear of every top can be appended without testing each span for a merge.
    bool tryCover(const SolidSpan span) {
        assert(mColumn == 0);
        assert(span.mLower >= 0);
        assert(span.mLower < span.mUpper);
        assert(span.mUpper <= SolidField::sHeightMost);
        if (mRaised != 0 || (!mFrom.mUpper.empty() && std::int32_t{ std::ranges::max(mFrom.mUpper) } >= span.mLower)) {
            return false;
        }
        assert(mFrom.getCount() + mFrom.mShape.getColumnCount() <= mField.getCount());
        const auto count = static_cast<std::uint32_t>(mFrom.mShape.getColumnCount());
        for (std::uint32_t column = 0; column < count; ++column) {
            const std::uint32_t begin = mFrom.mColumns[column];
            const std::uint32_t end = mFrom.mColumns[column + 1];
            mField.mColumns[column] = begin + column;
            if (end != begin) {
                std::copy_n(mFrom.mLower.data() + begin, end - begin, mField.mLower.data() + begin + column);
                std::copy_n(mFrom.mUpper.data() + begin, end - begin, mField.mUpper.data() + begin + column);
                std::copy_n(mFrom.mAreas.data() + begin, end - begin, mField.mAreas.data() + begin + column);
            }
            setSpan(end + column, span);
        }
        mColumn = count;
        mCount = mFrom.mColumns.back() + count;
        return true;
    }

    void appendColumn() {
        const std::uint32_t begin = startColumn();
        copySpans(begin, mFrom.mColumns[mColumn]);
    }

    /// Merge as the source passes so a span below an existing floor never displaces it.
    void appendColumn(SolidSpan span, const std::int32_t climb) {
        assert(span.mLower >= 0);
        assert(span.mLower < span.mUpper);
        assert(span.mUpper <= SolidField::sHeightMost);
        std::uint32_t place = startColumn();
        const std::uint32_t end = mFrom.mColumns[mColumn];
        while (place < end && mFrom.mUpper[place] + mRaised < span.mLower) {
            copySpan(place);
            ++place;
        }
        while (place < end && mFrom.mLower[place] + mRaised <= span.mUpper) {
            assert(mFrom.mUpper[place] + mRaised <= SolidField::sHeightMost);
            span.merge(
                static_cast<std::uint16_t>(mFrom.mLower[place] + mRaised),
                static_cast<std::uint16_t>(mFrom.mUpper[place] + mRaised), mFrom.mAreas[place], climb
            );
            ++place;
        }
        setSpan(mCount, span);
        ++mCount;
        copySpans(place, end);
    }

    void add(SolidSpan span, const std::int32_t climb) {
        assert(mColumn > 0);
        assert(span.mLower >= 0);
        assert(span.mLower < span.mUpper);
        assert(span.mUpper <= SolidField::sHeightMost);
        const std::uint32_t begin = mField.mColumns[mColumn - 1];
        std::uint32_t first = mCount;
        while (first > begin) {
            const std::int32_t upper = mField.mUpper[first - 1];
            if (upper < span.mLower) {
                break;
            }
            --first;
        }
        std::uint32_t last = first;
        while (last < mCount) {
            const std::int32_t lower = mField.mLower[last];
            if (lower > span.mUpper) {
                break;
            }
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
        setSpan(first, span);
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

    std::uint32_t startColumn() {
        assert(mColumn + 1 < mField.mColumns.size());
        mField.mColumns[mColumn] = mCount;
        return mFrom.mColumns[mColumn++];
    }

    void copySpan(const std::uint32_t place) {
        assert(mFrom.mUpper[place] + mRaised <= SolidField::sHeightMost);
        assert(mCount < mField.getCount());
        mField.mLower[mCount] = static_cast<std::uint16_t>(mFrom.mLower[place] + mRaised);
        mField.mUpper[mCount] = static_cast<std::uint16_t>(mFrom.mUpper[place] + mRaised);
        mField.mAreas[mCount] = mFrom.mAreas[place];
        ++mCount;
    }

    void copySpans(const std::uint32_t begin, const std::uint32_t end) {
        for (std::uint32_t place = begin; place < end; ++place) {
            copySpan(place);
        }
    }

    void setSpan(const std::uint32_t place, const SolidSpan& span) {
        assert(place < mField.getCount());
        mField.mLower[place] = static_cast<std::uint16_t>(span.mLower);
        mField.mUpper[place] = static_cast<std::uint16_t>(span.mUpper);
        mField.mAreas[place] = span.mArea;
    }

    template <class T>
    static void shift(
        std::vector<T, DefaultInitAllocator<T>>& values,
        const std::uint32_t to,
        const std::uint32_t from,
        const std::uint32_t count
    ) {
        std::memmove(values.data() + to, values.data() + from, count * sizeof(T));
    }
};
} // namespace Nav
