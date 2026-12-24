#include "premises.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <apps/openmw/mwrender/rtx/mirrorknobs.hpp>
#include <apps/openmw/mwrender/rtx/rtxbackend.hpp>
#include <apps/openmw/mwrender/rtx/rtxrun.hpp>
#include <apps/rtxtool/instruments/jsontext.hpp>
#include <components/files/conversion.hpp>
#include <components/platform/process.hpp>
#include <components/rtx/common/holdtier.hpp>
#include <components/rtx/common/namedenum.hpp>
#include <components/rtx/frame/exposurerule.hpp>
#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtx/frame/surfaceview.hpp>
#include <components/rtx/frame/upscale.hpp>
#include <components/rtx/renderer/renderer.hpp>
#include <components/rtx/renderer/rendereroptions.hpp>

#include "heapdescription.hpp"

namespace RtxTool
{
    namespace
    {
        constexpr Rtx::NamedEnum sSessionNames{ std::array{
            std::pair{ Platform::Process::DesktopSession::Console, std::string_view("console") },
            std::pair{ Platform::Process::DesktopSession::Remote, std::string_view("remote") },
        } };

        constexpr Rtx::NamedEnum sUseNames{ std::array{
            std::pair{ FrameUse::Looked, std::string_view("looked") },
            std::pair{ FrameUse::Filmed, std::string_view("filmed") },
            std::pair{ FrameUse::Timed, std::string_view("timed") },
        } };

        /// The tiers a change of cells may hold the session until (`MWRender::RunSetup::mStandsAtChange`).
        constexpr Rtx::NamedEnum sStandNames{ std::array{
            std::pair{ Rtx::HoldTier::Forced, std::string_view("forced") },
            std::pair{ Rtx::HoldTier::Near, std::string_view("near") },
            std::pair{ Rtx::HoldTier::Shown, std::string_view("shown") },
        } };

        constexpr std::string_view onOrOff(const bool on)
        {
            return on ? "on" : "off";
        }

        std::string pairOf(const std::int64_t first, const std::int64_t second)
        {
            return std::format("[{}, {}]", first, second);
        }

        /// The premises as they are gathered. **Each settings struct is bound whole**, so a field added to one does not
        /// compile here until it has a place; a field another premise says is named, with a word on which.
        class Gathered
        {
        public:
            /// What no switch is about, where the report says it as `shown`.
            void run(const std::string_view key, std::string json, std::string shown = {})
            {
                add(key, std::move(json), std::move(shown), PremiseScope::Run);
            }

            /// What the line decides.
            void line(const std::string_view key, std::string json, std::string shown = {})
            {
                add(key, std::move(json), std::move(shown), PremiseScope::Switchable);
            }

            /// What the line turns on or off, which the report says as `name on` or `name off`.
            void toggle(const std::string_view key, const std::string_view name, const bool on)
            {
                line(key, std::format("{}", on), std::format("{} {}", name, onOrOff(on)));
            }

            std::vector<Premise> take() { return std::move(mPremises); }

        private:
            void add(const std::string_view key, std::string json, std::string shown, const PremiseScope scope)
            {
                mPremises.push_back(
                    Premise{ .mKey = key, .mValueJson = std::move(json), .mShown = std::move(shown), .mScope = scope });
            }

            std::vector<Premise> mPremises;
        };

        std::string describeSession(const std::optional<Platform::Process::DesktopSession>& session)
        {
            if (!session.has_value())
                return "session not said";
            return std::format("session {}{}", sSessionNames.name(*session),
                *session == Platform::Process::DesktopSession::Remote ? ", not one to quote" : "");
        }

        std::string_view describeUse(const FrameUse use)
        {
            switch (use)
            {
                case FrameUse::Looked:
                    return "not measured";
                case FrameUse::Filmed:
                    return "filmed, not measured";
                case FrameUse::Timed:
                    return "measured";
            }
            return "not measured";
        }

        std::string describeExposure(const Rtx::ExposureRule& exposure)
        {
            if (const Rtx::FixedExposure* fixed = std::get_if<Rtx::FixedExposure>(&exposure))
                return std::format("exposure fixed at {:.3f}", fixed->mScale);
            return std::holds_alternative<Rtx::HeldExposure>(exposure) ? "exposure held" : "exposure adapted";
        }

        /// The rule as one word, or the scale a fixed one states.
        std::string exposureAsJson(const Rtx::ExposureRule& exposure)
        {
            if (const Rtx::FixedExposure* fixed = std::get_if<Rtx::FixedExposure>(&exposure))
                return jsonNumber(fixed->mScale, 4);
            return jsonString(std::holds_alternative<Rtx::HeldExposure>(exposure) ? "held" : "adapted");
        }

        std::string_view describeSettled(const std::optional<bool>& settled)
        {
            if (!settled.has_value())
                return "as the step says";
            return *settled ? "settled" : "streamed";
        }

        void gather(const RunIdentity& identity, Gathered& into)
        {
            const auto& [build, device, shaders, digest, census, content] = identity;
            into.run("build", jsonString(build), build);
            into.run("device", jsonString(device), device);
            into.line("shaders", jsonString(shaders),
                shaders.empty() ? std::string() : std::format("shader set {} {:016x}", shaders, digest));
            into.line("shadersDigest", std::format("\"{:016x}\"", digest));
            into.run("census", std::format("{}", census));

            std::string files = "[";
            for (const std::string& file : content)
                files += std::format("{}{}", files.size() == 1 ? "" : ", ", jsonString(file));
            // Counted in the report, since a mod list is hundreds of names, and named in the record.
            into.run("content", files + ']',
                content.empty() ? std::string()
                                : std::format("{} content file{}", content.size(), content.size() == 1 ? "" : "s"));
        }

        void gather(const Rtx::Reconstruction& resolved, Gathered& into)
        {
            const auto& [filter, upscale, jitter, phases, levelBias, noise, sampling, filters, softEdgeDither]
                = resolved;
            const auto& [shadowFloor, lampCandidates, indirect, bounceRays, relief, waterInterleave] = sampling;
            const auto& [antilag, historyFix, dualMotion, antiFirefly, lampMotion, history, layerHistory] = filters;
            into.line("upscale", jsonString(Rtx::sUpscaleNames.name(upscale)),
                std::format("upscale {}", Rtx::sUpscaleNames.name(upscale)));
            into.line("lightFilter", jsonString(Rtx::sLightFilterNames.name(filter)),
                std::format("filter {}", Rtx::sLightFilterNames.name(filter)));
            into.toggle("jittered", "jitter", jitter);
            into.line("jitterPhases", std::format("{}", phases));
            into.line("noise", jsonString(Rtx::sNoiseSourceNames.name(noise)),
                std::format("noise {}", Rtx::sNoiseSourceNames.name(noise)));
            into.line("levelBias", jsonNumber(levelBias, 3), std::format("level bias {:.3f}", levelBias));
            into.toggle("antilag", "antilag", antilag);
            into.line("historySeconds", jsonNumber(history, 3), std::format("history {:.3g} s", history));
            into.line("layerHistorySeconds", jsonNumber(layerHistory, 3),
                std::format("layer history {:.3g} s", layerHistory));
            into.toggle("historyFix", "history fix", historyFix);
            into.toggle("dualMotion", "dual motion", dualMotion);
            into.toggle("antiFirefly", "anti-firefly", antiFirefly);
            into.toggle("lampMotion", "lamp motion", lampMotion);
            into.line("shadowFloor", jsonNumber(shadowFloor, 4), std::format("shadow floor {:.4f}", shadowFloor));
            into.line(
                "lampCandidates", std::format("{}", lampCandidates), std::format("lamp candidates {}", lampCandidates));
            into.toggle("indirect", "indirect", indirect);
            into.line("bounceRays", std::format("{}", bounceRays), std::format("bounce rays {}", bounceRays));
            into.toggle("relief", "relief", relief);
            into.toggle("softEdgeDither", "soft edge dither", softEdgeDither);
            into.toggle("waterInterleave", "water interleave", waterInterleave);
        }

        void gather(const Rtx::RenderProfile& profile, Gathered& into)
        {
            // `asked` and `reconstruction` are said as a frame resolved them (`BenchHeader::mReconstruction`).
            const auto& [asked, upscaler, reconstruction, anisotropy, gamma, dither, litEnvironmentMaps, show, exposure,
                holdMs, variants, radiance] = profile;
            into.line("upscaler", jsonString(Rtx::sUpscalerNames.name(upscaler)),
                std::format("upscaler {}", Rtx::sUpscalerNames.name(upscaler)));
            into.line("anisotropy", std::format("{}", anisotropy), std::format("anisotropy {}", anisotropy));
            into.line("gamma", jsonNumber(gamma, 3), std::format("gamma {:.2f}", gamma));
            into.line("dither", std::format("{}", dither));
            into.line("litEnvironmentMaps", std::format("{}", litEnvironmentMaps));
            into.line("show", jsonString(Rtx::sSurfaceViewNames.name(show)),
                std::format("show {}", Rtx::sSurfaceViewNames.name(show)));
            into.line("exposure", exposureAsJson(exposure), describeExposure(exposure));
            into.toggle("variants", "variants", variants);
            into.line("holdMs", jsonNumber(holdMs, 3),
                holdMs > 0.0 ? std::format("hold {:.1f} ms", holdMs) : std::string("hold none"));
            into.run("radiance", jsonString(radiance == Rtx::RadianceWidth::Shown ? "shown" : "summed"));
        }

        void gather(const Rtx::ValidationOptions& validation, Gathered& into)
        {
            // `level` is said as the renderer answered it (`BenchHeader::mValidating`), which is what a frame pays for;
            // whether it was demanded and what an error does are the run's end and no frame's.
            const auto& [level, shaders, abortOnError, demanded, watchSubmits, markers, checkpoints] = validation;
            into.run("validatesShaders", std::format("{}", shaders == Rtx::ShaderValidation::Checked));
            into.run("watchSubmits", std::format("{}", watchSubmits), watchSubmits ? "every submit watched" : "");
            into.run("markers", std::format("{}", markers));
            into.run("checkpoints", std::format("{}", checkpoints));
        }

        void gather(const MWRender::MirrorKnobs& mirror, Gathered& into)
        {
            const auto& [reach, distantStatics, minSize, grassReach, grassDensity, grassLampLit, digests] = mirror;
            const auto& [cells, viewingDistance] = reach;
            into.line("landCells", jsonNumber(cells, 1), std::format("land {:.1f} cells", cells));
            into.line("viewingDistance", jsonNumber(viewingDistance, 1),
                std::format("viewing distance {:.0f}", viewingDistance));
            into.toggle("distantStatics", "distant statics", distantStatics);
            into.line("minSize", jsonNumber(minSize, 4));
            into.line("grassReach", jsonNumber(grassReach, 1),
                grassReach > 0.0f ? std::format("grass to {:.0f} at density {:g}", grassReach, grassDensity)
                                  : std::string("grass off"));
            into.line("grassDensity", jsonNumber(grassDensity, 3));
            into.line("grassLampLit", std::format("{}", grassLampLit));
            into.line("digests", std::format("{}", digests));
        }

        void gather(const MWRender::RunSetup& setup, Gathered& into)
        {
            // `shaders` is said by the run's identity.
            const auto& [run, mirror, backend, headless, window, interface, settled, standsAtChange, shaders,
                cacheBudget, expiry, contentStore, kernels] = setup;
            const auto& [profile, validation, memoryBudget, reservedUpscales, pipelineCode, zoneCounters] = run;
            gather(profile, into);
            gather(mirror, into);
            gather(validation, into);
            into.run("backend", jsonString(MWRender::sRtxBackendNames.name(backend)));
            into.line("window", std::format("{}", !headless));
            into.line("windowPixels", window.has_value() ? pairOf(window->x(), window->y()) : std::string("null"));
            into.line("interface", std::format("{}", interface));
            into.line("settled", jsonOptional(settled), std::format("walks {}", describeSettled(settled)));
            into.run("standsAtChange", jsonString(sStandNames.name(standsAtChange)));
            into.line("memoryBudget", jsonOptional(memoryBudget), "memory budget " + describeBudget(memoryBudget));
            into.line("cacheBudget", jsonOptional(cacheBudget), "cache budget " + describeBudget(cacheBudget));
            into.run("steppedExpiry", std::format("{}", expiry == MWRender::SteppedExpiry::AsTheGame));
            into.line("contentStore",
                contentStore.has_value() ? jsonString(Files::pathToUnicodeString(*contentStore)) : std::string("null"),
                std::format("content store {}", onOrOff(contentStore.has_value())));
            into.run("everyKernel", std::format("{}", kernels == Rtx::KernelSet::Every));

            std::string reserved = "[";
            for (const Rtx::Upscale upscale : reservedUpscales)
                reserved += (reserved.size() == 1 ? "" : ", ") + jsonString(Rtx::sUpscaleNames.name(upscale));
            into.line("reservedUpscales", reserved + ']');
            into.line("pipelineCode", std::format("{}", !pipelineCode.empty()),
                pipelineCode.empty() ? "" : "the pipelines' code written");
            into.line("zoneCounters", std::format("{}", zoneCounters), zoneCounters ? "counters read" : "");
        }
    }

    std::vector<Premise> premisesOf(const BenchHeader& header)
    {
        const auto& [suite, asserts, use, keepsFrames, turnsWeather, played, step, setup, extents, reconstruction,
            measured, warmup, validating, hugePageShare, session, identity] = header;

        // The build, the layers and the session first, because each makes every figure below one not to quote, and
        // the command's own word on whether it measures beside them.
        Gathered gathered;
        gathered.run("asserts", std::format("{}", asserts),
            asserts ? "a build with asserts, not one to quote" : "a release build");
        gathered.run("validation", std::format("{}", validating),
            validating ? "layers on, not a figure to quote" : "layers off");
        gathered.run("session", session.has_value() ? jsonString(sSessionNames.name(*session)) : std::string("null"),
            describeSession(session));
        gathered.run("use", jsonString(sUseNames.name(use)), std::string(describeUse(use)));
        gathered.line("keepsFrames", std::format("{}", keepsFrames), keepsFrames ? "every frame kept" : "");
        gathered.line("turnsWeather", std::format("{}", turnsWeather), turnsWeather ? "the weather turned" : "");
        gathered.line("suite", jsonString(suite), suite.empty() ? std::string() : "suite " + suite);
        gather(identity, gathered);

        const auto& [renderWidth, renderHeight, outputWidth, outputHeight] = extents;
        gathered.line("output", pairOf(outputWidth, outputHeight),
            std::format("{}x{} from {}x{}", outputWidth, outputHeight, renderWidth, renderHeight));
        gathered.line("render", pairOf(renderWidth, renderHeight));
        gather(reconstruction, gathered);
        gather(setup, gathered);

        gathered.line("frames", std::format("{}", measured));
        gathered.line("warmup", std::format("{}", warmup));
        gathered.line("step", jsonOptional(step),
            step.has_value() ? std::format("step {:.4f} s", *step) : std::string("step the wall"));
        // Whose patterns named the companion maps: the player's in a played session, the shipped file's in every other.
        gathered.run("maps", jsonString(played ? "player" : "shipped"), played ? "maps player" : "maps shipped");
        gathered.run("hugePageShare", jsonOptional(hugePageShare),
            hugePageShare.has_value() ? std::format("host pages {:.0f}% huge", *hugePageShare * 100.0f)
                                      : std::string("host pages not said"));
        return gathered.take();
    }

    std::string describeHeader(const BenchHeader& header)
    {
        constexpr std::size_t sColumns = 110;
        std::string out = "\nrun  ";
        std::size_t column = 5;
        std::string_view separator;
        for (const Premise& premise : premisesOf(header))
        {
            if (premise.mShown.empty())
                continue;

            out += separator;
            column += separator.size();
            if (!separator.empty() && column + premise.mShown.size() > sColumns)
            {
                out.back() = '\n';
                out += "     ";
                column = 5;
            }
            out += premise.mShown;
            column += premise.mShown.size();
            separator = ", ";
        }
        return out + '\n';
    }

    std::string recordHeaderLine(const BenchHeader& header)
    {
        const std::vector<Premise> premises = premisesOf(header);
        std::string line = std::format(R"({{"header": {{"record": {}, "shared": [)", sRecordVersion);
        std::string_view separator;
        for (const Premise& premise : premises)
            if (premise.mScope == PremiseScope::Run)
            {
                line += std::format("{}\"{}\"", separator, premise.mKey);
                separator = ", ";
            }
        line += ']';
        for (const Premise& premise : premises)
            line += std::format(", \"{}\": {}", premise.mKey, premise.mValueJson);
        return line + "}}\n";
    }
}
