#pragma once

#include <stdexcept>
#include <string>
#include <string_view>

#include "crashnote.hpp"

namespace Crash {
/// **`what`, and what the throwing thread's crash note said**: `what, while <note>`. The note
/// unwinds with the stack before the error is shown, and a thrown error leaves no dump, so the
/// message is the one place that keeps it. `what` alone where the thread noted nothing, or where
/// `what` ends with the note already: an error raised again as another.
inline std::string withNote(std::string_view what) {
    std::string message(what);
    const std::string_view note = Crash::ownNote();
    if (note.empty()) {
        return message;
    }

    const std::string noted = ", while " + std::string(note);
    if (!message.ends_with(noted)) {
        message += noted;
    }
    return message;
}

/// What the configuration or the installation supplied, and the program cannot run with: a
/// command line, a setting, a shader file, a file the harness reads. All or nothing, so it ends
/// the run where it is met, and the one menu that can take a mistyped setting back catches it.
/// Content is not this: a mesh a mod shipped past what one block holds is refused item by item
/// and the frame goes on, so a reader of content answers with a `Result` and the code that
/// decides what becomes of it reports the refusal (`Refusals`).
class InputError : public std::runtime_error {
public:
    explicit InputError(std::string_view what)
        : std::runtime_error(withNote(what)) {}
};

/// The value `spelling` names in `names`, a `NamedEnum`, or an `InputError` that lists every
/// spelling `names` takes.
///
/// @param what the noun the message calls this, as "an upscale mode".
template <class Names>
auto require(const Names& names, const std::string_view spelling, const std::string_view what) {
    if (const auto value = names.named(spelling)) {
        return *value;
    }

    throw InputError('"' + std::string(spelling) + "\" is not " + std::string(what) + ": " + names.list());
}
} // namespace Crash
