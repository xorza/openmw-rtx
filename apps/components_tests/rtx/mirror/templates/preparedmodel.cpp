#include <initializer_list>
#include <utility>

#include <gtest/gtest.h>

#include <components/rtx/mirror/templates/preparedmodel.hpp>

namespace Rtx::Testing
{
    namespace
    {
        /// **A filled model keeps the room it fills at least half of, and shrinks the rest to what it holds; a spare
        /// keeps what the model left.** Hand-counted on the chains: a hundred reserved and a hundred held is kept;
        /// fifty in the same hundred is exactly half and kept; forty is less than half and shrinks to forty, which is
        /// what stops a model lent from holding the room of the largest model its spare ever held.
        TEST(RtxPreparedModelTest, aFilledModelKeepsItsRoomOnlyWhereItFillsHalfOfIt)
        {
            for (const auto& [held, kept] : { std::pair{ 100u, 100u }, std::pair{ 50u, 100u }, std::pair{ 40u, 40u } })
            {
                PreparedModel model;
                model.mChains.reserve(100);
                model.mChains.resize(held);
                ASSERT_EQ(model.mChains.capacity(), 100u) << "the room this starts from";
                model.trimSlack();
                EXPECT_EQ(model.mChains.size(), held) << "what it holds, kept";
                EXPECT_EQ(model.mChains.capacity(), kept) << held << " of a hundred";

                model.reuse();
                EXPECT_TRUE(model.mChains.empty());
                EXPECT_EQ(model.mChains.capacity(), kept) << "the spare keeps the room the trim left";
            }
        }
    }
}
