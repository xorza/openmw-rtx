#include <array>
#include <optional>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include <apps/rtxtool/model/premises.hpp>
#include <components/platform/process.hpp>

namespace RtxTool
{
    namespace
    {
        /// **The header names who carried the run's picture**: the console, a remote session, whose figures are not
        /// ones to quote, or that the system did not say, on the report's first line and in the record.
        TEST(RtxPremisesTest, theHeaderNamesTheSession)
        {
            using Platform::Process::DesktopSession;
            struct Case
            {
                std::optional<DesktopSession> mSession;
                std::string_view mReport;
                std::string_view mJson;
            };
            constexpr std::array cases{
                Case{ std::nullopt, "\nrun  a release build, layers off, session not said, not measured\n",
                    R"("hugePageShare": null, "session": null, )" },
                Case{ DesktopSession::Console, "\nrun  a release build, layers off, session console, not measured\n",
                    R"("hugePageShare": null, "session": "console", )" },
                Case{ DesktopSession::Remote,
                    "\nrun  a release build, layers off, session remote, not one to quote, not measured\n",
                    R"("hugePageShare": null, "session": "remote", )" },
            };
            for (const Case& expected : cases)
            {
                SCOPED_TRACE(expected.mJson);
                BenchHeader header;
                header.mSession = expected.mSession;
                EXPECT_TRUE(describeHeader(header).starts_with(expected.mReport)) << describeHeader(header);
                EXPECT_NE(recordHeaderLine(header).find(expected.mJson), std::string::npos) << recordHeaderLine(header);
            }
        }
    }
}
