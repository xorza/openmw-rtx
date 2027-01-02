#include <cstdint>
#include <cstring>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include <intrin.h>

#include <components/platform/windows.hpp>

#include "crashtestssystem.hpp"

namespace CrashTests {
namespace {
struct Base {
    Base() { call(); }

    virtual ~Base() = default;

    // Out of line, so the call the constructor makes is a virtual one the compiler cannot
    // resolve to the pure function and refuse.
    __declspec(noinline) void call() { pure(); }

    virtual void pure() = 0;
};

struct Derived : Base {
    void pure() override {}
};
} // namespace

Raised raisedOnThisSystem() {
    return Raised{
        .mFault = { "EXCEPTION_ACCESS_VIOLATION reading 0x10" },
        .mOverflow = { "EXCEPTION_STACK_OVERFLOW" },
        .mIllegal = { "EXCEPTION_ILLEGAL_INSTRUCTION" },
        .mStackScanned = true,
    };
}

void addModesOfThisSystem(std::vector<Mode>& into, std::string_view crashed) {
    into.push_back({ "abort", "Crash: abort()", {}, {}, true, crashed });
    into.push_back({ "pure-call", "Crash: a pure virtual function was called", {}, {}, true, crashed });
    into.push_back(
        { "invalid-parameter", "Crash: the C runtime was given an invalid parameter", {}, {}, true, crashed }
    );

    // **An end from outside, which no handler sees** and which leaves no report: the monitor says under its last line
    // what the vitals were. With the code an application that throws ends with.
    into.push_back(
        { .mName = "killed",
            .mHeadline = "",
            .mRaised = {},
            .mFollows = "In the last minute: crash-tests left 2 GiB to 90 MiB",
            .mReports = false,
            .mThrows = true }
    );

    // **A fail-fast ends the process past every filter inside it**, and WER hands it to the
    // module the catcher listed, which asks the monitor for the dump: raised as the code
    // `__fastfail` raises, on the thread that called it.
    into.push_back({ "fast-fail", "Crash: ", { "STATUS_STACK_BUFFER_OVERRUN" }, {}, true, crashed });
}

void prepareModeOfThisSystem(std::string_view mode) {
    // The error mode a shell like Git Bash hands its children, under which WER calls no module:
    // the fail-fast's dump then also proves the catcher clears it.
    if (mode == "fast-fail") {
        SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    }
}

std::optional<std::string> checkModeOfThisSystem(std::string_view, const std::filesystem::path&) {
    return std::nullopt;
}

std::optional<std::int32_t> runModeOfThisSystem(std::string_view mode) {
    if (mode == "pure-call") {
        Derived derived;
        return 0;
    }
    if (mode == "killed") {
        TerminateProcess(GetCurrentProcess(), 1);
    }
    if (mode == "fast-fail") {
        // `FAST_FAIL_FATAL_APP_EXIT`, as `abort` asks it where the C runtime fails fast.
        __fastfail(7);
    }
    if (mode == "invalid-parameter") {
        char into[1];
        strcpy_s(into, sizeof(into), "longer than one");
        return 0;
    }
    return std::nullopt;
}

std::string_view nullDevice() {
    return "NUL";
}

void illegalInstruction() {
    __ud2();
}
} // namespace CrashTests
