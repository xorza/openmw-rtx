#include <array>
#include <cstddef>
#include <cstdint>

#include <gtest/gtest.h>

#include <components/rtx/mirror/cells/adoptionbacklog.hpp>

namespace Rtx
{
    namespace
    {
        /// What a band lacks as a frame's walk begins, what the ring adopts on it, and what the rule then allows.
        struct Frame
        {
            std::uint32_t mLacking;
            std::uint32_t mAdopted;
            std::uint32_t mAllowed;
        };

        /// **The backlog is what one cell a frame cannot have stood, and no more than the band lacks.** By hand:
        /// a whole band allows nought. Three cells enter at once: one is adopted on their frame, so two are
        /// allowed, then one, then none. A flight gaining two cells a frame falls one behind a frame, 1, 2, 3, and
        /// is level with what it lacks throughout. A frame the ring adopts nothing on, with a cell lacking, leaves
        /// the band one past what is allowed, on that frame and the next, 2 left of 1 and 1 of 0, until the band is
        /// whole. Cells that leave the band
        /// unadopted leave the backlog with them: five lacking of five allowed, the eye turns and two lack, two
        /// are the most allowed, less the frame's one.
        TEST(RtxAdoptionBacklogTest, theBacklogIsWhatOneCellAFrameCannotHaveStood)
        {
            constexpr std::array<Frame, 6> burst{ { { 0, 0, 0 }, { 3, 1, 2 }, { 2, 1, 1 }, { 1, 1, 0 }, { 0, 0, 0 },
                { 0, 0, 0 } } };
            constexpr std::array<Frame, 4> flight{ { { 2, 1, 1 }, { 3, 1, 2 }, { 4, 1, 3 }, { 5, 1, 4 } } };
            constexpr std::array<Frame, 4> idled{ { { 3, 1, 2 }, { 2, 0, 1 }, { 2, 1, 0 }, { 1, 1, 0 } } };
            constexpr std::array<Frame, 3> turned{ { { 6, 1, 5 }, { 2, 1, 1 }, { 1, 1, 0 } } };

            const auto run = [](const auto& frames, const std::uint32_t lackedPastAllowed) {
                AdoptionBacklog backlog;
                std::uint32_t past = 0;
                std::size_t number = 100;
                for (const Frame& frame : frames)
                {
                    backlog.open(number, frame.mLacking);
                    EXPECT_EQ(backlog.get(), frame.mAllowed) << "lacking " << frame.mLacking;
                    const std::uint32_t left = frame.mLacking - frame.mAdopted;
                    backlog.close(left);

                    // **A frame walked again is the same frame**: opened a second time, it gives no second adoption
                    // and counts nothing entered twice.
                    backlog.open(number, left);
                    EXPECT_EQ(backlog.get(), frame.mAllowed) << "lacking " << frame.mLacking << ", walked again";
                    backlog.close(left);
                    past += left > backlog.get() ? 1u : 0u;
                    ++number;
                }
                EXPECT_EQ(past, lackedPastAllowed);
            };
            {
                SCOPED_TRACE("a burst");
                run(burst, 0);
            }
            {
                SCOPED_TRACE("a flight");
                run(flight, 0);
            }
            {
                SCOPED_TRACE("a frame idled");
                run(idled, 2);
            }
            {
                SCOPED_TRACE("the eye turned");
                run(turned, 0);
            }
        }
    }
}
