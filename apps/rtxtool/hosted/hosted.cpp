#include "hosted.hpp"

#include <ostream>
#include <utility>
#include <variant>

#include <apps/rtxtool/model/benchrun.hpp>
#include <apps/rtxtool/model/stopdescription.hpp>
#include <components/startup/logging.hpp>

#include "hostedgame.hpp"
#include "navrun.hpp"
#include "session.hpp"

namespace RtxTool {
SessionResult runHosted(const Command& command, HostedRun run) {
    prepareHost(command, run);

    SessionRequest& request = run.mRequest;

    // **Whether the run was meant to end on its own**, which is what says an empty report is a
    // failure. A window somebody closes has finished no stop and owes no numbers.
    const Flies* const flies = std::get_if<Flies>(&request.mPurpose);
    const bool scheduled = flies != nullptr && flies->mQuitAtEnd;

    // **Built before the engine and read after it.** A run that ends its last stop and a window
    // somebody closes both have to be reported, and only the first ever reaches `finish` — so
    // what the run came to is asked for once the engine has gone, off what the run noted on
    // every frame it still had a world to note it from.
    Session session(command.mThreads, command.mDisk, command.mGameDisk, command.mBoard, std::move(request));

    {
        HostedGame game(command, session.getRequest());
        game.go(session);
        session.endedEarly();
    }

    SessionResult result = session.conclude();

    std::ostream& out = Startup::getRawStdout();
    out << result.mReport;

    // **Where it was left, so a session that ended somewhere worth keeping did not lose it.**
    if (session.getRequest().mPlayed && result.mLeft.has_value()) {
        out << describeStanding(*result.mLeft);
    }

    // **A run that reached no stop is a failure and not an empty report.** A cell that could
    // not be loaded and a save that would not open both end here, and each of them is a command
    // that did not do what it was asked. A window somebody closed is not one of them.
    if (scheduled && result.mPlaces.empty()) {
        out << "\nnothing was measured: the run ended before a stop finished\n";
        result.mExitStatus = worseOf(result.mExitStatus, ExitStatus::Failed);
    }

    return result;
}

NavResult runNav(const Command& command, NavPlan plan) {
    prepareHost(command, plan.mRun);
    NavRun run(command.mThreads, command.mDisk, plan.mRun.mRequest, std::move(plan.mAsk));
    {
        HostedGame game(command, plan.mRun.mRequest);
        game.go(run);
    }
    return NavResult{ .mDone = run.isDone(),
        .mAsked = run.getRecord(),
        .mWalks = run.getWalks(),
        .mTiles = run.takeTiles(),
        .mQuestions = run.getQuestions(),
        .mBuild = run.getBuild() };
}
} // namespace RtxTool
