#include "copyspans.hpp"

#include <cassert>
#include <cstddef>

#include <RecastAlloc.h>

namespace Nav {
bool copySpans(const rcHeightfield& from, const std::int32_t raised, rcHeightfield& to) {
    assert(raised >= 0);
    assert(to.pools == nullptr);
    assert(from.width == to.width);
    assert(from.height == to.height);

    std::int32_t used = RC_SPANS_PER_POOL;
    const std::ptrdiff_t columns = static_cast<std::ptrdiff_t>(from.width) * from.height;
    for (std::ptrdiff_t column = 0; column < columns; ++column) {
        rcSpan** end = &to.spans[column];
        for (const rcSpan* span = from.spans[column]; span != nullptr; span = span->next) {
            const std::uint16_t lower = clampToField(static_cast<std::int32_t>(span->smin) + raised);
            const std::uint16_t upper = clampToField(static_cast<std::int32_t>(span->smax) + raised);
            if (lower >= upper) {
                break;
            }
            if (used == RC_SPANS_PER_POOL) {
                auto* const pool = static_cast<rcSpanPool*>(rcAlloc(sizeof(rcSpanPool), RC_ALLOC_PERM));
                if (pool == nullptr) {
                    return false;
                }
                pool->next = to.pools;
                to.pools = pool;
                used = 0;
            }
            rcSpan& copy = to.pools->items[used++];
            copy.smin = lower;
            copy.smax = upper;
            copy.area = span->area;
            copy.next = nullptr;
            *end = &copy;
            end = &copy.next;
        }
    }

    // The rest of the last pool is for the spans to come.
    for (std::int32_t free = RC_SPANS_PER_POOL - 1; free >= used; --free) {
        to.pools->items[free].next = to.freelist;
        to.freelist = &to.pools->items[free];
    }
    return true;
}
} // namespace Nav
