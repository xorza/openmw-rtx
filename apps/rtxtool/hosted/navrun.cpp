#include "navrun.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <exception>
#include <format>
#include <limits>
#include <ostream>
#include <set>
#include <span>
#include <stdexcept>
#include <utility>

#include <glm/geometric.hpp>
#include <osg/Vec3f>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/statemanager.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwrender/renderer.hpp>
#include <apps/openmw/mwrender/rtx/rtxrenderer.hpp>
#include <apps/openmw/mwrender/rtx/rtxstart.hpp>
#include <apps/openmw/mwworld/cell.hpp>
#include <apps/openmw/mwworld/cellreflist.hpp>
#include <apps/openmw/mwworld/cellstore.hpp>
#include <apps/openmw/mwworld/datetimemanager.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <apps/openmw/mwworld/scene.hpp>
#include <apps/openmw/mwworld/store.hpp>
#include <apps/openmw/mwworld/worldmodel.hpp>
#include <apps/rtxtool/instruments/reportfile.hpp>
#include <components/common/language/result.hpp>
#include <components/common/math/math.hpp>
#include <components/convert/convert.hpp>
#include <components/crashcatcher/crashinstall.hpp>
#include <components/debug/debuglog.hpp>
#include <components/esm/coordinateconverter.hpp>
#include <components/esm/position.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loaddoor.hpp>
#include <components/esm3/loadpgrd.hpp>
#include <components/measures/constants.hpp>
#include <components/measures/worldposition.hpp>
#include <components/nav/navigator/navigator.hpp>
#include <components/nav/navigator/queries.hpp>
#include <components/nav/tile/buildsettings.hpp>
#include <components/nav/tile/recastparams.hpp>
#include <components/nav/types/agentbounds.hpp>
#include <components/nav/types/flags.hpp>
#include <components/nav/types/objectid.hpp>
#include <components/nav/types/status.hpp>
#include <components/settings/values.hpp>
#include <components/startup/logging.hpp>

#include "navcorpus.hpp"
#include "stager.hpp"
#include "worldbuild.hpp"

namespace RtxTool {
struct NavRun::Size {
    WalkerSize mSize{};
    Nav::AgentBounds mBounds;

    std::string_view getName() const { return nameOf(mSize); }

    /// What the navigator knows it by, which is no address, as the game's actors are.
    Nav::ObjectId getWalker() const { return Nav::ObjectId(static_cast<std::size_t>(mSize)); }
};

namespace {
/// How far off a creature told to travel still sets out: `AiTravel` stands still past 7168.
constexpr float sTravelled = 7000.0f;

/// How far over a leg the player hangs, out of its way.
constexpr float sPlayerAbove = 512.0f;

/// How many places are asked in one frame: a frame between two places walks the scene for nothing, and with none at
/// all the game would never let go of what it left.
constexpr std::size_t sPlacesAFrame = 10;

/// The nodes of `pathgrid` where they stand in the world.
std::vector<glm::vec3> nodesOf(const MWWorld::CellStore& cell, const ESM::Pathgrid& pathgrid) {
    const ESM::CoordinateConverter converter = ESM::makeCoordinateConverter(*cell.getCell());
    std::vector<glm::vec3> nodes;
    nodes.reserve(pathgrid.mPoints.size());
    for (const ESM::Pathgrid::Point& point : pathgrid.mPoints) {
        const ESM::Pathgrid::Point at = converter.toWorldPoint(point);
        nodes.emplace_back(static_cast<float>(at.mX), static_cast<float>(at.mY), static_cast<float>(at.mZ));
    }
    return nodes;
}

/// Each edge once: the content names one from both its ends.
std::set<GridEdge> edgesOf(const ESM::Pathgrid& pathgrid) {
    std::set<GridEdge> edges;
    for (const ESM::Pathgrid::Edge& edge : pathgrid.mEdges) {
        if (edge.mV0 != edge.mV1 && edge.mV0 < pathgrid.mPoints.size() && edge.mV1 < pathgrid.mPoints.size()) {
            edges.insert(
                GridEdge{ .mFrom = static_cast<std::uint32_t>(std::min(edge.mV0, edge.mV1)),
                    .mTo = static_cast<std::uint32_t>(std::max(edge.mV0, edge.mV1)) }
            );
        }
    }
    return edges;
}

/// The two of `nodes` furthest apart of those `edges` join, that a creature still travels between, or nothing where no
/// two are.
std::optional<GridEdge> findAcross(const std::span<const glm::vec3> nodes, const std::set<GridEdge>& edges) {
    std::vector<std::uint32_t> group(nodes.size());
    for (std::uint32_t i = 0; i < group.size(); ++i) {
        group[i] = i;
    }
    const auto rootOf = [&](std::uint32_t node) {
        while (group[node] != node) {
            node = group[node];
        }
        return node;
    };
    for (const GridEdge& edge : edges) {
        const std::uint32_t a = rootOf(edge.mFrom);
        const std::uint32_t b = rootOf(edge.mTo);
        group[std::max(a, b)] = std::min(a, b);
    }
    float furthest = 0.0f;
    std::optional<GridEdge> ends;
    for (std::uint32_t a = 0; a < nodes.size(); ++a) {
        for (std::uint32_t b = a + 1; b < nodes.size(); ++b) {
            const float apart = glm::length(nodes[a] - nodes[b]);
            if (apart > furthest && apart < sTravelled && rootOf(a) == rootOf(b)) {
                furthest = apart;
                ends = GridEdge{ .mFrom = a, .mTo = b };
            }
        }
    }
    return ends;
}

const ESM::Pathgrid* pathgridOf(const MWWorld::CellStore& cell) {
    const ESM::Pathgrid* const pathgrid
        = MWBase::Environment::get().getESMStore()->get<ESM::Pathgrid>().search(*cell.getCell());
    return pathgrid == nullptr || pathgrid->mEdges.empty() ? nullptr : pathgrid;
}

CellAddress addressOf(const MWWorld::CellStore& cell) {
    const MWWorld::Cell& record = *cell.getCell();
    return record.isExterior() ? CellAddress::exterior(record.getGridX(), record.getGridY())
                               : CellAddress::interior(record.getNameId());
}

/// The cell at `address`, and where a player is put in it.
std::pair<ESM::RefId, ESM::Position> findCell(const CellAddress& address) {
    MWBase::World& world = *MWBase::Environment::get().getWorld();
    ESM::Position position{};
    const ESM::RefId found = address.isExterior() ? world.findExteriorPosition(address.getSpelling(), position)
                                                  : world.findInteriorPosition(address.getSpelling(), position);
    return { found, position };
}

/// The middle of the three by three cells of the grid that `cell` is one of.
std::int32_t middleOf(const std::int32_t cell) {
    constexpr std::int32_t across = 2 * Constants::CellGridRadius + 1;
    const std::int32_t row = cell >= 0 ? cell / across : -((across - 1 - cell) / across);
    return row * across + Constants::CellGridRadius;
}

/// Lets every tile be built, so what is asked next is asked of the whole mesh.
void awaitMesh() {
    MWBase::World& world = *MWBase::Environment::get().getWorld();
    Nav::Navigator& navigator = *world.getNavigator();
    {
        Nav::SceneEdit edit = navigator.edit();
        navigator.update(edit, Convert::toOsg(placeOf(world.getPlayerPtr())));
    }
    // No hang, as long as it takes: a cold store builds here.
    const Crash::HangPause waiting;
    navigator.awaitAll();
}

/// Over the ground alone, without the links that carry the pathgrid's own edges into the mesh.
constexpr Nav::Flags sGround = Nav::Flag_walk | Nav::Flag_swim | Nav::Flag_openDoor;

/// Whether `walker` has a way between two places over what `flags` open, which goes into `way`.
bool hasWay(
    const Nav::AgentBounds& walker,
    const glm::vec3& from,
    const glm::vec3& to,
    const Nav::Flags flags,
    std::vector<osg::Vec3f>& way
) {
    const Nav::Navigator& navigator = *MWBase::Environment::get().getWorld()->getNavigator();
    return Nav::findPath(
               navigator, walker, { .mStart = Convert::toOsg(from), .mEnd = Convert::toOsg(to), .mInclude = flags }, way
           )
               .mStatus
        == Nav::Status::Success;
}

/// Whether `way` leads from one place to the other without going round.
bool leadsStraight(const std::span<const osg::Vec3f> way, const glm::vec3& from, const glm::vec3& to) {
    float length = 0.0f;
    for (std::size_t i = 1; i < way.size(); ++i) {
        length += glm::length(Convert::toGlm(way[i] - way[i - 1]));
    }
    return isDirect(length, glm::length(to - from));
}

/// A name a section may have, out of a cell's.
std::string sectionOf(const CellAddress& cell, const std::string_view leg) {
    return std::format("{}, {}", cell.getSpelling(), leg);
}
} // namespace

NavRun::NavRun(Threads::ThreadSystem& threads, Disk::FileSystem& disk, const SessionRequest& request, NavAsk ask)
    : mThreads(threads)
    , mDisk(disk)
    , mInstalled{ .mSetup = request.rendererSetup(), .mRun = *this }
    , mStep(request.mStep)
    , mSaves(request.mSaves)
    // Without a store the game prepares no mesh, which nothing here asks.
    , mStores(ask.mMode == NavMode::Tiles || ask.mMode == NavMode::Build ? std::nullopt : request.mStores)
    , mSeed(request.mRandomSeed)
    , mAsk(std::move(ask)) {}

std::unique_ptr<MWRender::Renderer> NavRun::createRenderer(const MWRender::RendererSpec& spec) {
    Crash::annotate("renderer", MWRender::sRayTracerName);
    return std::make_unique<MWRender::RtxRenderer>(spec, &mInstalled);
}

void NavRun::beforeFrame() {
    if (mDone || !Staging::isPlaying()) {
        return;
    }
    Staging::closeMenus();

    try {
        if (!mBegan) {
            mBegan = true;
            begin();
            return;
        }
        if (goOn()) {
            return;
        }
        mDone = true;
    } catch (const std::exception& failure) {
        // The engine goes on after what leaves here, and would come back to the same place for ever.
        Log(Debug::Error) << "The navigator's run ends at " << mAt << ": " << failure.what();
    }
    MWBase::Environment::get().getStateManager()->requestQuit();
}

void NavRun::begin() {
    MWBase::World& world = *MWBase::Environment::get().getWorld();
    if (world.getNavigator() == nullptr || !Settings::navigator().mEnable) {
        throw std::runtime_error("the navigator is off");
    }
    // The player hangs over what is tried, and nothing there may end the game.
    if (!world.getGodModeState()) {
        world.toggleGodMode();
    }
    if (world.toggleCollisionMode()) {
        world.toggleCollisionMode();
    }

    if (mAsk.mMode == NavMode::Tiles || mAsk.mMode == NavMode::Build) {
        return;
    }
    if (mAsk.mMode == NavMode::Walkers) {
        for (const Walk& walk : mAsk.mList.mWalks) {
            if (mAsk.mOnly.empty() || walk.mCell == mAsk.mOnly) {
                mLegs.push_back(walk);
            }
        }
        if (mAsk.mOnly.empty()) {
            for (const CellAddress& cell : mAsk.mList.mCells) {
                addLegsOf(cell);
            }
        } else {
            addLegsOf(mAsk.mOnly);
        }
        return;
    }

    if (!mAsk.mBegun.empty()) {
        if (const Result<void, std::string> begun = writeReport(mDisk, mAsk.mBegun, {}); !begun.isOk()) {
            throw std::runtime_error(begun.error());
        }
    }

    // A still world: what is asked is the content's, with its people where it puts them.
    world.getTimeManager()->setSimulationTimeScale(0.0f);
    if (!mAsk.mOnly.empty()) {
        mPlaces.push_back(mAsk.mOnly);
        return;
    }
    const MWWorld::Store<ESM::Pathgrid>& pathgrids = world.getStore().get<ESM::Pathgrid>();
    const MWWorld::Store<ESM::Cell>& cells = world.getStore().get<ESM::Cell>();
    std::set<std::pair<std::int32_t, std::int32_t>> middles;
    for (auto cell = cells.extBegin(); cell != cells.extEnd(); ++cell) {
        if (const ESM::Pathgrid* const pathgrid = pathgrids.search(*cell);
            pathgrid != nullptr && !pathgrid->mEdges.empty()) {
            middles.emplace(middleOf(cell->mData.mX), middleOf(cell->mData.mY));
        }
    }
    for (const auto& [x, y] : middles) {
        mPlaces.push_back(CellAddress::exterior(x, y));
    }
    for (auto cell = cells.intBegin(); cell != cells.intEnd(); ++cell) {
        if (const ESM::Pathgrid* const pathgrid = pathgrids.search(*cell);
            pathgrid != nullptr && !pathgrid->mEdges.empty()) {
            mPlaces.push_back(CellAddress::interior(cell->mName));
        }
    }
    std::vector<CellAddress> share;
    for (std::size_t i = mAsk.mPart.mIndex; i < mPlaces.size(); i += mAsk.mPart.mOf) {
        share.push_back(std::move(mPlaces[i]));
    }
    mPlaces = std::move(share);
}

bool NavRun::goOn() {
    switch (mAsk.mMode) {
        case NavMode::Edges:
            for (std::size_t i = 0; i < sPlacesAFrame; ++i) {
                if (!askNext()) {
                    return false;
                }
            }
            return true;
        case NavMode::Walkers:
            return walkNext();
        case NavMode::Tiles:
            mTiles = gatherCorpus(mThreads, mAsk.mOnly, mAsk.mEvery);
            return false;
        case NavMode::Build:
            // Or the navigator's own threads build beside it.
            awaitMesh();
            mBuild = buildWorld(mThreads, mDisk, mAsk.mOnly, mAsk.mEvery, mAsk.mStore);
            return false;
        case NavMode::Join:
            break;
    }
    return false;
}

bool NavRun::askNext() {
    if (mAt == mPlaces.size()) {
        return false;
    }
    const CellAddress& place = mPlaces[mAt];
    ++mAt;

    MWBase::World& world = *MWBase::Environment::get().getWorld();
    const auto [found, position] = findCell(place);
    if (found.empty()) {
        Log(Debug::Warning) << "No cell is called \"" << place.getSpelling() << "\", passed over";
        return true;
    }
    // The mesh is built about the player's body.
    world.changeToCell(found, position, true);

    // Outdoors every actor paths at one size, a person's; indoors each at its own.
    std::vector<Size> sizes;
    if (place.isExterior()) {
        sizes.push_back(
            Size{ .mSize = WalkerSize::Person, .mBounds = world.getPathfindingAgentBounds(world.getPlayerConstPtr()) }
        );
    } else {
        for (const WalkerSize size : { WalkerSize::Smallest, WalkerSize::Person, WalkerSize::Largest }) {
            if (const std::optional<WalkerChoice::Chosen> chosen = mChoice.choose(size); chosen.has_value()) {
                sizes.push_back(Size{ .mSize = size, .mBounds = chosen->mBounds });
            }
        }
    }

    Nav::Navigator& navigator = *world.getNavigator();
    std::erase_if(sizes, [&](const Size& size) { return !navigator.setWalker(size.getWalker(), size.mBounds); });
    awaitMesh();
    for (const MWWorld::CellStore* const cell : MWBase::Environment::get().getWorldScene()->getActiveCells()) {
        if (mAsk.mOnly.empty() || addressOf(*cell) == mAsk.mOnly) {
            const ESM::Pathgrid* const pathgrid = pathgridOf(*cell);
            if (pathgrid == nullptr) {
                continue;
            }
            const std::size_t first = mRecord.mEdges.size();
            for (const Size& size : sizes) {
                mRecord.mEdges.push_back(askCell(*cell, *pathgrid, size));
            }
            for (std::size_t small = 0; small < sizes.size(); ++small) {
                for (std::size_t large = 0; large < sizes.size(); ++large) {
                    if (small != large) {
                        const std::array asked{ mRecord.mEdges[first + small], mRecord.mEdges[first + large] };
                        askCrossed(*cell, *pathgrid, sizes[small], sizes[large], asked);
                    }
                }
            }
        }
    }
    for (const Size& size : sizes) {
        navigator.removeWalker(size.getWalker());
    }

    if (mAt % 100 == 0) {
        Startup::getRawStdout() << std::format("  {} of {} places\n", mAt, mPlaces.size()) << std::flush;
    }
    return true;
}

EdgesAsked NavRun::askCell(const MWWorld::CellStore& cell, const ESM::Pathgrid& pathgrid, const Size& size) {
    EdgesAsked asked{ .mCell = addressOf(cell).getSpelling(),
        .mWalker = std::string(size.getName()),
        .mHalfExtents = Convert::toGlm(size.mBounds.mHalfExtents) };
    const std::vector<glm::vec3> nodes = nodesOf(cell, pathgrid);
    std::vector<osg::Vec3f> way;
    const auto ask
        = [&](const NavQuestion question, const glm::vec3& from, const glm::vec3& to, const Nav::Flags flags) {
              const std::chrono::steady_clock::time_point begun = std::chrono::steady_clock::now();
              const bool found = hasWay(size.mBounds, from, to, flags, way);
              mQuestions.add(size.getName(), question, std::chrono::steady_clock::now() - begun);
              return found;
          };
    const std::set<GridEdge> edges = edgesOf(pathgrid);
    for (const GridEdge& edge : edges) {
        const glm::vec3& from = nodes[edge.mFrom];
        const glm::vec3& to = nodes[edge.mTo];
        ++asked.mAsked;
        if (!ask(NavQuestion::Edge, from, to, sGround)) {
            asked.mGround.mLost.push_back(edge);
        } else if (!leadsStraight(way, from, to)) {
            asked.mGround.mRound.push_back(edge);
        }
    }
    EdgesFailed& linked = asked.mLinked.emplace();
    for (const GridEdge& edge : asked.mGround.mLost) {
        const glm::vec3& from = nodes[edge.mFrom];
        const glm::vec3& to = nodes[edge.mTo];
        if (!ask(NavQuestion::Linked, from, to, sGround | Nav::Flag_usePathgrid)) {
            linked.mLost.push_back(edge);
        } else if (!leadsStraight(way, from, to)) {
            linked.mRound.push_back(edge);
        }
    }
    // After them, as the first question of a mesh numbers its islands.
    if (const std::optional<GridEdge> ends = findAcross(nodes, edges); ends.has_value()) {
        ask(NavQuestion::Across, nodes[ends->mFrom], nodes[ends->mTo], sGround);
    }
    return asked;
}

void NavRun::askCrossed(
    const MWWorld::CellStore& cell,
    const ESM::Pathgrid& pathgrid,
    const Size& small,
    const Size& large,
    const std::span<const EdgesAsked> asked
) {
    const std::vector<glm::vec3> nodes = nodesOf(cell, pathgrid);
    const Nav::BuildSettings& settings = MWBase::Environment::get().getWorld()->getNavigator()->getSettings().mRecast;
    // Where the larger stands or swims deeper than this the smaller swims over it, and the two have no place in common.
    const float deepest = cell.getCell()->hasWater() ? cell.getWaterLevel() - Nav::getSwimDepth(small.mBounds, settings)
                                                     : std::numeric_limits<float>::lowest();
    std::vector<osg::Vec3f> way;
    for (EdgeNoted& crossed : findCrossed(asked)) {
        if (crossed.mWalker != small.getName()) {
            continue;
        }
        const glm::vec3& from = nodes[crossed.mEdge.mFrom];
        const glm::vec3& to = nodes[crossed.mEdge.mTo];
        if (!hasWay(large.mBounds, from, to, sGround, way)) {
            throw std::logic_error("a way that was there a moment ago is gone");
        }
        const glm::vec3 begin = Convert::toGlm(way.front());
        const glm::vec3 end = Convert::toGlm(way.back());
        if (std::min(begin.z, end.z) >= deepest && !hasWay(small.mBounds, begin, end, sGround, way)) {
            mRecord.mCrossed.push_back(std::move(crossed));
        }
    }
}

namespace {
/// A walker carries no key, and a lock on the way would hide whatever lies behind it.
void unlockDoors(MWWorld::CellStore& cell) {
    cell.forEachType<ESM::Door>([](const MWWorld::Ptr& door) {
        door.getCellRef().unlock();
        door.getCellRef().setTrap(ESM::RefId());
        return true;
    });
}
} // namespace

void NavRun::addLegsOf(const CellAddress& address) {
    const auto [found, position] = findCell(address);
    const MWWorld::WorldModel& model = *MWBase::Environment::get().getWorldModel();
    const MWWorld::CellStore* const cell = found.empty() ? nullptr : model.findCell(found);
    const ESM::Pathgrid* const pathgrid = cell == nullptr ? nullptr : pathgridOf(*cell);
    if (pathgrid == nullptr) {
        Log(Debug::Warning) << "\"" << address.getSpelling() << "\" has no pathgrid to walk";
        return;
    }
    const std::vector<glm::vec3> nodes = nodesOf(*cell, *pathgrid);

    const auto add = [&](std::string name, const glm::vec3& from, const glm::vec3& to) {
        mLegs.push_back(
            Walk{ .mName = std::move(name),
                .mCell = address,
                .mWalker = std::string(nameOf(WalkerSize::Person)),
                .mFrom = from,
                .mTo = to }
        );
    };

    // Where a door lands is said by the door on its other side.
    std::set<ESM::RefId> beyond;
    for (const MWWorld::LiveCellRef<ESM::Door>& door : cell->getReadOnlyDoors().mList) {
        if (door.mRef.getTeleport()) {
            beyond.insert(door.mRef.getDestCell());
        }
    }
    std::uint32_t landings = 0;
    for (const ESM::RefId& other : beyond) {
        const MWWorld::CellStore* const outside = model.findCell(other);
        if (outside == nullptr) {
            continue;
        }
        for (const MWWorld::LiveCellRef<ESM::Door>& door : outside->getReadOnlyDoors().mList) {
            if (!door.mRef.getTeleport() || door.mRef.getDestCell() != found) {
                continue;
            }
            const glm::vec3 landing = Convert::toGlm(door.mRef.getDoorDest().asVec3());
            const auto nearest = std::ranges::min_element(nodes, {}, [&](const glm::vec3& node) {
                return Common::length2(node - landing);
            });
            ++landings;
            add(sectionOf(address, std::format("door {}", landings)), landing, *nearest);
        }
    }

    if (const std::optional<GridEdge> ends = findAcross(nodes, edgesOf(*pathgrid)); ends.has_value()) {
        add(sectionOf(address, "across"), nodes[ends->mFrom], nodes[ends->mTo]);
    }
}

bool NavRun::walkNext() {
    if (mWalker.has_value()) {
        if (mWalker->get().isEmpty()) {
            throw std::runtime_error("the walker of \"" + mLegs[mAt - 1].mName + "\" is gone");
        }
        std::optional<Walker::Ended> ended = mWalker->step(MWBase::Environment::get().getFrameDuration());
        if (!ended.has_value()) {
            return true;
        }
        const std::string came = describeEnd(*ended);
        Startup::getRawStdout()
            << (ended->mEnd == WalkEnd::Arrived ? std::format("  {}: {}\n", ended->mWalk.mName, came)
                                                : describeWalk(ended->mWalk, came))
            << std::flush;
        mWalks.push_back(
            WalkMet{ .mName = std::move(ended->mWalk.mName),
                .mEnd = ended->mEnd,
                .mSeconds = ended->mSeconds,
                .mOrigin = std::string(ended->mOrigin.has_value() ? nameOf(*ended->mOrigin) : "none") }
        );
        mWalker->remove();
        mWalker.reset();
        return true;
    }

    if (mAt == mLegs.size()) {
        return false;
    }
    const Walk& leg = mLegs[mAt];
    ++mAt;

    MWBase::World& world = *MWBase::Environment::get().getWorld();
    const auto [found, position] = findCell(leg.mCell);
    const std::optional<WalkerChoice::Chosen> who = mChoice.choose(leg.mWalker);
    if (found.empty() || !who.has_value()) {
        Log(Debug::Warning) << "\"" << leg.mName << "\" is passed over: the content has no such "
                            << (found.empty() ? "cell" : "walker");
        return true;
    }
    world.changeToCell(found, position, true);
    world.moveObject(
        world.getPlayerPtr(), Measures::WorldPosition(glm::dvec3(leg.mFrom + glm::vec3(0.0f, 0.0f, sPlayerAbove)))
    );
    unlockDoors(*world.getPlayerPtr().getCell());
    // Each leg by itself draws what it would alone.
    Staging::seedRandom(mSeed);

    mWalker.emplace(who->mId, leg.mFrom);
    awaitMesh();
    mWalker->send(leg);
    return true;
}
} // namespace RtxTool
