#include <string>

#include <gtest/gtest.h>

#include <apps/rtxtool/model/longestkept.hpp>

namespace RtxTool
{
    namespace
    {
        struct Timed
        {
            double mMs = 0.0;
            char mName = '-';

            double getFrameMs() const { return mMs; }
        };

        /// **The longest three stand longest first**, a frame no longer than the least kept let in nowhere once three
        /// stand, one longer in its place, and of two alike the earlier first.
        TEST(RtxLongestKeptTest, theLongestStandLongestFirst)
        {
            LongestKept<Timed, 3> kept;
            const auto names = [&] {
                std::string named;
                for (const Timed& frame : kept.get())
                    named += frame.mName;
                return named;
            };
            EXPECT_EQ(names(), "");
            EXPECT_TRUE(kept.keeps(0.0)) << "anything while there is room";

            kept.offer({ .mMs = 5.0, .mName = 'a' });
            kept.offer({ .mMs = 9.0, .mName = 'b' });
            EXPECT_EQ(names(), "ba");
            kept.offer({ .mMs = 5.0, .mName = 'c' });
            EXPECT_EQ(names(), "bac") << "as long as a, and behind it";

            EXPECT_FALSE(kept.keeps(5.0));
            kept.offer({ .mMs = 5.0, .mName = 'd' });
            EXPECT_EQ(names(), "bac");
            EXPECT_TRUE(kept.keeps(5.5));
            kept.offer({ .mMs = 5.5, .mName = 'e' });
            EXPECT_EQ(names(), "bea") << "the least let go of";
            kept.offer({ .mMs = 11.0, .mName = 'f' });
            EXPECT_EQ(names(), "fbe");
        }
    }
}
