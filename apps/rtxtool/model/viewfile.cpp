#include "viewfile.hpp"

#include <algorithm>
#include <cstddef>
#include <format>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <components/rtx/mirror/cells/read/cellgrid.hpp>
#include <components/rtx/world/weather.hpp>

#include "blockfile.hpp"

namespace RtxTool
{
    std::vector<BenchSuite> loadSuites(const std::filesystem::path& path)
    {
        return readSuites(BlockFile::load(path));
    }

    std::vector<BenchSuite> readSuites(const BlockFile& file)
    {
        const std::span<const Block> blocks = file.getBlocks();

        std::vector<BenchSuite> suites;
        suites.reserve(blocks.size());
        for (std::size_t at = 0; at < blocks.size(); ++at)
        {
            const Block& block = blocks[at];
            for (std::size_t before = 0; before < at; ++before)
                if (blocks[before].mName == block.mName)
                    file.refuseRepeat(block, blocks[before], "suite");

            BenchSuite& suite = suites.emplace_back(BenchSuite{ .mName = block.mName });
            for (const BlockField& field : block.mFields)
            {
                if (field.mName == "views")
                    suite.mViews = splitNames(field.mValue);
                else if (field.mName == "note")
                    suite.mNote = field.mValue;
                else if (field.mName == "settled")
                    suite.mSettled = file.boolean(field);
                else if (field.mName == "reach")
                {
                    const float reach = file.notNegative(field, "a reach of nought or more cells");
                    if (reach > Rtx::LandReach::sMostCells)
                        file.refuseValue(
                            field, std::format("is past the {} cells a reach takes", Rtx::LandReach::sMostCells));
                    suite.mReach = reach;
                }
                else
                    file.refuseUnknown(field, "suite");
            }

            if (suite.mViews.empty())
                file.refuse(block.mLine, std::format("suite \"{}\" names no views", suite.mName));
        }

        if (suites.empty())
            throw std::runtime_error(file.getSource() + " defines no suites");

        return suites;
    }

    const BenchSuite* findSuite(const std::vector<BenchSuite>& suites, std::string_view name)
    {
        const auto found
            = std::find_if(suites.begin(), suites.end(), [&](const BenchSuite& s) { return s.mName == name; });

        return found == suites.end() ? nullptr : &*found;
    }

    std::string stopNameOf(std::string_view name)
    {
        std::string safe(name);
        for (char& letter : safe)
            if (std::string_view(",:/\\*?\"<>|").find(letter) != std::string_view::npos)
                letter = '_';
        return safe;
    }

    namespace
    {
        /// A field a view names another view by, `to` or `like` or the `speed` beside a `to`,
        /// waiting for every view to be read: the view that wrote it, and the field, for its line.
        struct Pending
        {
            std::size_t mView = 0;
            const BlockField* mField = nullptr;
        };

        /// Fills each borrower in from the view its `like` names. A place at another hour is the same place, and
        /// this keeps it so: a dawn row and a noon row of one camera mean something beside each other only where the
        /// camera is identical by construction, and coordinates copied by hand drift the first time either is moved.
        ///
        /// One level, and a route is not among what is taken: the view a `like` names states its own place, which
        /// leaves no chain to walk and no cycle to detect, and flying from a place is a different measurement
        /// rather than the same place under another light, so a borrower that wants one writes its own.
        void resolveLikes(const BlockFile& file, std::vector<View>& views, std::span<const Pending> likes)
        {
            for (const Pending& like : likes)
            {
                View& borrower = views[like.mView];
                const std::string& name = like.mField->mValue;
                if (borrower.mPlace.mName == name)
                    file.refuse(like.mField->mLine, std::format("view \"{}\" is like itself", name));

                const auto lent = std::find_if(
                    likes.begin(), likes.end(), [&](const Pending& l) { return views[l.mView].mPlace.mName == name; });
                if (lent != likes.end())
                    file.refuse(like.mField->mLine,
                        std::format("view \"{}\" is like \"{}\", which is itself like another view; only a view "
                                    "that states its own place may be lent",
                            borrower.mPlace.mName, name));

                const View* source = findView(views, name);
                if (source == nullptr)
                    file.refuse(like.mField->mLine,
                        std::format("view \"{}\" is like \"{}\", which is not a view", borrower.mPlace.mName, name));

                // Written through the vector while `source` points into it, which the check above
                // makes safe: the two are different views and nothing here resizes.
                if (borrower.mPlace.mStand.mCell.empty())
                    borrower.mPlace.mStand.mCell = source->mPlace.mStand.mCell;
                if (!borrower.mPlace.mStand.mEye.has_value())
                    borrower.mPlace.mStand.mEye = source->mPlace.mStand.mEye;
                if (!borrower.mPlace.mStand.mLook.has_value())
                    borrower.mPlace.mStand.mLook = source->mPlace.mStand.mLook;
            }
        }

        /// Pairs each `to` with the view it names and with the `speed` beside it.
        ///
        /// Both halves are required and neither has a default: a route with no speed does not move and a speed with
        /// no destination has nowhere to go, and guessing what was meant is how a benchmark measures something other
        /// than what was asked for. The destination must also name its own `pos` and `look`, because a placement
        /// derived from a cell's bounds would need that cell staged to know it.
        void resolveRoutes(const BlockFile& file, std::vector<View>& views, std::span<const Pending> ends,
            std::span<const Pending> speeds)
        {
            const auto pairedWith = [](std::span<const Pending> list, std::size_t view) {
                return std::find_if(list.begin(), list.end(), [&](const Pending& p) { return p.mView == view; });
            };

            for (const Pending& speed : speeds)
                if (pairedWith(ends, speed.mView) == ends.end())
                    file.refuse(speed.mField->mLine,
                        std::format("view \"{}\" names a speed but nowhere to go", views[speed.mView].mPlace.mName));

            for (const Pending& end : ends)
            {
                const std::string& to = end.mField->mValue;
                const auto speed = pairedWith(speeds, end.mView);
                if (speed == speeds.end())
                    file.refuse(end.mField->mLine,
                        std::format("view \"{}\" flies to \"{}\" at no speed", views[end.mView].mPlace.mName, to));

                const View* arrival = findView(views, to);
                if (arrival == nullptr)
                    file.refuse(end.mField->mLine,
                        std::format(
                            "view \"{}\" flies to \"{}\", which is not a view", views[end.mView].mPlace.mName, to));

                if (!arrival->mPlace.mStand.mEye.has_value() || !arrival->mPlace.mStand.mLook.has_value())
                    file.refuse(end.mField->mLine,
                        std::format("view \"{}\" flies to \"{}\", which names no pos and look of its own to arrive at",
                            views[end.mView].mPlace.mName, to));

                views[end.mView].mRoute = Route{
                    .mTo = *arrival->mPlace.mStand.mEye,
                    .mLookTo = *arrival->mPlace.mStand.mLook,
                    .mSpeed = file.positive(*speed->mField, "a positive number of units a second"),
                };
            }
        }

        /// One condition, from what the command line named and what the view fixes. `stopFor`
        /// says which of the two wins and why.
        float hourFor(const std::optional<float>& given, const std::optional<float>& fixed)
        {
            return given.has_value() ? *given : fixed.value_or(sDefaultHour);
        }

        Rtx::Weather weatherFor(const std::optional<Rtx::Weather>& given, const std::optional<Rtx::Weather>& fixed)
        {
            return given.has_value() ? *given : fixed.value_or(sDefaultWeather);
        }
    }

    Stop stopFor(const View& view, const PlaceSky& given)
    {
        Stop stop{ .mPlace = view.mPlace, .mWhenAbsent = view.mWhenAbsent };
        if (view.mRoute.has_value())
            stop.mSchedule.mMotion = *view.mRoute;

        // **The cell where a view names no id**, because a report row and a hash file are keyed on
        // this and neither can be keyed on nothing.
        Place& place = stop.mPlace;
        if (place.mName.empty())
            place.mName = stopNameOf(place.mStand.mCell.getSpelling());

        place.mSky.mHour = hourFor(given.mHour, view.mPlace.mSky.mHour);
        place.mSky.mWeather = weatherFor(given.mWeather, view.mPlace.mSky.mWeather);
        place.mSky.mDay = given.mDay;
        if (given.mAir.has_value())
            place.mSky.mAir = given.mAir;

        return stop;
    }

    std::vector<View> loadViews(const std::filesystem::path& path)
    {
        return readViews(BlockFile::load(path));
    }

    std::vector<View> readViews(const BlockFile& file)
    {
        const std::span<const Block> blocks = file.getBlocks();

        // Collected and resolved afterwards, because a route and a likeness can point forwards: `to` and `like` may
        // name a view that has not been read yet.
        std::vector<Pending> ends;
        std::vector<Pending> speeds;
        std::vector<Pending> likes;

        std::vector<View> views;
        views.reserve(blocks.size());
        for (std::size_t at = 0; at < blocks.size(); ++at)
        {
            const Block& block = blocks[at];
            for (std::size_t before = 0; before < at; ++before)
                if (blocks[before].mName == block.mName)
                    file.refuseRepeat(block, blocks[before], "view");

            // `chooseViews` reads the word as every view, so a view of that name could never be
            // chosen alone.
            if (block.mName == "all")
                file.refuse(block.mLine, "\"all\" names every view and may not name one");

            View& view = views.emplace_back(View{ .mPlace = { .mName = block.mName } });
            for (const BlockField& field : block.mFields)
            {
                if (file.readPlace(field, view.mPlace))
                    continue;

                if (field.mName == "to")
                    ends.push_back(Pending{ .mView = at, .mField = &field });
                else if (field.mName == "speed")
                    speeds.push_back(Pending{ .mView = at, .mField = &field });
                else if (field.mName == "like")
                    likes.push_back(Pending{ .mView = at, .mField = &field });
                else
                    file.refuseUnknown(field, "view");
            }
        }

        if (views.empty())
            throw std::runtime_error(file.getSource() + " defines no views");

        // Before the cell is demanded and before a route is paired: a borrower takes both from what
        // it is like, and either check run first would reject a view that is about to be complete.
        resolveLikes(file, views, likes);

        for (std::size_t at = 0; at < views.size(); ++at)
        {
            if (views[at].mPlace.mStand.mCell.empty())
                file.refuse(blocks[at].mLine, std::format("view \"{}\" names no cell", views[at].mPlace.mName));

            // The body's own eye is put where a view's eye is, and one that names none leaves the
            // camera to the game, which would show no arms and say nothing.
            if (!views[at].mPlace.mStand.mArms.empty() && !views[at].mPlace.mStand.mEye.has_value())
                file.refuse(blocks[at].mLine, std::format("view \"{}\" names arms but no pos", views[at].mPlace.mName));
        }

        resolveRoutes(file, views, ends, speeds);
        return views;
    }

    const View* findView(const std::vector<View>& views, std::string_view name)
    {
        const auto found
            = std::find_if(views.begin(), views.end(), [&](const View& v) { return v.mPlace.mName == name; });
        return found == views.end() ? nullptr : &*found;
    }

    const View& requireView(const std::vector<View>& views, std::string_view name)
    {
        const View* view = findView(views, name);
        if (view == nullptr)
            throw std::runtime_error(std::format("no view is called \"{}\"; --list-views prints them", name));

        return *view;
    }

    std::vector<View> chooseViews(const std::vector<View>& views, const std::vector<std::string>& named)
    {
        // "all" is a name nothing may take, and it means every view; `bench` reaches this through a suite as well,
        // so the word has to mean the same on either road in. A list that names nothing, `--views=,`, is refused
        // rather than read as every view.
        if (named.empty())
            throw std::runtime_error("nothing to visit: no view was named");

        if (named.size() == 1 && named.front() == "all")
        {
            std::vector<View> every = views;
            for (View& view : every)
                view.mWhenAbsent = WhenAbsent::Skips;
            return every;
        }

        std::vector<View> chosen;
        chosen.reserve(named.size());
        for (const std::string& name : named)
        {
            const View& view = requireView(views, name);

            // A view named twice is one place visited twice under one name, and every table the
            // run writes by name — the frame hashes first — refuses it once written.
            if (findView(chosen, name) != nullptr)
                throw std::runtime_error("the view \"" + name + "\" is named twice");

            chosen.push_back(view);
        }

        return chosen;
    }
}
