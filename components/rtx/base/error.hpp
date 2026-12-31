#pragma once

#include <stdexcept>
#include <string_view>

#include <components/crashcatcher/notes/inputerror.hpp>

namespace Rtx {
// **Three failures and no common base**, nor one with `Crash::InputError`, so a catch of one never takes another. A
// contract this code broke is none of them: it is an assert, or `Crash::contract` where release must not go on.

/// This machine cannot run the backend — so a test suite can skip on a machine with no driver
/// and fail on a fault, where one type for both is a whole GPU suite reporting success after it
/// ran nothing. Thrown only where the code asked what this machine can do and was told no.
class Unsupported : public std::runtime_error {
public:
    explicit Unsupported(std::string_view what)
        : std::runtime_error(Crash::withNote(what)) {}
};

/// The upscaler the player chose by name cannot run on this machine: its runtime, its driver or
/// its card refused it. Apart from `Unsupported`, which says the machine cannot ray trace at all,
/// so an `auto` choice falls back from this alone and a start that fails on it says which choice
/// to change.
class UpscalerRefused : public std::runtime_error {
public:
    explicit UpscalerRefused(std::string_view what)
        : std::runtime_error(Crash::withNote(what)) {}
};

/// The device or its driver refused while the renderer ran: a call that failed, memory it had
/// no room for, a list that never settled. A lost device and a wait that never ended are not
/// raised: the backend ends the process as a crash where it finds them, so the report shows
/// the call that found them.
class DeviceError : public std::runtime_error {
public:
    explicit DeviceError(std::string_view what)
        : std::runtime_error(Crash::withNote(what)) {}
};
} // namespace Rtx
