#include "sweep.hpp"

#include <cstdint>
#include <filesystem>
#include <format>
#include <iostream>
#include <sstream>
#include <string>
#include <system_error>

#include <gtest/gtest.h>

#include <components/testing/util.hpp>

namespace FailingDisk {
namespace {
/// More calls than any work here makes.
constexpr std::uint64_t sCallsMost = 1000;

/// The log's lines while this stands.
class LogHeard {
public:
    LogHeard()
        : mBefore(std::cout.rdbuf(mHeard.rdbuf())) {}

    ~LogHeard() { std::cout.rdbuf(mBefore); }

    LogHeard(const LogHeard&) = delete;
    LogHeard& operator=(const LogHeard&) = delete;

    std::string getText() const { return mHeard.str(); }

private:
    std::ostringstream mHeard;
    std::streambuf* mBefore;
};
} // namespace

std::uint64_t sweep(const Work& work) {
    std::uint64_t calls = 0;
    for (const FailsAfter after : { FailsAfter::Nothing, FailsAfter::Everything }) {
        for (const std::errc error : { std::errc::no_space_on_device, std::errc::io_error }) {
            bool failed = true;
            for (std::uint64_t at = 1; failed; ++at) {
                SCOPED_TRACE(
                    std::format(
                        "call {}{} fails: {}", at, after == FailsAfter::Everything ? " and each after it" : "",
                        std::make_error_code(error).message()
                    )
                );
                const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "swept";
                std::filesystem::remove_all(folder);
                std::filesystem::create_directories(folder);
                work.mBefore(folder);
                std::string heard;
                {
                    const LogHeard log;
                    const Fault fault(folder, at, error, after);
                    work.mDo(folder);
                    failed = fault.hasFailed();
                    heard = log.getText();
                }
                work.mAfter(folder, failed, heard);
                calls = at - 1;
                if (at == sCallsMost || testing::Test::HasFatalFailure()) {
                    ADD_FAILURE() << "the sweep ends at call " << at;
                    return calls;
                }
            }
        }
    }
    return calls;
}
} // namespace FailingDisk
