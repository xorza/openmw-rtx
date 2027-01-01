#include <cstddef>
#include <format>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <components/loadinglistener/asynclistener.hpp>
#include <components/loadinglistener/loadinglistener.hpp>

namespace Loading {
namespace {
struct Screen final : Listener {
    std::vector<std::string> mTold;

    void setLabel(const std::string_view label, bool /*important*/) override { mTold.emplace_back(label); }

    void startItem(const std::string_view name, const std::size_t range) override {
        mTold.push_back(std::format("{} of {}", name, range));
    }

    void setProgress(const std::size_t value) override { mTold.push_back(std::format("at {}", value)); }
};

/// What was reported before there was a screen is told to the first, in order and once; of a run of places only the
/// last, and of an item that has ended none.
TEST(AsyncListenerTest, aScreenHearsWhatWasReportedBeforeIt) {
    AsyncListener reports;
    reports.setLabel("reading", false);
    reports.startItem("one", 10);
    reports.setProgress(7);
    reports.startItem("two", 20);
    reports.setProgress(3);
    reports.setProgress(4);

    Screen screen;
    reports.update(screen);
    EXPECT_EQ(screen.mTold, (std::vector<std::string>{ "reading", "one of 10", "two of 20", "at 4" }));

    Screen another;
    reports.update(another);
    EXPECT_EQ(another.mTold, std::vector<std::string>{});
    reports.setProgress(5);
    reports.update(another);
    EXPECT_EQ(another.mTold, std::vector<std::string>{ "at 5" });
}
} // namespace
} // namespace Loading
