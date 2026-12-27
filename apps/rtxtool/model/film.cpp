#include "film.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <istream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <osg/Math>
#include <osg/Vec3f>

#include <components/crashcatcher/crash.hpp>
#include <components/files/conversion.hpp>
#include <components/platform/folder.hpp>
#include <components/platform/process.hpp>
#include <components/rtx/world/weather.hpp>

#include "benchrun.hpp"
#include "benchspec.hpp"
#include "blockfile.hpp"
#include "hourdescription.hpp"

namespace RtxTool
{
    namespace
    {
        /// The keys `file` states, refused where it states none.
        std::vector<FilmKey> keysOf(const BlockFile& file)
        {
            std::vector<FilmKey> keys;
            keys.reserve(file.getBlocks().size());
            for (const Block& block : file.getBlocks())
            {
                FilmKey& key
                    = keys.emplace_back(FilmKey{ .mPlace = Place{ .mName = block.mName }, .mLine = block.mLine });
                for (const BlockField& field : block.mFields)
                {
                    if (readPlace(file, field, key.mPlace))
                        continue;

                    if (field.mName == "day")
                        key.mPlace.mSky.mDay = file.day(field);
                    else if (field.mName == "seconds")
                        key.mSeconds = file.positive(field, "a length of time");
                    else if (field.mName == "at")
                        key.mAt = file.notNegative(field, "a second of the film");
                    else if (field.mName == "hold")
                        key.mHold = file.notNegative(field, "a length of time");
                    else if (field.mName == "cut")
                        key.mCut = file.boolean(field);
                    else
                        file.refuseUnknown(field, "key");
                }

                // `pos` and `look` are the pair Home always writes, and a key without them has no
                // facing to fly through.
                const Stand& stand = key.mPlace.mStand;
                if (stand.mCell.empty())
                    file.refuse(block.mLine, std::format("key \"{}\" names no cell", block.mName));
                if (!stand.mEye.has_value() || !stand.mLook.has_value())
                    file.refuse(block.mLine, std::format("key \"{}\" names no pos and look", block.mName));

                PlaceSky& sky = key.mPlace.mSky;
                sky.mHour = sky.mHour.value_or(sDefaultHour);
                sky.mWeather = sky.mWeather.value_or(sDefaultWeather);
            }

            if (keys.empty())
                throw std::runtime_error(std::format("{} states no keys", file.getSource()));

            return keys;
        }
    }

    std::vector<FilmKey> readKeys(std::istream& in, std::string source)
    {
        return keysOf(BlockFile(in, std::move(source)));
    }

    std::vector<FilmKey> loadKeys(const std::filesystem::path& path)
    {
        return keysOf(BlockFile::load(path));
    }

    std::uint32_t FilmPacing::framesOf(const float seconds) const
    {
        return std::max(1u, BenchSpan::seconds(seconds).getFrames(mStep));
    }

    std::uint32_t FilmPlan::getFrames() const
    {
        return mTakes.empty() ? 0 : mTakes.back().mFirstFrame + mTakes.back().getFrames();
    }

    namespace
    {
        /// What a length leaves no frame of to the flights, as `TakeDraft::mFixed` counts it.
        constexpr std::string_view sFixedFrames
            = "the holds, the stills, what stands on the spot, the keys' own seconds and each take's first frame";

        osg::Vec3f rotationOf(const FilmKey& key)
        {
            return key.mPlace.mStand.getRotation();
        }

        /// Why `key` cuts away from `before`, or nothing where the camera flies from one to the
        /// other. The jump is written where the distance decided.
        std::optional<FilmCut> cutBetween(const FilmKey& before, const FilmKey& key, float cutDistance, float& jump)
        {
            if (key.mCut.has_value())
                return *key.mCut ? std::optional(FilmCut::Asked) : std::nullopt;

            const bool outside = key.getCell().isExterior();
            if (before.getCell().isExterior() != outside)
                return outside ? FilmCut::Outdoors : FilmCut::Indoors;

            if (!outside && key.getCell() != before.getCell())
                return FilmCut::Interior;

            jump = static_cast<float>((key.getEye() - before.getEye()).length());
            if (jump > cutDistance)
                return FilmCut::Distance;

            return std::nullopt;
        }

        /// The segment from `from` into `to`: every change it makes but the eye's, which the path
        /// measures, and the longest of the lengths those changes ask for.
        FilmSegment sketchSegment(const FilmKey& from, const FilmKey& to, std::size_t index, const FilmPacing& pacing)
        {
            FilmSegment segment{ .mTo = index };

            const osg::Vec3f turnFrom = rotationOf(from);
            const osg::Vec3f turnTo = rotationOf(to);
            const float yaw = std::abs(shortestTurn(turnFrom.z(), turnTo.z()));
            const float pitch = std::abs(turnTo.x() - turnFrom.x());

            segment.mTurnDegrees = osg::RadiansToDegrees(std::max(yaw, pitch));
            segment.mHours = hoursForward(from.getHour(), to.getHour());

            // A pan is paced against the picture it sweeps: one image width in `mPanSeconds`
            // across, one image height up or down.
            const float vertical = osg::DegreesToRadians(pacing.mFieldOfView);
            const float horizontal = 2.0f * std::atan(std::tan(vertical / 2.0f) * pacing.mAspect);

            const std::pair<float, FilmPace> asks[] = {
                { std::max(yaw / horizontal, pitch / vertical) * pacing.mPanSeconds, FilmPace::Turn },
                { pacing.mClock.has_value() ? 0.0f : segment.mHours * pacing.mHourSeconds, FilmPace::Clock },
                { pacing.mTurn.empty() && from.getWeather() != to.getWeather() ? pacing.mCrossingSeconds : 0.0f,
                    FilmPace::Weather },
            };

            for (const auto& [asked, pace] : asks)
                if (asked > segment.mAsked)
                {
                    segment.mAsked = asked;
                    segment.mAsker = pace;
                }

            return segment;
        }

        KeyTiming timingOf(const FilmKey& key)
        {
            return KeyTiming{ .mRotation = rotationOf(key), .mHour = key.getHour(), .mWeather = key.getWeather() };
        }

        /// Where a take begins and ends among the plan's keys, and why it cuts in.
        struct TakeRange
        {
            std::size_t mFirst = 0;
            std::size_t mEnd = 0;
            FilmCut mCut = FilmCut::First;
            float mJump = 0.0f;
        };

        /// A stretch of the film from a key whose time is named to the next, or from the last of
        /// them on: its flights share one speed, which fills it where its end is named.
        struct FilmSpan
        {
            /// The film's frame its first key arrives at, and the one its last arrives at where that
            /// is named: by a key's `at`, or by a length, as the film's last frame.
            std::uint32_t mFrom = 0;
            std::optional<std::uint32_t> mTo{};

            /// The keys that open and close it, the close none where a length does.
            std::size_t mFromKey = 0;
            std::optional<std::size_t> mToKey{};

            /// Its frames the speed has no say in, as `TakeDraft::mFixed` counts them, and a frame
            /// for each take that begins in it: the frame the take before ends on.
            std::uint64_t mFixed = 0;

            /// Its flights, and how many takes have one in it, which take a frame at least each.
            std::vector<CruiseLeg> mLegs{};
            std::uint32_t mFlying = 0;
        };

        /// One take's flights inside one span, `TakeDraft::mLegs` from `mFirst` to `mEnd`: they share
        /// a speed, and the last of them ends on a whole frame of the take.
        struct FlightRun
        {
            std::size_t mFirst = 0;
            std::size_t mEnd = 0;
            std::size_t mSpan = 0;
            std::uint32_t mFrames = 0;
        };

        /// A take as far as it goes before a speed is chosen: its keys laid out and the path through
        /// them, every segment the speed has no say in timed, and the flights that are left.
        struct TakeDraft
        {
            FilmTake mTake;

            /// Per key of the take, the index in the track of the key the eye leaves it from: the
            /// second of a hold's two.
            std::vector<std::size_t> mLeaves;

            /// Per key, the frames it is held for.
            std::vector<std::uint32_t> mHolds;

            /// The flights, and which segment each is.
            std::vector<CruiseLeg> mLegs;
            std::vector<std::size_t> mFlown;

            /// Its flights cut into the spans they lie in, each with the frames it takes.
            std::vector<FlightRun> mRuns{};

            /// The frames of the take the speed has no say in: its holds, its stills, what stands on
            /// the spot, and the keys' own seconds.
            std::uint32_t mFixed = 0;
        };

        /// `range`'s keys at no frames yet, the path through them, and what of the take is timed
        /// whatever the speed. A hold is the key twice, resting on both, so the camera stops on it
        /// and sets off again; a take of one key holds it for a still at least.
        TakeDraft draftTake(const FilmPlan& plan, const TakeRange& range)
        {
            const FilmPacing& pacing = plan.mPacing;
            const bool alone = range.mEnd - range.mFirst == 1;

            std::vector<PathPoint> points;
            std::vector<KeyTiming> timings;
            std::vector<std::size_t> leavesFrom;
            std::vector<std::uint32_t> holds;
            std::uint32_t fixed = 0;
            for (std::size_t at = range.mFirst; at < range.mEnd; ++at)
            {
                const FilmKey& key = plan.mKeys[at];
                const float hold = alone ? std::max(key.mHold, pacing.mStillSeconds) : key.mHold;
                const std::uint32_t held = hold > 0.0f ? pacing.framesOf(hold) : 0u;

                // Once, or twice where it holds: the eye arrives, rests, and leaves from the second.
                for (std::uint32_t stated = 0; stated < (held > 0 ? 2u : 1u); ++stated)
                {
                    points.push_back(PathPoint{ .mEye = key.getEye(), .mRests = held > 0 });
                    timings.push_back(timingOf(key));
                }
                leavesFrom.push_back(points.size() - 1);
                holds.push_back(held);
                fixed += held;
            }

            CameraPath path(points);
            const Cruise cruise = pacing.getCruise();

            std::vector<FilmSegment> segments;
            std::vector<CruiseLeg> legs;
            std::vector<std::size_t> flown;
            for (std::size_t at = range.mFirst + 1; at < range.mEnd; ++at)
            {
                const FilmKey& to = plan.mKeys[at];
                FilmSegment& segment = segments.emplace_back(sketchSegment(plan.mKeys[at - 1], to, at, pacing));

                const std::size_t leaves = leavesFrom[at - range.mFirst - 1];
                segment.mDistance = path.getLength(leaves);
                const CruiseLeg leg{
                    .mLength = segment.mDistance, .mFromRest = path.restsAt(leaves), .mToRest = path.restsAt(leaves + 1)
                };

                if (to.mSeconds.has_value())
                {
                    segment.mPace = FilmPace::Given;
                    segment.mFrames = pacing.framesOf(*to.mSeconds);
                    if (segment.mDistance > 0.0)
                        segment.mSpeed = cruise.speedFor(leg, segment.mFrames);
                }
                else if (segment.mDistance > 0.0)
                {
                    segment.mPace = FilmPace::Distance;
                    legs.push_back(leg);
                    flown.push_back(segments.size() - 1);
                    continue;
                }
                else
                {
                    segment.mPace = segment.mAsked > 0.0f ? segment.mAsker : FilmPace::Still;
                    segment.mFrames = pacing.framesOf(segment.mAsked > 0.0f ? segment.mAsked : pacing.mStillSeconds);
                }

                fixed += static_cast<std::uint32_t>(segment.mFrames);
            }

            return TakeDraft{ .mTake = FilmTake{ .mFirst = range.mFirst,
                                  .mEnd = range.mEnd,
                                  .mCut = range.mCut,
                                  .mJump = range.mJump,
                                  .mSegments = std::move(segments),
                                  .mTimings = std::move(timings),
                                  .mPath = std::move(path) },
                .mLeaves = std::move(leavesFrom),
                .mHolds = std::move(holds),
                .mLegs = std::move(legs),
                .mFlown = std::move(flown),
                .mFixed = fixed };
        }

        /// `total` frames shared out as `shares` ask, each a whole number and the sum exact: each share's whole part,
        /// then one more to each of the largest remainders. A share of anything at all is a frame at least, since a
        /// flight in no frames is no flight, taken from the largest; `total` covers one for each.
        std::vector<std::uint32_t> apportion(const std::vector<double>& shares, const std::uint32_t total)
        {
            const auto owed = static_cast<std::uint32_t>(
                std::count_if(shares.begin(), shares.end(), [](double share) { return share > 0.0; }));
            Crash::contract(total >= owed, "fewer frames than flights to share them out to");

            std::vector<std::uint32_t> whole(shares.size());
            std::uint32_t given = 0;
            for (std::size_t at = 0; at < shares.size(); ++at)
            {
                whole[at] = static_cast<std::uint32_t>(std::floor(shares[at]));
                given += whole[at];
            }
            Crash::contract(given <= total, "shares that add to more than their total");

            std::vector<std::size_t> order;
            for (std::size_t at = 0; at < shares.size(); ++at)
                if (shares[at] > 0.0)
                    order.push_back(at);
            std::stable_sort(order.begin(), order.end(), [&](const std::size_t a, const std::size_t b) {
                return shares[a] - std::floor(shares[a]) > shares[b] - std::floor(shares[b]);
            });
            for (std::size_t at = 0; given < total; ++at, ++given)
            {
                Crash::contract(at < order.size(), "more left over than the shares have remainders");
                ++whole[order[at]];
            }

            for (std::size_t at = 0; at < shares.size(); ++at)
                if (shares[at] > 0.0 && whole[at] == 0)
                {
                    --*std::max_element(whole.begin(), whole.end());
                    whole[at] = 1;
                }

            return whole;
        }

        /// Times `draft` with each run of its flights at the one speed that fills the run's frames,
        /// into its take: each key's frame and speed, and each segment's frames, arrival and speed.
        /// The take then ends on the whole frame its fixed frames and its runs' add to.
        FilmTake finishTake(TakeDraft draft, const FilmPacing& pacing)
        {
            FilmTake& take = draft.mTake;
            const Cruise cruise = pacing.getCruise();

            // Per segment, the frames of the run it is the last flight of.
            std::vector<std::optional<std::uint32_t>> closes(take.mSegments.size());
            std::uint64_t flights = 0;
            for (const FlightRun& run : draft.mRuns)
            {
                const std::span<const CruiseLeg> legs(draft.mLegs.data() + run.mFirst, run.mEnd - run.mFirst);
                const double speed = cruise.speedFor(legs, static_cast<double>(run.mFrames));
                for (std::size_t at = run.mFirst; at < run.mEnd; ++at)
                {
                    FilmSegment& segment = take.mSegments[draft.mFlown[at]];
                    segment.mFrames = cruise.timeFor(draft.mLegs[at], speed);
                    segment.mSpeed = speed;
                }
                closes[draft.mFlown[run.mEnd - 1]] = run.mFrames;
                flights += run.mFrames;
            }

            // **Whole frames apart from the part of a run flown so far**, so the key a run ends on
            // is on its whole frame exactly, where a key its span's time names must be.
            std::uint64_t whole = 0;
            double flown = 0.0;
            const auto frame = [&] { return static_cast<double>(whole) + flown; };
            for (std::size_t at = 0; at < draft.mLeaves.size(); ++at)
            {
                const std::size_t leaves = draft.mLeaves[at];
                const std::size_t arrives = draft.mHolds[at] > 0 ? leaves - 1 : leaves;
                if (at > 0)
                {
                    FilmSegment& segment = take.mSegments[at - 1];
                    if (segment.mPace != FilmPace::Distance)
                        whole += static_cast<std::uint64_t>(segment.mFrames);
                    else if (const std::optional<std::uint32_t> run = closes[at - 1]; run.has_value())
                    {
                        whole += *run;
                        flown = 0.0;
                    }
                    else
                        flown += segment.mFrames;

                    segment.mArrival = frame();
                    take.mTimings[arrives].mSpeed = segment.mSpeed;
                }

                take.mTimings[arrives].mFrame = frame();
                whole += draft.mHolds[at];
                take.mTimings[leaves].mFrame = frame();
            }

            Crash::contract(flown == 0.0 && whole == draft.mFixed + flights, "a take timed off its own frames");
            return std::move(take);
        }

        /// The sky `pacing` runs on its own, for the take that begins at the film's `first` frame.
        /// **No clock of the track's own**: a clock the pacing runs is the world's, at a `timescale` the stops set
        /// (`Schedule::mClockTimes`), since a clock the host set every frame was told to the renderer as a jump on
        /// every frame.
        SkyRun skyRunOf(const FilmPacing& pacing, const std::uint32_t first)
        {
            return SkyRun{ .mWeathers = pacing.mTurn,
                .mHoldFrames = BenchSpan::seconds(pacing.mWeatherHold).getFrames(pacing.mStep),
                .mCrossingFrames = pacing.framesOf(pacing.mCrossingSeconds),
                .mFirstFrame = first };
        }

        /// The hour the film stands at at its `frame`th, where `key` names what the keys say; or,
        /// where the pacing's own clock writes over it, the first key's hour and the game's own
        /// seconds the clock has run since, which the session's `timescale` turns into hours.
        std::string describeHourAt(const FilmPlan& plan, const std::uint32_t frame, const FilmKey& key)
        {
            const std::optional<float>& clock = plan.mPacing.mClock;
            if (!clock.has_value())
                return describeHour(key.getHour());

            return std::format("{} +{:.0f} s", describeHour(plan.mKeys.front().getHour()),
                static_cast<double>(frame) * double{ *clock } * double{ plan.mPacing.mStep });
        }

        /// The weather the film stands under at its `frame`th, or the two it crosses between, where
        /// `key` names what the keys say and the pacing's own turn writes over it.
        std::string weatherAt(const FilmPlan& plan, const std::uint32_t frame, const FilmKey& key)
        {
            const SkyRun run = skyRunOf(plan.mPacing, 0);
            if (run.mWeathers.empty())
                return std::string(Rtx::nameOf(key.getWeather()));

            TrackPose sky;
            run.turnAt(frame, sky);
            if (sky.mNextWeather == sky.mWeather)
                return std::string(Rtx::nameOf(sky.mWeather));

            return std::format("{} → {}", Rtx::nameOf(sky.mWeather), Rtx::nameOf(sky.mNextWeather));
        }

        std::string_view describeCut(const FilmCut cut)
        {
            switch (cut)
            {
                case FilmCut::First:
                    return "the first key";
                case FilmCut::Asked:
                    return "the key asks for a cut";
                case FilmCut::Indoors:
                    return "outside to inside";
                case FilmCut::Outdoors:
                    return "inside to outside";
                case FilmCut::Interior:
                    return "another interior";
                case FilmCut::Distance:
                    return "too far to fly";
            }
            Crash::fatal("a cut with no name");
        }

        /// What `pace` stands for over `segment`, in the words and numbers that say it.
        std::string describeChange(
            const FilmPace pace, const FilmSegment& segment, const FilmKey& to, const FilmPacing& pacing)
        {
            const auto flight = [&] {
                return std::format(
                    "{:.0f} units at {:.0f} a second", segment.mDistance, segment.mSpeed / double{ pacing.mStep });
            };

            switch (pace)
            {
                case FilmPace::Given:
                    return segment.mDistance > 0.0 ? "as the key says, " + flight() : "as the key says";
                case FilmPace::Distance:
                    return flight();
                case FilmPace::Turn:
                    return std::format("a turn of {:.0f}°", segment.mTurnDegrees);
                case FilmPace::Clock:
                    return std::format("{:.2f} hours of clock", segment.mHours);
                case FilmPace::Weather:
                    return std::format("the sky crossing into {}", Rtx::nameOf(to.getWeather()));
                case FilmPace::Still:
                    return "nothing changes";
            }
            Crash::fatal("a pace with no name");
        }

        /// What set a segment's length, and on a flight what else asks for longer than the flight
        /// gives it: a turn, the clock or a crossing that a speed held from key to key hurries.
        std::string describePace(const FilmSegment& segment, const FilmKey& to, const FilmPacing& pacing)
        {
            std::string text = describeChange(segment.mPace, segment, to, pacing);
            const double given = segment.mFrames * double{ pacing.mStep };
            if (segment.mDistance > 0.0 && double{ segment.mAsked } > given)
                text += std::format(
                    "; {} asks {:.1f} s", describeChange(segment.mAsker, segment, to, pacing), segment.mAsked);
            return text;
        }
    }

    FilmPlan planFilm(std::vector<FilmKey> keys, const FilmPacing& pacing)
    {
        if (keys.empty())
            throw std::runtime_error("a film needs a key");

        FilmPlan plan{ .mKeys = std::move(keys), .mPacing = pacing };

        std::vector<TakeRange> ranges;
        for (std::size_t at = 0; at < plan.mKeys.size(); ++at)
        {
            float jump = 0.0f;
            const std::optional<FilmCut> cut
                = at == 0 ? FilmCut::First : cutBetween(plan.mKeys[at - 1], plan.mKeys[at], pacing.mCutDistance, jump);
            if (cut.has_value())
                ranges.push_back(TakeRange{ .mFirst = at, .mCut = *cut, .mJump = jump });
            ranges.back().mEnd = at + 1;
        }

        std::vector<TakeDraft> drafts;
        drafts.reserve(ranges.size());
        for (const TakeRange& range : ranges)
            drafts.push_back(draftTake(plan, range));

        // The spans the keys' times close: the segment into a key lies in the span the key before leaves in, and a
        // key's hold in the one it leaves in, which a key with a time opens. In `framesOf`'s single precision, so a
        // key's time and a length of as many seconds land on one frame.
        const auto frameAt
            = [&](const float seconds) { return static_cast<std::uint32_t>(std::lround(seconds / pacing.mStep)); };
        const auto secondsOf
            = [&](const std::uint64_t frames) { return static_cast<double>(frames) * double{ pacing.mStep }; };
        std::vector<FilmSpan> spans(1);
        std::vector<std::size_t> leavesIn(plan.mKeys.size());
        for (std::size_t at = 0; at < plan.mKeys.size(); ++at)
        {
            const FilmKey& key = plan.mKeys[at];
            if (key.mAt.has_value())
            {
                const std::uint32_t frame = frameAt(*key.mAt);
                const FilmKey& opens = plan.mKeys[spans.back().mFromKey];
                if (at == 0 && frame != 0)
                    throw std::runtime_error(std::format(
                        "key \"{}\" on line {} is at {:g} s, and the first key is where the film starts, at 0 s",
                        key.mPlace.mName, key.mLine, *key.mAt));
                if (at > 0 && frame <= spans.back().mFrom)
                    throw std::runtime_error(
                        std::format("key \"{}\" on line {} is at {:g} s, no later than key \"{}\" on line {} at {:g} s",
                            key.mPlace.mName, key.mLine, *key.mAt, opens.mPlace.mName, opens.mLine,
                            opens.mAt.value_or(0.0f)));
                if (at > 0)
                {
                    spans.back().mTo = frame;
                    spans.back().mToKey = at;
                    spans.push_back(FilmSpan{ .mFrom = frame, .mFromKey = at });
                }
            }
            leavesIn[at] = spans.size() - 1;
        }

        for (TakeDraft& draft : drafts)
        {
            const FilmTake& take = draft.mTake;
            if (take.mFirst > 0)
                ++spans[leavesIn[take.mFirst - 1]].mFixed;
            for (std::size_t at = take.mFirst; at < take.mEnd; ++at)
                spans[leavesIn[at]].mFixed += draft.mHolds[at - take.mFirst];

            std::size_t leg = 0;
            for (std::size_t segment = 0; segment < take.mSegments.size(); ++segment)
            {
                FilmSpan& span = spans[leavesIn[take.mFirst + segment]];
                if (leg == draft.mFlown.size() || draft.mFlown[leg] != segment)
                {
                    span.mFixed += static_cast<std::uint64_t>(take.mSegments[segment].mFrames);
                    continue;
                }

                const std::size_t in = leavesIn[take.mFirst + segment];
                if (draft.mRuns.empty() || draft.mRuns.back().mSpan != in)
                {
                    draft.mRuns.push_back(FlightRun{ .mFirst = leg, .mEnd = leg, .mSpan = in });
                    ++span.mFlying;
                }
                span.mLegs.push_back(draft.mLegs[leg]);
                draft.mRuns.back().mEnd = ++leg;
            }
        }

        // A length closes the last span, at the film's last frame. One nobody named stands aside where a key names
        // its time or where it cannot be filled; a named one that cannot be filled refuses the film.
        const bool timed = spans.size() > 1 || plan.mKeys.front().mAt.has_value();
        if (pacing.mLength.has_value())
        {
            const FilmLength asked = *pacing.mLength;
            const bool named = asked.mSource == FilmLengthSource::Named;
            FilmSpan& last = spans.back();
            // The film's frames, less its last, against the span's fixed frames and its last one.
            const std::int64_t room = std::int64_t{ pacing.framesOf(asked.mSeconds) } - 1 - std::int64_t{ last.mFrom };
            const auto needs = static_cast<std::int64_t>(last.mFixed + last.mFlying);
            const FilmKey& opens = plan.mKeys[last.mFromKey];
            const std::string after = timed
                ? std::format(", {:.1f} s after key \"{}\" at {:g} s,", secondsOf(static_cast<std::uint64_t>(room + 1)),
                      opens.mPlace.mName, opens.mAt.value_or(0.0f))
                : std::string(",");
            if (named && room < 0)
                throw std::runtime_error(std::format("--length is {} s, no later than key \"{}\" at {:g} s",
                    asked.mSeconds, opens.mPlace.mName, opens.mAt.value_or(0.0f)));
            if (named && last.mLegs.empty())
                throw std::runtime_error(
                    std::format("--length has nothing to set: no key {} is flown to, where {} s are",
                        timed ? std::format("after key \"{}\"", opens.mPlace.mName) : "of the film", asked.mSeconds));
            if (named && room < needs)
                throw std::runtime_error(std::format(
                    "--length is {} s{} and {} {}take {:.1f} s of {}, leaving less than a frame for each of the {} "
                    "takes that fly",
                    asked.mSeconds, after, sFixedFrames, timed ? "after it " : "", secondsOf(last.mFixed + 1),
                    timed ? "them" : "it", last.mFlying));

            if (!named && !timed && !last.mLegs.empty() && room < needs)
                plan.mDefaultTooShort = asked.mSeconds;
            if (named || (!timed && !last.mLegs.empty() && room >= needs))
                last.mTo = static_cast<std::uint32_t>(std::int64_t{ last.mFrom } + room);
            else
                plan.mPacing.mLength.reset();
        }

        // Each closed span's flights at the one speed that fills it, shared out between its takes
        // in whole frames; the rest at `mSpeed`, each take's rounded to the whole frame.
        const Cruise cruise = pacing.getCruise();
        struct RunAt
        {
            TakeDraft* mDraft = nullptr;
            FlightRun* mRun = nullptr;

            double framesAt(const Cruise& cruise, const double speed) const
            {
                double frames = 0.0;
                for (std::size_t leg = mRun->mFirst; leg < mRun->mEnd; ++leg)
                    frames += cruise.timeFor(mDraft->mLegs[leg], speed);
                return frames;
            }
        };
        std::vector<RunAt> runs;
        for (std::size_t index = 0; index < spans.size(); ++index)
        {
            const FilmSpan& span = spans[index];
            runs.clear();
            for (TakeDraft& draft : drafts)
                for (FlightRun& run : draft.mRuns)
                    if (run.mSpan == index)
                        runs.push_back(RunAt{ .mDraft = &draft, .mRun = &run });

            if (!span.mTo.has_value())
            {
                const double speed = double{ pacing.mSpeed } * double{ pacing.mStep };
                for (const RunAt& run : runs)
                    run.mRun->mFrames
                        = std::max(1u, static_cast<std::uint32_t>(std::lround(run.framesAt(cruise, speed))));
                continue;
            }

            if (span.mToKey.has_value())
            {
                const FilmKey& from = plan.mKeys[span.mFromKey];
                const FilmKey& to = plan.mKeys[*span.mToKey];
                const std::uint64_t between = *span.mTo - span.mFrom;
                const std::string named = std::format("key \"{}\" on line {} is at {:g} s, {:.1f} s after key \"{}\"",
                    to.mPlace.mName, to.mLine, *to.mAt, secondsOf(between), from.mPlace.mName);
                if (span.mLegs.empty() && span.mFixed != between)
                    throw std::runtime_error(std::format(
                        "{}, and {} between them take {:.1f} s, with no flight between them to take up the difference",
                        named, sFixedFrames, secondsOf(span.mFixed)));
                if (span.mFixed + span.mFlying > between)
                    throw std::runtime_error(std::format(
                        "{}, and {} between them take {:.1f} s of it, leaving less than a frame for each of the {} "
                        "takes that fly",
                        named, sFixedFrames, secondsOf(span.mFixed), span.mFlying));
            }

            if (runs.empty())
                continue;

            const auto flights = static_cast<std::uint32_t>(*span.mTo - span.mFrom - span.mFixed);
            const double speed = cruise.speedFor(span.mLegs, static_cast<double>(flights));
            std::vector<double> shares;
            shares.reserve(runs.size());
            for (const RunAt& run : runs)
                shares.push_back(run.framesAt(cruise, speed));
            const std::vector<std::uint32_t> frames = apportion(shares, flights);
            for (std::size_t at = 0; at < runs.size(); ++at)
                runs[at].mRun->mFrames = frames[at];
        }

        std::uint32_t first = 0;
        for (auto& draft : drafts)
        {
            FilmTake& take = plan.mTakes.emplace_back(finishTake(std::move(draft), pacing));
            take.mFirstFrame = first;
            take.mSky = skyRunOf(pacing, first);

            // A clock the world runs is pulled by no key's hour: the take's keys all stand at its first's, so the
            // camera driver runs it nowhere (`CameraDriver::step`).
            if (pacing.mClock.has_value())
                for (KeyTiming& key : take.mTimings)
                    key.mHour = take.mTimings.front().mHour;

            for (std::size_t key = take.mFirst; key < take.mEnd; ++key)
                if (const std::optional<float> time = plan.mKeys[key].mAt; time.has_value())
                    Crash::contract(static_cast<double>(first)
                                + (key == take.mFirst ? 0.0 : take.mSegments[key - take.mFirst - 1].mArrival)
                            == static_cast<double>(frameAt(*time)),
                        "a key off the frame its time names");

            first += take.getFrames();
        }

        return plan;
    }

    std::string describePlan(const FilmPlan& plan)
    {
        const auto seconds = [&](double frames) { return frames * double{ plan.mPacing.mStep }; };

        // The film's frame a key is drawn nearest to, which its hour and weather are read at.
        const auto drawnAt = [](const std::uint32_t first, const double frame) {
            return first + static_cast<std::uint32_t>(std::lround(frame));
        };

        // `:g`, because the rate is one over the step and reads back as 59.999996 otherwise.
        std::string text = std::format("film: {} keys, {} takes, {} frames, {:.1f} s at {:g} frames a second\n",
            plan.mKeys.size(), plan.mTakes.size(), plan.getFrames(), seconds(plan.getFrames()), plan.mPacing.getRate());

        const FilmPacing& pacing = plan.mPacing;
        if (plan.mDefaultTooShort.has_value())
            text += std::format(
                "the {:g} s a film is when neither --length nor --speed is named leave no frame to fly after {}, so "
                "every flight is at --speed, {:g} units a second\n",
                *plan.mDefaultTooShort, sFixedFrames, pacing.mSpeed);
        if (pacing.mClock.has_value())
            text += std::format(
                "the clock at ×{:g} of the game's own over the whole film, the hours below as the first key's and "
                "the seconds the clock ran since\n",
                *pacing.mClock);
        if (!pacing.mTurn.empty())
        {
            std::string names;
            for (const Rtx::Weather weather : pacing.mTurn)
                names += std::format("{}{}", names.empty() ? "" : ", ", Rtx::nameOf(weather));
            text += std::format(
                "the weather through {} and round again, each standing {:.1f} s and crossing in {:.1f} s\n", names,
                pacing.mWeatherHold, pacing.mCrossingSeconds);
        }

        for (std::size_t number = 0; number < plan.mTakes.size(); ++number)
        {
            const FilmTake& take = plan.mTakes[number];
            const FilmKey& first = plan.mKeys[take.mFirst];

            text += std::format("\ntake {}, from frame {}: {:.1f} s, cut in: {}", number + 1, take.mFirstFrame,
                seconds(take.getFrames()), describeCut(take.mCut));
            if (take.mCut == FilmCut::Distance)
                text += std::format(", {:.0f} units", take.mJump);
            text += '\n';

            const std::uint32_t start = drawnAt(take.mFirstFrame, 0.0);
            text += std::format("  {:<28} {} {}, {}{}{}\n", first.mPlace.mName, first.getCell().getSpelling(),
                describeHourAt(plan, start, first), weatherAt(plan, start, first),
                first.mAt.has_value() ? std::format(", at {:g} s", *first.mAt) : std::string(),
                first.mHold > 0.0f ? std::format(", holds {:.1f} s", first.mHold) : std::string());

            for (const FilmSegment& segment : take.mSegments)
            {
                const FilmKey& key = plan.mKeys[segment.mTo];
                const std::uint32_t arrival = drawnAt(take.mFirstFrame, segment.mArrival);

                text += std::format("  -> {:<25} {:6.1f} s  {} {}, {}{}{}  ({})\n", key.mPlace.mName,
                    seconds(segment.mFrames), describeHourAt(plan, arrival, key), weatherAt(plan, arrival, key),
                    key.mAt.has_value() ? std::format("at {:g} s, ", *key.mAt) : std::string(),
                    key.mHold > 0.0f ? std::format("holds {:.1f} s, ", key.mHold) : std::string(),
                    key.getCell().getSpelling(), describePace(segment, key, pacing));
            }
        }

        return text;
    }

    std::vector<Stop> stopsFor(const FilmPlan& plan, const std::filesystem::path& frames)
    {

        std::vector<Stop> stops;
        stops.reserve(plan.mTakes.size());
        for (std::size_t number = 0; number < plan.mTakes.size(); ++number)
        {
            const FilmTake& take = plan.mTakes[number];
            const FilmKey& first = plan.mKeys[take.mFirst];

            Stop& stop = stops.emplace_back(Stop{ .mPlace = first.mPlace });
            stop.mPlace.mName = std::format("take-{}-{}", number + 1, first.mPlace.mName);
            stop.mPlace.mSky.mDay = first.mPlace.mSky.mDay.value_or(plan.mPacing.mDay);
            stop.mSchedule.mSpec.mWarm = BenchSpan::frames(sHistoryFrames);
            stop.mSchedule.mSpec.mRun = BenchSpan::frames(take.getFrames());
            stop.mSchedule.mMotion.emplace<CameraTrack>(take.mPath, take.mTimings, plan.mPacing.getCruise(), take.mSky);
            stop.mActions.mFilm = Actions::Film{ .mDirectory = frames, .mFirst = take.mFirstFrame };

            // A clock that runs through the film is set once, at its first take, and every take after takes up where
            // the world stood at the last one's end: set again from a key it would jump back at every cut. A day set
            // by hand would also leave the month where it was.
            // The clock itself is the world's, at the `timescale` every take sets.
            if (plan.mPacing.mClock.has_value())
            {
                stop.mSchedule.mClockTimes = plan.mPacing.mClock;
                if (number > 0)
                {
                    stop.mPlace.mSky.mHour.reset();
                    stop.mPlace.mSky.mDay.reset();
                }
            }

            // The turn holds the sky from the first frame, and a weather the stager settled under it
            // would be one nothing shows.
            if (!plan.mPacing.mTurn.empty())
                stop.mPlace.mSky.mWeather.reset();
        }

        return stops;
    }

    namespace
    {
        constexpr std::size_t sFrameDigits = 6;
        constexpr std::string_view sFrameExtension = ".png";
    }

    std::string frameName(const std::uint32_t number)
    {
        return std::format("{:0{}}{}", number, sFrameDigits, sFrameExtension);
    }

    std::size_t clearFrames(const std::filesystem::path& frames)
    {
        // A folder not made yet holds no film's frames.
        if (std::error_code ignored; !std::filesystem::exists(frames, ignored))
            return 0;

        const std::optional<std::vector<std::filesystem::directory_entry>> listed = Platform::listFolder(frames);
        if (!listed.has_value())
            throw std::runtime_error(
                std::format("the frames in {} could not be listed", Files::pathToUnicodeString(frames)));

        const auto written = [](const std::string& name) {
            return name.size() == sFrameDigits + sFrameExtension.size() && name.ends_with(sFrameExtension)
                && std::all_of(name.begin(), name.begin() + sFrameDigits, [](char c) { return c >= '0' && c <= '9'; });
        };

        std::size_t removed = 0;
        for (const std::filesystem::directory_entry& entry : *listed)
        {
            if (!written(Files::pathToUnicodeString(entry.path().filename())))
                continue;
            // The message's own spelling of the path, as `filesystem_error` narrows it through the code page. A
            // frame gone since the listing is no failure, and none removed.
            std::error_code error;
            if (std::filesystem::remove(entry.path(), error))
                ++removed;
            else if (error)
                throw std::runtime_error(std::format("the last film's frame {} could not be removed: {}",
                    Files::pathToUnicodeString(entry.path()), error.message()));
        }
        return removed;
    }

    std::string encodeCommand(const std::filesystem::path& frames, const std::filesystem::path& video,
        const std::uint32_t frameCount, const float framesPerSecond)
    {
        const auto word = [](const std::filesystem::path& path) {
            return Platform::Process::shellWord(Files::pathToUnicodeString(path));
        };
        return std::format(
            "ffmpeg -hide_banner -loglevel warning -y -framerate {:g} -i {} -vf \"pad=ceil(iw/2)*2:ceil(ih/2)*2\" "
            "-c:v {} -preset slow -crf {} -pix_fmt {} -movflags +faststart -frames:v {} {}",
            framesPerSecond, word(frames / std::format("%0{}d{}", sFrameDigits, sFrameExtension)), sVideoCodec,
            sVideoQuality, sVideoPixels, frameCount, word(video));
    }
}
