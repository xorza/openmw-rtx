#include "screenwait.hpp"

#include <chrono>

#include <components/threads/jobprogress.hpp>

#include "loadinglistener.hpp"

namespace Loading {
ScreenWait awaitOnScreen(Listener& listener, const ScreenWaitAsk& ask) {
    Threads::JobProgress progress = ask.mAwait(std::chrono::milliseconds::zero());
    if (progress.isDone()) {
        return ScreenWait::Done;
    }

    listener.setLabel(ask.mLabel);
    if (!ask.mNote.empty()) {
        listener.setNote(ask.mNote);
    }
    listener.setProgressRange(progress.mCount);

    constexpr std::chrono::milliseconds patience{ 8 };
    ScreenWait ended = ScreenWait::Done;
    while (true) {
        listener.setProgress(progress.mMade);
        if (progress.isDone()) {
            break;
        }
        // After the draw, which is what reads the window's close request.
        if (ask.mQuits()) {
            ended = ScreenWait::Quit;
            break;
        }
        progress = ask.mAwait(patience);
    }
    if (!ask.mNote.empty()) {
        listener.setNote({});
    }
    return ended;
}
} // namespace Loading
