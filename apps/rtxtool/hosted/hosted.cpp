#include "hosted.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <ostream>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <apps/openmw/engine.hpp>
#include <apps/rtxtool/line/harnessfolder.hpp>
#include <apps/rtxtool/line/runfolder.hpp>
#include <apps/rtxtool/line/toolline.hpp>
#include <apps/rtxtool/model/benchrun.hpp>
#include <apps/rtxtool/model/stopdescription.hpp>
#include <components/crashcatcher/crashinstall.hpp>
#include <components/debug/debugging.hpp>
#include <components/fallback/fallback.hpp>
#include <components/fallback/validate.hpp>
#include <components/files/configurationmanager.hpp>
#include <components/files/multidircollection.hpp>
#include <components/settings/values.hpp>
#include <components/toutf8/toutf8.hpp>

#include "session.hpp"

namespace RtxTool
{
    namespace
    {
        /// Ends the hang watch as it goes, however the engine's loop ended — returned or thrown —
        /// since no frame is due after it.
        struct FramesEnd
        {
            ~FramesEnd() { Crash::setHangLimit(std::chrono::seconds(0)); }
            FramesEnd() = default;
            FramesEnd(const FramesEnd&) = delete;
            FramesEnd& operator=(const FramesEnd&) = delete;
        };

        /// Everything a hosted run writes into the settings before the engine reads them: the
        /// window it is presented in, and the cells' preloading and the physics' threads where the run asks for the
        /// game's own.
        ///
        /// These are settings and not a second command line, because both binaries have to reach one engine
        /// configured one way. What the trace and the mirror are configured by travels in the `RunSetup`
        /// (`SessionRequest::mSetup`) and never through the registry, which is the player's. **The one place a
        /// hosted run writes the registry.**
        void applyHostedSettings(const HostedRun& run)
        {
            run.mWindow.writeSettings();
            Settings::groundcover().mEnabled.set(run.mAsks.mGroundcover);
            if (const std::optional<HostAsks::MenuBounces>& bounces = run.mAsks.mMenuBounces)
            {
                Settings::rtx().mIndirectLighting.set(bounces->mIndirectLighting);
                Settings::rtx().mBounceRays.set(bounces->mBounceRays);
            }
            if (run.mPreload.has_value())
                run.mPreload->writeSettings();

            // Physics on the frame's own thread, so a run is the same run twice: a physics worker refreshes the
            // AI's line-of-sight cache after each step (`PhysicsTaskScheduler::refreshLOSCache`) while the AI
            // reads it, and whether a refresh landed before a read is the worker's timing, which sends an actor
            // that saw or did not see its target elsewhere.
            Settings::physics().mAsyncNumThreads.set(run.mPhysicsThreads.value_or(0));
        }

        /// **The shipped file's names for the content's companion maps**, which
        /// `MWRender::Renderer::prepareResources` reads from the registry: two machines that differ
        /// only in their `settings.cfg` then bench one scene. Whether to look for the maps is not
        /// the registry's under the ray tracer (`RtxRenderer::setAutoMaps`).
        void applyShippedMapNames(const ShippedDefaults& shipped)
        {
            Settings::ShadersCategory& shaders = Settings::shaders();
            shaders.mNormalMapPattern.set(shipped.get(shaders.mNormalMapPattern));
            shaders.mNormalHeightMapPattern.set(shipped.get(shaders.mNormalHeightMapPattern));
            shaders.mSpecularMapPattern.set(shipped.get(shaders.mSpecularMapPattern));
        }

        /// What the line asks of the process itself. Throws where the system would not take the process off huge
        /// pages it was asked to run without.
        void askOfProcess(const HostAsks& asks)
        {
            if (asks.mHugePages == TransparentHugePages::Off && !Platform::Process::refuseTransparentHugePages())
                throw std::runtime_error(
                    "--transparent-huge-pages=off: the system would not take the process off them");
            if (asks.mHangLimit.has_value())
                Crash::setHangLimit(*asks.mHangLimit);
        }

        /// A run that failed before the engine ran it: no place, no report, no picture.
        SessionResult failedBeforeItRan()
        {
            SessionResult result;
            result.mExitStatus = ExitStatus::Failed;
            return result;
        }
    }

    SessionResult runHosted(const Command& command, HostedRun run)
    {
        const ToolLine& line = command.mLine;
        const ToolLine::Game& game = line.mGame;
        Files::ConfigurationManager& config = command.mConfig;
        const std::filesystem::path& resources = line.mResources;
        SessionRequest& request = run.mRequest;

        std::ostream& out = Debug::getRawStdout();

        const std::vector<std::string>& content = game.mContent;
        if (content.empty())
        {
            out << "no content file given: name one with --content, or point openmw.cfg at an "
                   "installation.\n";
            return failedBeforeItRan();
        }

        askOfProcess(run.mAsks);
        applyHostedSettings(run);
        for (const std::filesystem::path& folder : run.mFolders)
            std::filesystem::create_directories(folder);
        request.mSaves = ownSavesFolder(command.mOwnDirectory);
        if (!request.mPlayed)
            applyShippedMapNames(command.mShipped);

        // **Whether the run was meant to end on its own**, which is what says an empty report is a
        // failure. A window somebody closes has finished no stop and owes no numbers.
        const Flies* const flies = std::get_if<Flies>(&request.mPurpose);
        const bool scheduled = flies != nullptr && flies->mQuitAtEnd;

        // Taken before the request is handed to the session that owns it from here on.
        const bool played = request.mPlayed;

        const std::uint32_t seed = request.mRandomSeed;

        // **Built before the engine and read after it.** A run that ends its last stop and a window
        // somebody closes both have to be reported, and only the first ever reaches `finish` — so
        // what the run came to is asked for once the engine has gone, off what the run noted on
        // every frame it still had a world to note it from.
        Session session(std::move(request));

        {
            OMW::Engine engine(config);

            // **No frame is due once the engine's loop is over**, as `wrapApplication` says of the
            // game's end: what a verb does after it — comparing pictures, judging the noise,
            // encoding a film for minutes — draws nothing, and a 4K film's encoding was reported as
            // a hang. After the engine, so it ends before the engine's own teardown does.
            const FramesEnd framesEnd;
            engine.setRecastMaxLogLevel(Debug::getRecastMaxLogLevel());

            engine.setEncoding(ToUTF8::calculateEncoding(game.mEncoding));
            engine.setResourceDir(resources);

            Files::PathContainer dataDirs = game.mData;
            if (!game.mDataLocal.empty())
                dataDirs.push_back(game.mDataLocal);

            // The keys exist where somebody plays the run (`VerbPolicy::mPlayed`), not wherever there is a
            // window: a bench shows one, and a key pressed there moved the clock, hour or weather under a
            // measurement that recorded none of it. A played run answers the brackets, comma, full stop, slash
            // and page keys with the weather and the clock through Lua scripts under the harness's own data
            // directory, Home and End through the session; the played game names neither.
            if (played)
                dataDirs.push_back(keysDirectory());

            engine.setDataDirs(std::move(dataDirs));

            for (const std::string& archive : game.mFallbackArchives)
                engine.addArchive(archive);

            // **The same first file and the same refusal of a repeat as `apps/openmw/main.cpp`.** A
            // content list read here and there by different rules is two installations described as
            // one, which is the drift this whole path exists to remove. A copy, and named as one:
            // the rule lives in an upstream file this fork does not edit.
            engine.addContentFile("builtin.omwscripts");
            if (played)
                engine.addContentFile("rtxtool.omwscripts");
            std::set<std::string_view> once{ "builtin.omwscripts" };
            for (const std::string& file : content)
            {
                if (!once.insert(file).second)
                {
                    out << "content file specified more than once: " << file << '\n';
                    return failedBeforeItRan();
                }

                engine.addContentFile(file);
            }

            for (const std::string& file : game.mGroundcover)
                engine.addGroundcoverFile(file);

            Fallback::Map::init(game.mFallback.mMap);

            // **Straight into the world, with no character generation.** `setSkipMenu(true, false)`
            // reaches `StateManager::newGame(true)`, which is the bypass a session wants: a stop says
            // where it stands, and standing anywhere at all is the only thing the start has to do.
            engine.setSkipMenu(true, false);
            engine.setSaveGameFile(line.mPlaces.mSave.u8string());
            engine.setRandomSeed(seed);

            // No sound, and no mouse where nobody plays: an open audio device measures the mixer too, and a
            // grabbed pointer in an unplayed run has to be got back. A played one looks around as the game does,
            // as ungrabbed it went without relative mode and turned the camera by warps, which Wayland lets no
            // window make.
            engine.setSoundUsage(false);
            engine.setGrabMouse(played);

            // The session is the host: it makes the renderer, states the step and runs the
            // schedule, so the engine starts no renderer of its own and never sees the run.
            engine.setHost(session);

            engine.go();
            session.endedEarly();
        }

        SessionResult result = session.conclude();

        out << result.mReport;

        // **Where it was left, so a session that ended somewhere worth keeping did not lose it.**
        if (played && result.mLeft.has_value())
            out << describeStanding(*result.mLeft);

        // **A run that reached no stop is a failure and not an empty report.** A cell that could
        // not be loaded and a save that would not open both end here, and each of them is a command
        // that did not do what it was asked. A window somebody closed is not one of them.
        if (scheduled && result.mPlaces.empty())
        {
            out << "\nnothing was measured: the run ended before a stop finished\n";
            result.mExitStatus = worseOf(result.mExitStatus, ExitStatus::Failed);
        }

        return result;
    }
}
