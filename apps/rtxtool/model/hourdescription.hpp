#pragma once

#include <cstdint>
#include <string>

namespace RtxTool
{
    /// An hour of Morrowind's day as a person reads it, on a twenty-four hour clock.
    ///
    /// **One spelling, because four places print one.** A bench row, a view listing, the block a
    /// window prints and its title all name the hour a frame stood at, and a row that spelled it
    /// differently would be a row nobody could search for.
    std::string describeHour(float hour);

    /// The minute of the day `hour` is nearest to, in `[0, 1440)`: the one `describeHour` spells,
    /// for the title, which writes it without a string.
    std::int32_t minuteOfDay(float hour);
}
