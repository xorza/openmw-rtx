# Review: the ray-traced renderer, the fork's whole diff with upstream

`6641afc7ee`, 2026-12-06. Scope: `components/rtx`, `components/rtxvulkan`, `components/myguirtx`,
`components/contentstore`, the seam and `rtx/` in `apps/openmw/mwrender`, the upstream changes `.notes/UPSTREAM.md`
records, `apps/rtxtool`, `apps/rtxbuild`, `tools/omw`, and their tests: 165k lines of product code and 118k of tests.

How it was read: by area in six passes, every header and the source of every type that owns data or runs on a frame or
a load; the module graph built from the includes of all 1,057 files; the three test binaries run once for timings.
Where a pass sampled instead of reading whole, no finding here rests on what was not read: the bodies of `image/`,
`preprocess/shape/`, `environment/`, `spirv/`, `display/`, most of `world/`'s sources, the GLSL of the secondary
libraries, and most test bodies. A finding is **confirmed** where the code path was read hop by hop and **plausible**
where one step still needs a run, which its item names.

Tests: 3,307 + 696 + 544 pass. The slowest test of the fork's is 594 ms and the slowest binary 20 s, so the speed rule
holds and no item below is about test time.

# Part one: proposal

## Root causes

1. **One fact is held in several copies kept level by hand.** A reference's state on every placement of every part of
   it; what stands in a texture slot as two enums mapped three ways; a material's maps listed three times; a fog
   volume's eleven images stated in eight places; a budget limit in two members; a track's eyes in its keys and in its
   path; three sprite counts of which one statement cleared two. The copies are level today, and each new field is an
   edit in four to eight places of which some fail silently. Bugs it has already caused: the air traced for pictures
   that draw no sprites, two counters printed and never counted, two tables once left out of a byte count.
2. **A lifecycle is written as loose fields, and what one call needs or yields is parked on a long-lived object.** The
   harness's run is five fields that allow sixty-four states for five real ones, with five ways out of a stop and one
   of them closing its instruments. A walk is told its eye, its clock and its jumps through setters around the call.
   A hand-over's results are read back through getters. The top level's skip, update or build is five members read in
   four functions. Residency's "one frame open" is where two lines stand in a 1,400-line file. Six of the harness's
   bugs and two of the game side's are exits or steps nobody owned.
3. **A rule lives inside an object that needs a device, a world or a thread, so no test states it.** The order of a
   run's stops, the arena's cap, the wait at a change of cells, the top level's mode, the placer's size rule, who rings
   the water: each is correct as read and held by harness runs alone. Every bug in this review sat in such a place.
4. **A contract is kept in one layer and assumed by the next.** `adopt` answers "no row" and its caller stands the
   part; `holds` calls a short file missing and `writeFile` calls it written; a buffer class is an assert at one end
   and a checked bound at the other; a chain key's life is read off a reference count nobody owns; a checkpoint's
   storage is safe by a frame slot's wait and was lent to an owner with no slot.
5. **A place still travels as a bare float vector off the typed path.** `Misc::WorldPosition` holds the physics'
   hand-over and one seam call. The debug lines, the wait's eye and the frame's eye are `osg::Vec3f`, and the first of
   them is drawn against an origin it was never laid about.
6. **A mechanism was removed and its vocabulary stayed; a class was cut in parts and the seams stayed.** Mapped writes
   left a buffer kind, waits and comments behind. The extractor's split left a callback cycle, a job in the wrong
   part and a class with nothing in it. The seam mirrors upstream's event list where a frame fact would do.

## Target

What follows changes; every type not named here stays as it is.

### Data structures

#### The harness's run

```cpp
// apps/rtxtool/model/runphase.hpp
struct AwaitingStop { std::size_t mNext; };
struct Running      { std::size_t mStop; };
struct Probing      { std::size_t mStop; std::uint32_t mSample; };
struct Done         {};
using RunPhase = std::variant<AwaitingStop, Running, Probing, Done>;

enum class StopEnd : std::uint8_t { Measured, PassedOver, Failed };

class RunSequence
{
public:
    explicit RunSequence(WhenAStopFails whenAStopFails);
    const RunPhase& getPhase() const;
    const Running* running() const;
    void adopted(std::size_t stops);
    void began(std::size_t stop);
    void ended(StopEnd how, std::optional<std::uint32_t> probe);
    void probed();
    void abandoned();
private:
    RunPhase mPhase = AwaitingStop{ 0 };
    std::optional<std::size_t> mStops;
    WhenAStopFails mWhenAStopFails;
};
```

Where a run stands, and the only writer of it. Invariant: a transition exists only from a phase that has it, held by
`std::visit` over the variant and an assert in each member; no world, so `RtxRunSequenceTest` drives every row of the
table. The count arrives one way, `adopted`, once, before the first `began`: `Session::adoptStops` calls it for a run
that states its stops and for a tour that plans them. `adopted(0)` is `Done`. `ended(Failed, …)` is `Done` under
`WhenAStopFails::EndsTheRun` and the next stop otherwise; a probe is legal after `Measured` alone.

```cpp
// apps/rtxtool/session.hpp
class Session
{
    void adoptStops(std::vector<Stop> stops, const Rtx::FrameExtents& traced, Rtx::UpscalerInput input);
    const SessionRequest mRequest;
    std::vector<Stop> mStops;
    RunSequence mSequence;
    std::optional<Staging::Hold> mHold;
};

// apps/rtxtool/model/runrecord.hpp
void RunRecord::begin(const SessionRequest& request, const std::optional<Platform::Process::MachineStalls>& machine);
void RunRecord::expect(std::span<const Stop> stops, const SessionRequest& request);

// apps/rtxtool/measurer.hpp
BenchPlace Measurer::finish(const Stop& stop, const MWRender::FrameContext& context,
    const MWRender::FrameReport& report, float travelled, StopWriter& writer);
void Measurer::leave();

// apps/rtxtool/model/measurewindow.hpp
std::optional<bool> MeasureWindow::takePendingCrossing();
```

`adoptStops` is the one door the stops come through, as the renderer is made for a run that states them and where
the world first stands for a tour: it asks `refusalUnder`, settles the lengths, calls `RunRecord::expect` and both
reserves, once. `mRequest` is `const`, so nothing rewrites it under `Measurer`'s reference. `RunRecord::begin` takes
the machine's baseline once; `expect` holds what depends on the stops. `RunRecord::save` writes the header with the
first place or at `finish`, never before.

A stop the measurer began ends one of two ways: `finish`, as now, for a stop that measured, or `leave` for one that
failed or was abandoned after `begin`. Both end in one private closing that stops the card watch, the thread counters
and the perf fifo, and `begin` asserts the stop before was closed, so a way out that forgets is loud at the next stop.
`finish` counts `takePendingCrossing` at the last frame's own time. The refused-texture mark is read at the stop's
first frame (`scene.refusals().count()` in `Measurer::frame`) and no longer carried from the stop before, so no way
out has to advance it. `Session` ends a stop in three places and each tells the sequence how:

- `beginStop`, the staging refused: nothing began; `mSequence.ended(PassedOver, {})`.
- `frame`, `Verdict::Failed`: `mMeasurer.leave()`, the failure recorded, `mSequence.ended(Failed, {})`.
- `endStop`: `mMeasurer.finish(…)`, the place recorded, then `ended(Failed, {})` where the measurer names a failure
  and `ended(Measured, probe)` otherwise.

`abandon` calls `leave` where a stop is running and unfinished, then `mSequence.abandoned()`.

#### The harness's nouns

```cpp
// apps/rtxtool/model/place.hpp
struct PlaceSky { std::optional<float> mHour; std::optional<std::int32_t> mDay;
                  std::optional<Rtx::Weather> mWeather; std::optional<Rtx::AirClock> mAir; };
struct Place    { std::string mName; std::string mNote; Stand mStand; PlaceSky mSky; };

// apps/rtxtool/model/viewfile.hpp
struct View { Place mPlace; std::optional<Route> mRoute; WhenAbsent mWhenAbsent = WhenAbsent::Fails; };
std::vector<View> readViews(const BlockFile& file);
Stop stopFor(const View& view, const PlaceSky& given);

// apps/rtxtool/model/benchspec.hpp
struct Frames { std::uint32_t mCount; };
struct Seconds { float mSeconds; };
struct UntilClosed {};
using BenchSpan = std::variant<Frames, Seconds, UntilClosed>;

// apps/rtxtool/model/benchrun.hpp
struct Stands {};
using Motion = std::variant<Stands, Route, CameraTrack>;
struct Schedule { Motion mMotion; /* mSpec, mAccumulate, mHeld and the rest as now */ };
struct Stop { Place mPlace; StopSky mSky; Schedule mSchedule; Actions mActions; WhenAbsent mWhenAbsent; };

// apps/rtxtool/model/camerapath.hpp
struct PathPoint { Misc::WorldPosition mEye; bool mRests = false; };
class CameraPath { public: explicit CameraPath(std::span<const PathPoint> points); /* at, getLength, restsAt */ };

// apps/rtxtool/model/cameratrack.hpp
struct KeyTiming { double mFrame; osg::Vec3f mRotation; float mHour; Rtx::Weather mWeather; double mSpeed; };
class CameraTrack { public: CameraTrack(CameraPath path, std::span<const KeyTiming> timings, Cruise, SkyRun); };
```

A `Place` is where and under what sky; a `View`, a film key's place, a finding's place, the standing note and where a
run was left are each a `Place`, and only a `Stop` carries a schedule and actions. `chooseViews` answers views, and
marks the ones it chose by "every view" `WhenAbsent::Skips`. `Motion` and `BenchSpan` make a stop with a route and a
track, or a span of frames and seconds, unrepresentable; `BenchSpan::getFrames`, `empty` and `isUntilClosed` stay, as
visits. The path owns where a key stands and the timings say when: `CameraTrack`'s constructor asserts one timing a
path point, and no leg or take carries the eyes twice. `StopSky` keeps what only a run has (`mTurnThrough`,
`mClockTimes`) beside a `PlaceSky`.

```cpp
// apps/rtxtool/plans.hpp
struct FilmRun  { HostedRun mRun; FilmPlan mPlan; std::filesystem::path mFrames; };
struct NoiseRun { HostedRun mRun; NoisePlan mPlan; };
FilmRun planFilmRun(const Command& command, Framed framed);
NoiseRun planNoiseRun(const Command& command, Framed framed);
struct HostedRun { /* as now, and */ bool mGroundcover; std::optional<WindowBounces> mBounces;
                   std::optional<std::chrono::seconds> mHangLimit; TransparentHugePages mHugePages; };
```

Every verb's plan is a pure function of the line in the library; `runHosted` makes every folder a run writes into and
`applyHostedSettings` is the one writer of the settings registry.

#### The game side

```cpp
// apps/openmw/mwrender/rtx/contentpipeline.hpp
class ContentPipeline
{
public:
    ContentPipeline(const std::optional<std::filesystem::path>& store, std::size_t hands);
    void attach(Resource::ResourceSystem& resources);
    ContentStore::Store* getStore();
    Rtx::TextureHands& getHands();
    Rtx::BufferPool& getPool();
};

// apps/openmw/mwrender/rtx/standwait.hpp
class StandWait
{
public:
    struct Covered { Rtx::WorldLack mLack; Rtx::WorldLack mNearLack; };
    enum class Next : std::uint8_t { Whole, CoverAgain, AwaitCell, GaveUp };
    explicit StandWait(std::chrono::steady_clock::duration patience);
    bool begin(const Covered& first, std::chrono::steady_clock::time_point now);
    Next covered(const Covered& after, std::chrono::steady_clock::time_point now);
    Rtx::JobProgress getProgress() const;
    Rtx::CrossingHold getHold(std::chrono::steady_clock::time_point now) const;
};

// components/rtx/view/offscreentrace.hpp
struct PictureHost { PictureRenderer& mRenderer; Residency& mResidency; TextureFeed& mFeed;
                     SceneIdentities& mIdentities; WalkContext& mWalks; };
OffscreenTrace(const PictureHost& host, const ViewRequest& request);
```

`ContentPipeline` is pinned and declares the store, the kept sources, the two derivations, the hands and what was
handed to the managers in the one order they are made and ended in; `attach` is called once and asserts it.
`StandWait` is the wait's rule with no device and no clock of its own. The caller covers a frame and hands what it
left: `mLack` for the tier the change waits on (its `mArriving` set where the whole reach is waited for and the
hand-over did more than place) and `mNearLack` by the game's own near rule. What is left is nought where
`mLack.isWhole()`, `Rtx::WorldLack`'s one statement of it, and else its cells and missing residents, one at the
least. `begin` takes the first cover and answers whether there is anything to wait for; `covered` answers `Whole`,
`GaveUp` once `patience` has passed since the count last fell, `AwaitCell` where this cover came no nearer than the
one before, and `CoverAgain` otherwise. The screen's own patience a call stays the caller's loop. It counts its
covers and keeps when the near rule first stood, which `getHold` reports.
`PictureHost` holds references, so a picture cannot be made before the residency and the hands exist;
`WalkContext` keeps `mTraversals` and `mContent` and loses its two pointers, and `SceneExtractor::getContext` goes.

```cpp
// apps/openmw/mwrender/waterwakes.hpp, a member of FrameDescriber
struct WaterRing { osg::Vec2d mAt; float mSize = 0.0f; };
class WaterWakes
{
public:
    void add(const MWWorld::Ptr& actor);
    void remove(const MWWorld::Ptr& actor);
    void updatePtr(const MWWorld::Ptr& old, const MWWorld::Ptr& updated);
    void removeCell(const MWWorld::CellStore& cell, const MWWorld::Ptr& player);
    void strike(const Misc::WorldPosition& at);
    template <std::predicate<const MWWorld::ConstPtr&> Wades>
    std::span<const WaterRing> decide(const WaterState& water, bool simulated, Wades wades);
};

// apps/openmw/mwrender/sceneframe.hpp
struct SceneFrame { /* as now, and */ std::span<const WaterRing> mRings{}; };

// apps/openmw/mwrender/worldchange.hpp, framedescriber.hpp
struct WorldChanged { /* as now */ Misc::WorldPosition mPosition; };
struct FrameSources { /* as now */ Misc::WorldPosition mEyePosition; };
bool WaterState::isUnderwater(double height) const;

// apps/openmw/mwrender/rtx/debugwalk.hpp
Rtx::DebugLines DebugWalk::walk(osg::Node& root, std::uint32_t view, const Rtx::SceneOrigin& origin);
// components/rtx/frame/debuglines.hpp: DebugVertex::mPosition is about the frame's origin, and says so
```

The game decides a frame's rings once, above the seam, on the main thread before the frame is described; the frame
carries them, and `addWaterRippleEmitter`, `removeWaterRippleEmitter` and `emitWaterRipple` leave
`MWRender::Renderer`. `updatePtr` is what today's list never hears; the player's handle is renewed by
`RenderingManager::setupPlayer`, which removes and adds it at every change, so the walk's own refresh of it goes.
`decide` presses a ring at each kept actor's `getWorldPosition()` for which `wades` answers, and at each strike near
enough the surface (`strikesWater`), and clears the strikes; a frame the simulation stood still on decides none and
keeps its strikes, and hidden water drops them, as `RippleEmitters::update` does now. `RenderingManager` hands `wades`
as `isWading` over its world; a test hands a lambda, since `MWBase::World` is 188 pure virtuals no fake stands in for.
`WaterRing` is the seam's own type and not `Rtx::RippleImpulse`: `sceneframe.hpp` includes nothing of the core, and
the ray tracer copies one into the other. The debug walk accumulates in `osg::Matrixd` and lays each vertex with
`origin.about(Misc::WorldPosition(...))`, the one narrowing every drawn place takes.

#### The mirror and the ring

```cpp
// components/rtx/mirror/sceneextractor.hpp
struct WalkTold { std::size_t mFrame = 0; std::optional<ViewBasis> mEye; std::span<const std::uint64_t> mJumped; };

class WorldWalk
{
public:
    ExtractionStats end();
};

class SceneExtractor
{
public:
    void stepClock(double seconds, double step);
    ExtractionStats extract(const osg::Node& node, const osg::Matrixd& place, std::size_t anchor, const WalkTold& told);
    ExtractionStats extractPrecipitation(const osg::Node* fall, const Misc::WorldPosition& eye, std::size_t anchor,
        const WalkTold& told);
    [[nodiscard]] WorldWalk beginWorld(const osg::Node& root, std::size_t anchor, const WalkTold& told);
    void detach();
};

// components/rtx/mirror/statesetanimator.hpp
class StateSetAnimator
{
public:
    Animation animate(osg::Node& node, std::size_t placement, osg::NodeVisitor* visitor);
    std::span<const Flipbook> flipbooks() const;
    void retire(Released& released);
    void reserve(std::size_t placements);
    std::uint32_t getPastRoom() const;
};

// components/rtx/mirror/chainkeys.hpp: keyOf as now, and
void ChainKeys::hold(const osg::StateSet* key);
void ChainKeys::drop(const osg::StateSet* key);

// components/rtx/renderer/sceneuploader.hpp
SceneUpload handScene(SceneHolder& scenes, const SceneHanding& handing);

// components/rtx/renderer/residency.hpp
struct HandedOver { DeviceEpoch mEpoch; std::span<const Refusal> mRefused;
                    std::span<const StandingChange> mTextures; std::span<const StructureStandingChange> mMeshes;
                    std::uint32_t mLevelSteps; std::uint32_t mMeshesRoomless; std::uint32_t mMeshesRoomlessLarge; };
HandedOver Residency::handOver(const HandOver& what);

// components/rtx/mirror/cells/celltable.hpp
std::optional<std::size_t> CellTable::findOwed(ReadKind kind, const CellTarget& target) const;
```

A walk's inputs are read at its call: `WalkTold` replaces `setEye`, `setJumped` and `setSimulationTime`, and no span
outlives the call that borrowed it. `WorldWalk` is the world's walk as a scope its owner sequences:
`WorldMirror::mirror` opens it, calls `CellStreamer::collect(frame, eye)` and ends it, and `WorldMirror::detach` calls
`CellStreamer::releaseHolds` ahead of `SceneExtractor::detach`, so the extractor names no `CellStreamer`. The ring
keeps the `SceneAdopter&` it is built with, which `WorldMirror`, pinned, wires to its extractor;
`CellStreamer::adoptsThrough` goes. `end` thaws, flushes the emitters and makes the glows' lamps; the extractor's
phase asserts that `retire` follows an `end`. `ChainKeys::keyOf` finds or makes a key and takes no hold;
`MaterialResolver` and `EmitterResolver` call `hold` where they file a key and `drop` where they let one go, a pair
holds the key above it, and `retire` erases what neither the epoch nor a hold keeps, as `Kept::retire` does.
`HandedOver` is what one hand-over yielded, and `ResidencyReport` keeps only what is a frame's. `Residency::openFrame`
asserts no frame is open and `closeFrame` that one is.

```cpp
// components/rtx/mirror/cells/held.hpp
struct ReferenceFlags { bool mDisabled = false; bool mBlacklisted = false; bool mAway = false; };

struct HeldReference
{
    ESM::RefNum mRefNum;
    std::uint32_t mGate = Terrain::sNoGate;
    ReferenceFlags mSaid;
    float mRadius = 0.0f;
    const PreparedModel* mModel = nullptr;
    std::uint32_t mFirst = 0;
    std::uint16_t mCount = 0;
    osg::Matrixf mContent;
    std::optional<std::uint32_t> mLight;
};

struct Placement
{
    Stood mStood;
    std::uint32_t mReference = 0;
    std::uint16_t mPart = 0;
    NightDayModes mModes;
};

struct HeldCell
{
    std::vector<HeldReference> mReferences;
    std::vector<Placement> mPlacements;
    std::vector<std::uint32_t> mByRefNum;
    std::vector<std::uint32_t> mByGate;
    /* mTurned, mShown, mModels, mGround, mLights, the asks: as now */
};
```

One row a reference, in the reader's order (largest radius first), and its placements the run
`[mFirst, mFirst + mCount)`: what the game says of a reference is `mSaid`, written once, and its lamp is named by
`mLight`. `mByRefNum` and `mByGate` are indices of references sorted by their key, one a reference where today there
is one a placement. The invariant "a reference's placements are one run" is `appendPlacements`' by construction and
one assert. `ReferenceWord` stays the word for cells not held and fills `mSaid` at adoption. A placement keeps its
`Stood`, transform included.

#### The core's tables

```cpp
// components/rtx/image/texturekind.hpp
enum class TextureKind : std::uint8_t { File, SpriteLight, GroundAlbedo, GroundGloss };
enum class GroundMap : std::uint8_t { Albedo, Gloss };

// components/rtx/scene/texturetable.hpp
struct FileTexture { VFS::Path::Normalized mPath; osg::ref_ptr<const osg::Image> mImage;
                     osg::ref_ptr<const osg::Image> mPartner; TextureFormat mFormat = TextureFormat::Unnamed;
                     TextureIndex mSpriteLight = sNoRow; };
struct SpriteLightTexture { TextureIndex mBakedFrom; };
struct GroundTexture { MaterialIndex mGroundOf; GroundMap mMap; };
struct TextureRow
{
    std::variant<FileTexture, SpriteLightTexture, GroundTexture> mWhat;
    TextureWrap mWrap; TextureEncoding mEncoding; bool mStands; RestPlace<TextureIndex> mRest; TextureAsks mAsks;
};
TextureKind kindOf(const TextureRow& row);

// components/rtx/image/texturedata.hpp
struct FileTexels { TextureFormat mFormat; std::uint32_t mWidth; std::uint32_t mHeight; std::uint8_t mWant;
                    std::span<const std::byte> mBytes; std::span<const MipLevel> mLevels; };
struct SpriteBake { TextureIndex mFrom; };
struct GroundBake { MaterialIndex mOf; GroundMap mMap; std::span<const TextureIndex> mReads; };
struct StandInTexels { std::span<const std::byte> mBytes; std::span<const MipLevel> mLevels; };
struct TextureData { TextureIndex mSlot; TextureWrap mWrap; TextureEncoding mEncoding; std::string_view mName;
                     std::variant<FileTexels, SpriteBake, GroundBake, StandInTexels> mWhat; };
```

What stands in a slot is said once, by which alternative the row holds; `kindOf` derives the flat name the shaders
and the record want, and `TextureSource` goes. `ImageShape` carries a `TextureKind` and a stand-in flag, so a
stand-in's shape still compares unequal to a file's.

```cpp
// components/rtx/scene/material.hpp
struct MaterialMapField { TextureIndex Material::* mMap; std::uint8_t Material::* mUnit; bool mOwnUnit; };
inline constexpr std::array<MaterialMapField, 10> sMaterialMaps{ /* in forEachPlacedMap's order */ };

// components/rtx/scene/mesh.hpp
InstanceCounts& operator+=(InstanceCounts& sum, const InstanceCounts& more);
InstanceCounts& operator-=(InstanceCounts& sum, const InstanceCounts& less);

// components/rtx/common/slots.hpp: HeldRows stands on SlotRows and answers getHolds() as the sum of its tiers
```

`forEachTexture`, `getUnitMaps`, `forEachPlacedMap` and `readsAlike` are loops over `sMaterialMaps`, whose `mUnit` is
null for a map read by direction.

#### The content store

```cpp
// components/contentstore/store.hpp
static bool Store::stands(const Platform::FileStat& stat);
void Store::writeBeside(std::string_view name, std::function<Misc::ByteBuffer()> lay);

// components/rtx/preprocess/texturefeed.hpp
enum class FeedAdmission : std::uint8_t { Admitted, NoRoom, NoSlot, TooLarge };
```

`stands` is the one test of whether an entry's file counts (its size at least a trailer's), asked by `holds` and by
`writeFile`. A size read off a content file is checked where it enters:
`TextureHands::ask` answers `TooLarge` for a request whose pooled bytes pass `BufferPool::sClassMost`, for ever and
unlike `NoRoom`, and residency files the texture as refused, as it files a read that failed, and asks no more.
`BufferPool::reserve` keeps its assert, which its one caller with the world's numbers now holds, and a
`static_assert` ties `sClassMost` to `Store::sPayloadMost`. `writeBeside` runs `lay` on the store's
thread, so the source index is encoded off the thread that filed the last record.

#### The log

```cpp
// components/debug/debuglog.hpp (upstream)
namespace Debug { [[nodiscard]] std::unique_lock<std::mutex> lockLog(); }
```

The mutex a `Log` line holds while it is written and its listener called, lent to `Debug::setLogListener`, which
assigns under it. A raw `std::cout` write that goes round `Log` is no better synchronised than it is today.

#### The backend's memory

```cpp
// components/rtxvulkan/device/memory/buffer.hpp
enum class BufferKind : std::uint8_t { DeviceLocal, Staging, ReadBack, Markers };
static Buffer Buffer::placed(const Device& device, const DeviceMemory& memory, VkDeviceSize offset,
    VkDeviceSize size, VkBufferUsageFlags usage, std::string_view name);

// components/rtxvulkan/device/memory/uploads.hpp
class Uploads
{
public:
    explicit Uploads(Batch& batch);
    ~Uploads();
    template <class T> requires std::is_trivially_copyable_v<T>
    void write(const Buffer& into, VkDeviceSize offset, std::span<const T> data);
    void writeRuns(const Buffer& into, std::span<const std::byte> source, std::span<const CopyRun> runs);
    std::span<std::byte> lend(const Buffer& into, VkDeviceSize offset, VkDeviceSize size);
    Buffer upload(std::span<const std::byte> bytes, VkBufferUsageFlags usage, std::string_view name);
    void order();
};

// components/rtxvulkan/device/memory/contentcap.hpp
struct CapTerms { VkDeviceSize mBudgetBytes, mUsedBytes, mLetGoBytes, mContentBytes;
                  VkDeviceSize mFrameHeldBytes, mFrameReserveBytes, mLargestOwedBytes, mTransitBytes; };
constexpr VkDeviceSize contentCapOf(const CapTerms& terms);

// components/rtxvulkan/device/memory/memorybudget.hpp
class MemoryBudget
{
public:
    explicit MemoryBudget(MemoryAllocator& allocator);
    void reserveFrame(VkDeviceSize bytes);
    void holdOutside(VkDeviceSize bytes);
    void limit(std::optional<VkDeviceSize> bytes);
    void setSystemBound(std::optional<VkDeviceSize> bound);
    std::optional<VkDeviceSize> getSystemHeld() const;
    VideoBudget getVideoBudget() const;
    VkDeviceSize getOwedOutside() const;
    VkDeviceSize contentCap(VkDeviceSize transitBytes) const;
    MemoryUses uses() const;
    MemoryReport report() const;
private:
    OwnedBy mThread;
    MemoryAllocator& mAllocator;
    std::optional<VkDeviceSize> mLimit;
    std::optional<VkDeviceSize> mSystemBound;
    VkDeviceSize mFrameReserve = 0;
    VkDeviceSize mHeldOutside = 0;
};

// components/rtxvulkan/device/memory/memory.hpp
class MemoryAllocator
{
public:
    /* take x3, takeBlock, giveBlock, refreshBudget, getBlockCount: as now */
    void setBlockLimit(VkDeviceSize bytes);
    MemoryReport reportHeaps() const;
};

// components/rtxvulkan/device/buffermarkers.hpp
class MarkerRing
{
public:
    static constexpr std::uint32_t sKept = 256;
    std::uint32_t mark(const Checkpoint& checkpoint);
    const Checkpoint* find(std::uint32_t marker) const;
private:
    std::array<Checkpoint, sKept> mCheckpoints{};
    std::uint32_t mCount = 0;
};

// components/rtxvulkan/device/faultreport.hpp
void FaultReport::checkpoint(VkCommandBuffer commands, const Checkpoint& checkpoint) const;
```

A buffer's kind is its memory and nothing else, and `Uploads` is the one route of a staged write, whose destructor
asserts that nothing staged was left unordered; `stageInto`, `Batch::stageRuns` and `orderStagedWrites` become what
`Uploads` is written with. `MemoryAllocator` is thread-safe as it says: what is left reads atomics and the library.
`reportHeaps` is the report's heaps with the library's own budgets and no `MemoryUses`, and is what a refused take
describes itself with, on any thread. `MemoryBudget` is the device's thread's, asserted in every member: it holds the
four settings, each written in one place, `limit` being the one writer of the limit and the caller of
`setBlockLimit`; `report` is `reportHeaps` with the limit and the system's bound laid over the budgets and `uses`
filled. `contentCapOf` is the cap's formula with exact numbers in and out. `ContentArena` takes an
`OwnedBy` as `Timeline` and `CommandPool` have. A checkpoint the queue names is a number into `MarkerRing`, which
keeps the last 256 by value: AMD's buffer markers write the number, as now, and NVIDIA's checkpoints carry the same
number as their opaque marker in place of an address into a timer. `find` answers nothing for nought and for a
number more than `sKept` behind, which the report already words as a checkpoint the host no longer names, so a stale
one is caught and never misread. `FaultReport` owns the one ring for both routes, and `GpuTimer::Zone` keeps no
checkpoint.
`AccelerationStructure`, `DeviceMemory`, `OwedGrowth`, `LentCommands` and `Texture` hold `Emptying` members and
default their moves. `PhysicalDevice::Profile` gains `bool mUnified` and `PhysicalDevice` keeps its extension list;
`Device::Device` reads its `DeviceReport` as a parameter and stores none.

#### The backend's trace

```cpp
// components/rtxvulkan/trace/fogvolume.cpp, unnamed namespace
enum class FogImage : std::uint8_t { Scatter, Sunward, EyeSeeing, Lamps, Air, AirSunward, Slice, SliceSunward,
    Seeing, ColumnDepth, ColumnMoons };
enum class FogWriter : std::uint8_t { DepthLaunch, ScatterLaunch, Integrate };
struct FogImageKind
{
    std::string_view mName; Shaders::StorageFormat mFormat; VkImageUsageFlags mUsage; std::uint32_t mSlices;
    bool mPair; FogWriter mWriter;
    std::optional<std::uint32_t> mSampledAt;
    std::optional<std::uint32_t> mHistoryAt;
    std::optional<std::uint32_t> mStoredAt;
};
constexpr std::array<FogImageKind, sFogImageCount> sFogImages;

// components/rtxvulkan/trace/fogvolume.hpp
std::array<std::array<Image, sParities>, sFogImageCount> mImages;

// components/rtxvulkan/trace/fogrecord.hpp
void recordFog(VkCommandBuffer commands, FogVolume& volume, const TraceKernels& kernels, const FogRun& run);

// components/rtxvulkan/scene/scenebuffers.hpp
enum class FrameTable : std::uint8_t { Lights, LightCells, LightList, Sprites, Emitters, Presences };
struct Tables { std::array<GrowableBuffer, sFrameTableCount> mBuffers; /* the counts, the debt */ };

// components/rtxvulkan/scene/spritesource.hpp
SpriteSource SpriteSource::withoutSprites() const;

// components/rtxvulkan/trace/spritebin.hpp
SpriteTables SpriteBin::take(VkCommandBuffer commands, const SpriteSource& source, const Shaders::Camera& camera);
```

A set of sibling images or buffers is one enum, one table and one array, and the constructor, the byte count, the
wiring, the clear, the waits and each barrier list are loops over the table, as `DenoiseHistory` already is. A
`static_assert` holds that every fog binding has exactly one image. `SkinTables` and `SpriteBin` take the same shape.
`recordFog` is a free function beside `recordStages`, which ends the include cycle of `fogvolume`, `tracekernels`,
`traceinputs` and `tracemedia`. `withoutSprites` clears the three counts in one statement; `take` returns what it
decided.

```cpp
// components/rtxvulkan/scene/toplevelplan.hpp
enum class TopLevelWork : std::uint8_t { None, Update, Build };
class TopLevelPlan
{
public:
    struct Asked { std::uint64_t mRowWrites; std::uint64_t mShapes; std::uint32_t mPlacedRows; bool mRefitted;
                   SceneOrigin mAbout; };
    TopLevelWork next(const Asked& asked) const;
    void recorded(const Asked& asked);
    void structureArrived();
    void madeAgain();
};

// components/rtxvulkan/scene/toplevelstructure.hpp
class TopLevelStructure
{
public:
    TopLevelStructure(const Device& device, std::uint32_t slots, std::uint32_t placementRoom);
    void grow(std::size_t rows);
    void writeRow(PlacementIndex slot, const InstanceRecord& record, VkDeviceAddress structure);
    void structureArrived();
    TopLevelWork prepare(FrameSlot slot, const SceneOrigin& about, bool refitted, Uploads& uploads);
    void record(VkCommandBuffer commands, const TopLevelPackPass& pack, GpuTimer* timer);
    VkAccelerationStructureKHR getHandle() const;
};

// components/rtxvulkan/denoise/denoisehistory.cpp: Declared gains std::optional<DenoiserImage> mDigested

// every pass: void record(VkCommandBuffer commands, const What& what) const, What a struct of the pass, e.g.
struct Composition { const GBuffer& mChannels; const Denoised& mDenoised; const Image* mSum; const Image& mComposed;
                     Shaders::CompositeConstants mConstants; GpuTimer* mTimer = nullptr; };
TracePasses(const Device& device, const SetLayout& textureLayout, const KernelOptions& options);

// components/rtxvulkan/upscale/*: on NoUpscaler, FsrUpscaler, DlssUpscaler
static constexpr UpscalerChoice sChoice; static constexpr UpscaleMasks sMasks; static constexpr UpscalerInput sInput;
static constexpr std::optional<std::string_view> sRuntimeResources;
```

`TopLevelPlan` is the only writer of what the top level owes and has no device, as `TemporalTurns` has none;
`RtxTopLevelPlanTest` states each row of the rule. `TopLevelStructure` holds the nineteen members that are the top
level's, and `SceneAcceleration` keeps the poses, the indices, the `BottomLevelStore` and the refit. The split
pixel's blend is `shaders/lib/splitblend.glsl`, included by `composite.comp` and `splitblend.comp`.

### Ownership graph

```
OMW::Engine                                                     main thread
├─ owns Misc::LoopClock
├─ owns RtxRenderer (pinned)
│  ├─ owns RtxWindow, Rtx::Renderer (the backend), optional<Rtx::Residency>
│  ├─ owns ContentPipeline (pinned)                             [threads: texel hands; the store's]
│  │  ├─ owns ContentStore::Store, KeptSources, ImageDerivation, ModelDerivation
│  │  ├─ owns BufferPool, TextureHands                          channel: ring of 64 jobs, ring of 64 made
│  │  └─ owns HeaderSources, TakesDerivationBack                lent raw to the managers, taken back last
│  ├─ owns WorldMirror
│  │  ├─ owns SceneDesc, WalkContext { Traversals, ThreadContent }
│  │  ├─ owns SceneExtractor (pinned)
│  │  │  ├─ owns Traversal, MirrorPass, Kept<placements>, Released
│  │  │  ├─ owns MeshResolver, MaterialResolver, EmitterResolver, FrozenRoots
│  │  │  ├─ owns StateSetAnimator
│  │  │  └─ owns ChainKeys                                      holders counted in a Reach
│  │  └─ owns CellStreamer                                      borrows SceneAdopter& (the extractor, its sibling)
│  │     ├─ owns CellSupply: Monitor { CellTable, returns }     [thread: the reader]
│  │     ├─ owns CellHolds
│  │     └─ owns CellPlacer: CellRows<HeldCell>
│  │        └─ HeldCell owns HeldReference[], Placement[]       handle PlacementIndex → PlacementTable
│  ├─ owns ViewQueue                                            borrows TracedView*, TracedOverlay* (each registers)
│  ├─ owns SkyReader, DebugWalk, FrameReader, FrameTimer
│  ├─ const RunSetup
│  └─ borrows MyGUIRtx::RenderManager*, RtxRun&
├─ owns MWGui::WindowManager → MyGUIRtx::RenderManager
└─ owns MWWorld::World → RenderingManager                       borrows Renderer&
   ├─ owns FrameDescriber
   │  └─ owns WaterWakes                                        copies of MWWorld::ConstPtr, told of every updatePtr
   └─ owns map<worldspace, Ground>

OffscreenTrace                                                  one a picture
└─ borrows PictureHost { PictureRenderer&, Residency&, TextureFeed&, SceneIdentities&, WalkContext& }
   (from RtxRenderer, for the trace's life)

VulkanRenderer (pinned)                                         the device's thread
├─ owns Instance, Device (pinned)
│  ├─ owns PhysicalDevice { Profile { mUnified }, extensions }
│  ├─ owns MemoryAllocator                                      any thread: atomics and the library
│  ├─ owns MemoryBudget                                         borrows MemoryAllocator&; OwnedBy
│  ├─ owns Timeline, Graveyard (mutex), CommandPool, StagingRing
│  ├─ owns ContentArena                                         OwnedBy; ChunkSupply [thread], two bounded queues
│  │  └─ Block { DeviceMemory, Buffer (placed) }
│  └─ owns PipelineReport, FaultReport { MarkerRing: 256 Checkpoint values by number; BufferMarkers }
├─ owns FrameRing, PresentTarget, Presenter, GuiDrawer, DisplayChain, Upscaler
├─ owns ScenePasses, SceneSlots → DeviceScene
│  ├─ owns SceneBuffers { Tables: array<GrowableBuffer, FrameTable> a slot }, SkinTables, TextureArray
│  └─ owns SceneAcceleration { poses, indices, refit, BottomLevelStore }
│     └─ owns TopLevelStructure → TopLevelPlan
├─ owns TracePasses (pinned): TraceInputs, TraceKernels [threads: the compile's hands], DenoisePasses
├─ owns TraceMedia, FrameTracer / PictureTracer → TraceChain
│  └─ owns GBuffer, FogVolume { array<Image> by FogImage }, DenoiseHistory, SpriteBin x bins
└─ a Batch owns its Uploads for one recording

Session (pinned; EngineHost and RtxRun)                         the harness
├─ const SessionRequest
├─ owns vector<Stop>                                            through adoptStops alone
├─ owns RunSequence, optional<Staging::Hold>
├─ owns RunRecord → FileWriter                                  [thread]; channel bound 16
├─ owns Measurer                                                borrows const SessionRequest&, RunRecord&
├─ owns CameraDriver, StandingNote, optional<TourWatch>, StopWriter
└─ RtxSetup { RunSetup, RtxRun& = *this }                       lent to RtxRenderer
```

**Shared ownership in the current code, each with its verdict.** No `std::shared_ptr` or `std::weak_ptr` stands in
the core, the backend or the harness.

Replaced:

- `ChainKeys::Held::mKey`, a key's life read off `referenceCount()` less the sink's copies → holds counted by the
  table (`ChainKeys::hold`, `drop`).
- `WalkContext::mResidency`, `mFeed`, raw pointers written into the mirror's struct by its owner → `PictureHost`.
- `RippleEmitters`' kept `MWWorld::ConstPtr` list below the seam → `WaterWakes` above it.
- `MemoryAllocator::mBudgetLimit`, `mFrameReserve`, `mSystemBound`, `mHeldOutside`, plain members read from any
  thread, and `mBlockLimit` beside `mBudgetLimit` → `MemoryBudget` on the device's thread and one atomic limit.
- `GpuTimer::Zone::mCheckpoint`'s address handed to the queue, and `MarkerRing`'s pointers to the same storage → a
  number into `MarkerRing`'s values.
- `Debug`'s one log listener, replaced mid-run with no lock (`session.cpp`) → the setter takes the log's lock
  (upstream, approved 2026-12-06).
- `FrameReader`'s frozen `osg::Image`, held by the texture and by `SharedTexture::mSeen` for the session → written
  once through `MyGUIRtx::Texture::lock`.
- `Measurer`'s `const SessionRequest&` to a request its owner rewrites → the request is `const`.
- `Device::mReport`'s `std::function` capturing `VulkanRenderer::mDlss` for the device's life → a parameter.

Kept, no single owner possible or one owner already:

- Threads and their one lock or channel each: `CellSupply`'s `Misc::Monitor` and reader; `PredictedBands`' mutex;
  `MaterialsAhead`'s two mutexes in one order; `ModelDerivation`'s and `ImageDerivation`'s stats mutexes;
  `ContentStore::Store`'s monitor, `mStarted` and two log-once atomics; `BufferPool`'s mutex; `LeasedPool`'s mutex
  and condition; `Job`'s atomic and `shared_future`; `parallel`'s locals; `SourceIndex`'s mutex; `StampedRecords`'
  atomic due time; `ChainAdmission`'s mutex; `TextureHands`' monitor; `ContentPreparation`'s mutex, conditions and
  `shared_mutex`; `FileStamps`' mutex; `Graveyard`'s lock; `Timeline::mSubmitted`; `MemoryAllocator::mHeld`,
  `mBuriedOwn`; `LargestOwed`'s mutex; `ChunkSupply`'s queues; `PipelineTally`'s and `PipelineCode`'s mutexes;
  `ValidationLog`'s mutex; `TraceKernels`' `mMade`, `mWanted`, promise and `shared_future`, and the compile's local
  atomics; `FileWriter`'s mutex, condition and thread; `CardWatch`'s monitor, atomic and thread; `LogTally`'s mutex;
  `HomeKey`'s monitor and thread; `GlRenderer`'s `FrameCapture` (upstream's pattern, never started).
- `osg::ref_ptr` to a game-owned object whose life overlaps the holder's and ends apart, let go off the frame:
  `Identity` keys, `FrozenRoots::HeldFace`, `MaterialResolver::Placed`, `HeldChains`, `Animated::mUpdaters`,
  `MeshReader`'s faces, `TextureRow::mImage` and `mPartner`, `FeedRequest`'s and `QueuedChain`'s images, the passes'
  texels for one run, `PreparedLayer::mImage`, `PreparedPart::mDrawable`, `PreparedModel::mTemplate`,
  `MaterialsAhead`'s templates, `EmitterResolver`'s sprites, `HeaderDerived` (immutable), the renderer's camera,
  stamp, stats and roots, `TracedTerrain`'s grids and carriers, `TracedOverlay`'s land alpha, `SharedTexture`'s and
  `PaintedMirror`'s pictures, the harness's PNG locals.
- A map tile's `OffscreenView` as a `shared_ptr` held by the local map and by a pending paint: the paint outlives the
  map letting go and lands frames later.
- Borrows by address from one owner that outlives the borrower: `PreparedModel*` and `PreparedCell*` lent by the
  reader; `MirrorPass` and `SceneDesc&` in the extractor's parts; `const Device&` in every resource;
  `Pipeline::mLayout`; `ArenaRun::mArena`; `TextureArrival`'s `const Image*` for one run; `FrameResult::mPixels`;
  `ViewQueue`'s registrations; `TracedView`'s, `TracedGround`'s and `TracedTerrain`'s references; the derivers lent
  to the managers; `WorldWatch`'s `StandingNote&`; `RtxSetup::mRun`; `MyGUIRtx::RenderManager*`; the settings
  window's span of upscalers; `ngx.cpp`'s process-wide immutable `sApi`.
- Handles into a table: `CommandPool::mHolds`, `StagingRing`'s blocks.
- Unconfirmed: `VulkanRenderer::mShownRadiance`, a pointer into a display chain's image, nulled by hand and read by
  the tests' probe alone. Plan item in the cleanup batch.

### Call graph

```
Engine::go, a frame                                             main thread
├─ Renderer::openFrame() -> step
├─ Engine::frame: scripts, physics, World::update
│  └─ RenderingManager::standWhole(WorldChanged{ WorldPosition })   [noexcept]
│     └─ RtxRenderer::standWhole
│        ├─ StandWait wait(patience); coverFrame; wait.begin(Covered, now) -> bool
│        └─ loop: coverFrame(frame, view, report)                     [GPU]
│           ├─ Residency::openFrame(residencyStep(now)) ... closeFrame   asserts one open
│           └─ wait.covered(Covered, now) -> Next
├─ RenderingManager::describeFrame
│  └─ FrameDescriber::describe -> const SceneFrame&
│     ├─ WaterWakes::decide(water, simulated, wades) -> span<WaterRing>
│     └─ make(sources, place, deltaTime, paused, jumped)
├─ RenderingManager::renderFrame -> RtxRenderer::drawFrame            [throws]
│  ├─ Residency::openFrame(step)
│  ├─ WorldMirror::mirror(frame, view)
│  │  ├─ SceneExtractor::stepClock(seconds, step)
│  │  ├─ SceneExtractor::extract(precipitation, place, anchor, WalkTold)
│  │  ├─ CellStreamer::follow(WorldAround)
│  │  ├─ SceneExtractor::beginWorld(root, anchor, WalkTold) -> WorldWalk
│  │  ├─ CellStreamer::collect(frame, eye)                           [locks]
│  │  │  ├─ CellSupply::retarget(target) | awaitOwed(target) | collectFiled | adoptCell
│  │  │  ├─ CellHolds::adoptParts(model, SceneAdopter&)              the ring's own borrow
│  │  │  └─ CellPlacer::place: per held cell, per HeldReference: asks, turn [0, mShown), stand
│  │  └─ WorldWalk::end() -> ExtractionStats
│  ├─ WorldMirror::addRipples(frame.mRings)                           a WaterRing copied to a RippleImpulse
│  ├─ traceWorld
│  │  ├─ handScene(scenes, handing) -> SceneUpload
│  │  │  └─ Residency::handOver(what) -> HandedOver                   [GPU: one submit]
│  │  ├─ ViewQueue::draw
│  │  └─ DebugWalk::walk(root, view, scene.getOrigin()); Rtx::Renderer::renderFrame   [GPU]
│  ├─ Residency::closeFrame
│  ├─ RtxRun::frame(FrameContext, FrameReport{ mArrived })            the harness's hook, after the close
│  └─ present: drawGui, presentFrame                                 [GPU]

VulkanRenderer::handOver(world)                                 the device's thread
├─ FrameRing::begin -> Device::waitFor                               [wait]
├─ DeviceScene::extend(Extending, scene, ops)                        [staging]
│  └─ Uploads::write / writeRuns / lend into every table
└─ DeviceScene::place(scene, Placing) -> bool
   ├─ updateInstanceRecords; SkinPass::record(commands, Skinning)
   ├─ SceneAcceleration::place
   │  └─ TopLevelStructure::prepare(slot, about, refitted, uploads) -> TopLevelWork
   │     └─ TopLevelPlan::next(Asked) ... recorded(Asked)
   └─ SceneBuffers::place: Uploads into Tables by FrameTable

TraceChain::record(commands, TraceRecording) -> TraceResult     per trace
├─ sprites = describeSprites(slot); drawsSprites ? sprites : sprites.withoutSprites()
├─ SpriteBin::take(commands, sprites, camera) -> SpriteTables
├─ GBuffer::turn; FogVolume::turn | rest
├─ TraceInputs::write; push
├─ recordFog(commands, volume, kernels, FogRun)                      [GPU]
├─ recordStages(commands, StagesRun)                                 [GPU]
├─ DenoisePasses::record(commands, Frame) | recordComposing          [GPU]
└─ CompositePass::record(commands, Composition)                      [GPU]

MemoryAllocator::take (any thread)                              a refusal
└─ checkTaken -> describeRefusedTake(..., reportHeaps())                [fallible: DeviceError]
VulkanRenderer::openFrame (the device's thread)
└─ MemoryAllocator::refreshBudget(frame); MemoryBudget::contentCap(transit) -> contentCapOf(CapTerms)

Session::beforeFrame                                            the harness, per frame
├─ AwaitingStop: beginStop
│  ├─ a tour, once: adoptStops(plan(timescale), traced, input)       [fallible: refused]
│  │  └─ refusalUnder; settleUnder; RunRecord::expect; reserve; RunSequence::adopted
│  ├─ Staging::stage(Stop, request) -> Result<Hold, string>          [world] [fallible: passed over]
│  └─ CameraDriver::begin; Measurer::begin; RunSequence::began
└─ Running: clock, keys, CameraDriver::step(Stop, measured, seconds)
Session::frame(FrameContext, FrameReport)
├─ Measurer::frame -> Verdict
├─ Failed: Measurer::leave(); RunRecord::fail; RunSequence::ended(Failed, {})
└─ Ended: endStop
   ├─ Measurer::finish(stop, context, report, travelled, writer) -> BenchPlace   [GPU drain] [I/O]
   ├─ RunRecord::add; TourWatch::endLeg; RunRecord::save             [thread]
   └─ RunSequence::ended(Measured | Failed, probe)

ContentPreprocessor::prepareChain (a prepare hand)              the loading screen
├─ Store::holds(key) -> Store::stands(stat)
└─ miss: run -> Store::write -> writeFile: skip only where Store::stands(stat)   [disk]
```

### Module layout

New files, each holding the type it is named after:

| file | holds | includes of the fork's |
|---|---|---|
| `apps/rtxtool/model/runphase.hpp` | `RunPhase`, `RunSequence`, `StopEnd` | `model/benchrun.hpp` for `WhenAStopFails` |
| `apps/rtxtool/model/place.hpp` | `Place`, `PlaceSky`, `Stand` | `components/misc/worldposition.hpp`, `rtx/world` |
| `apps/openmw/mwrender/rtx/contentpipeline.*` | `ContentPipeline` | `contentstore`, `rtx/preprocess` |
| `apps/openmw/mwrender/rtx/standwait.*` | `StandWait` | `rtx/renderer/worldlack.hpp`, `rtx/common` |
| `apps/openmw/mwrender/waterwakes.*` | `WaterWakes`, `WaterRing` | `ripplerules.hpp`, `sceneframe.hpp` |
| `components/rtx/mirror/statesetanimator.*` | `StateSetAnimator` | `mirror/flipbook.hpp`, `mirror/mirroridentity.hpp` |
| `components/rtx/image/texturekind.hpp` | `TextureKind`, `GroundMap` | none |
| `components/rtx/mirror/cells/cellreturns.hpp` | `CellReturns` | `cells/prepared.hpp` |
| `components/rtxvulkan/device/memory/contentcap.hpp` | `CapTerms`, `contentCapOf` | none |
| `components/rtxvulkan/device/memory/memorybudget.*` | `MemoryBudget` | `memory.hpp`, `contentcap.hpp` |
| `components/rtxvulkan/scene/toplevelplan.*` | `TopLevelPlan`, `TopLevelWork` | `rtx/scene/sceneorigin.hpp` |
| `components/rtxvulkan/scene/toplevelstructure.*` | `TopLevelStructure` | `toplevelplan.hpp`, `device/memory` |
| `components/rtxvulkan/trace/fogrecord.*` | `recordFog`, `FogRun` | `fogvolume.hpp`, `tracekernels.hpp` |
| `components/rtxvulkan/shaders/lib/splitblend.glsl` | the split pixel's blend | none |

Files that go: `apps/openmw/mwrender/rtx/rippleemitters.*` (its rule in `waterwakes`), the `SceneUploader` class
(its file keeps `handScene`).

The module graph has ten cycles today. After the plan:

- **`rtxvulkan/trace`: `fogvolume` → `tracekernels` → `traceinputs` → `fogvolume`, `tracemedia`** (4 modules). Cut at
  `fogvolume.cpp:31`, the images' owner recording passes with the kernels: `recordFog` moves to `fogrecord`.
- **`rtx/mirror`: `sceneextractor` ↔ `cells/cellstreamer`** through `SceneAdopter` and a forward declaration, which
  the include graph does not show. Cut at `sceneextractor.cpp:29`: the walk is a scope its owner sequences, and
  the ring's edge to the extractor through `SceneAdopter` is the one that stays.
- **`rtx/mirror/cells`: `celltable` ↔ `cellsupply`.** Cut at `celltable.cpp:15`: `CellReturns` moves to its own
  header.
- **`rtxtool/model`: `camerapath` ↔ `cameratrack`.** Cut at `camerapath.cpp:10`: the path takes `PathPoint`s.
- **`rtxtool/model`: `benchrun`, `blockfile`, `expectations`, `finding`, `stopdescription`** (5 modules). `finding`,
  `blockfile` and `stopdescription` include `place.hpp` and not `benchrun.hpp`; what is left is `finding` ↔
  `expectations`, a table and the expectations it is judged by, one concept.
- Left as one cohesive unit each: **`rtxvulkan/device`** (25 modules tied through `Device`, which owns the queue, the
  pool, the timeline and the graveyard by decision, each part holding `const Device&` back); **`rtx/scene`
  `mesh` ↔ `uvdensity`** (a type and its satellite); **`mwrender/rtx` `viewqueue` ↔ `tracedview`, `tracedoverlay`**
  (a registration list and what registers); **`myguirtx` `rendermanager` ↔ `additivelayer`**; **`glrenderer` ↔
  `glmapoverlay`** (upstream's text gathered, never started). Upstream's own ten-module cycle in `mwrender` is
  upstream's.

### Decisions

- **A run's phase is a `std::variant` and one class writes it**, as Pusz's finite state machine over `std::variant`
  ([fsm-variant](https://github.com/mpusz/fsm-variant)) and the owner's "a closed set is a sum type". Refused: an
  `enum` beside the fields it gates, which keeps `mProbe` and the stop's index readable in a phase that has none; a
  hierarchy of state objects, which hides the table a test should state.
- **The rule is a value-in, value-out type and the object that needs a device, a world or a thread calls it**:
  `RunSequence`, `StandWait`, `TopLevelPlan`, `contentCapOf`, `WaterWakes::decide`, as `TemporalTurns` and
  `MeasureWindow` already are, and as Bernhardt's functional core under an imperative shell
  ([Boundaries](https://www.destroyallsoftware.com/talks/boundaries)). Refused: test doubles of the device or the
  world, which test the double.
- **What one call needs is a parameter and what it yields is its return** (`WalkTold`, `HandedOver`,
  `SpriteBin::take`, `CellTable::findOwed`), as Core Guidelines
  [I.1](https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines#Ri-explicit), "make interfaces explicit", and
  [F.20](https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines#Rf-out), return values over output state.
  Refused: setters entered and left around the call, whose forgotten reset is a later walk's fault.
- **The world's walk is a scope its owner sequences**, RAII as
  [R.1](https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines#Rr-raii), and pushing the branch up to the one
  parent as matklad's ["push ifs up"](https://matklad.github.io/2023/11/15/push-ifs-up-and-fors-down.html). Refused:
  the ring as a parameter of `extractWorld`, kept so "no caller can forget it": it costs a cycle, for one caller in
  the game and one in the harness, and a walk whose ring was not collected sweeps the whole ring's ground, which no
  picture hides; a witness value `collect` returns and `end` takes, a type for two call sites; `SceneAdopter`
  dropped for the extractor itself, since it narrows what the ring may call and keeps the ring's headers off the
  resolvers'.
- **A key's holders are counted by the table that owns it.** A use count is no basis for logic: C++17 deprecated
  `shared_ptr::unique` for that reason ([P0521R0](https://open-std.org/JTC1/SC22/WG21/docs/papers/2016/p0521r0.html)),
  and nothing in OSG promises more of `referenceCount()`. Refused: today's count less the sink's copies, which any
  later `ref_ptr` changes silently.
- **The ring keeps one record a reference and a run of placements under it**, the parent-and-children normal form of
  Fabian's [Data-Oriented Design](https://www.dataorienteddesign.com/dodbook/). **A placement keeps its transform**
  (the user's decision, 2026-12-06): 96 bytes where it is 136 and a 12-byte index entry, measured. Refused:
  composing it where a placement stands, about 32 bytes and the larger saving, because the product moves onto the
  frame a cell enters the reach, where a row of cells can enter at once, and is made again each time a placement
  leaves and returns, where the rule is that a frame reads what it was handed; it is measured on a tour first, as
  the ring's other trims were. Not the refused "held row's trim": the rows keep their room.
- **What stands in a texture slot is a `std::variant` with no second tag**, as
  [C.181](https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines#Ru-naked). Refused: one enum and a `kindOf`
  at three sites over today's fields, which leaves a row able to say `File` with a ground's material.
- **A struct's field list that several walks need is one `constexpr` table of member pointers beside the fields**
  (`sMaterialMaps`, `InstanceCounts`' operators), until reflection ([P2996](https://wg21.link/p2996)) writes it.
  Refused: an X-macro, which the owner's rule keeps for what a function or a type cannot do.
- **A set of sibling resources is an enum, a table and an array**, as `DenoiseHistory` is. Refused: named members
  with a `static_assert` on their count, which catches a forgotten member and not a forgotten barrier.
- **A staged write has one route, `Uploads`**, as D3D12's
  [upload heaps](https://learn.microsoft.com/en-us/windows/win32/direct3d12/uploading-resources) are the one way in.
  Refused: `HostWritten` kept as a marker of who may write, which one caller already walks past.
- **The allocator is thread-safe and the budget is the device's thread's**, two classes, as
  [CP.2](https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines#Rconc-races) and as VMA separates allocation
  from its [budget query](https://gpuopen-librariesandsdks.github.io/VulkanMemoryAllocator/html/staying_within_budget.html).
  Refused: a mutex over the budget's members, a lock on every take for a message printed once before the process
  ends.
- **A checkpoint the queue names is a number into a ring of values, on both vendors.** NVIDIA's marker is a value
  the driver hands back and never reads through
  ([vkCmdSetCheckpointNV](https://registry.khronos.org/vulkan/specs/1.3-extensions/man/html/vkCmdSetCheckpointNV.html)),
  and AMD's is a 32-bit number already, which `MarkerRing` exists for: one mechanism, and a handle whose staleness
  is a comparison. Refused: a ring of values whose address the queue is given, where a wrapped slot is read as the
  checkpoint it no longer is; a wait before each picture's timer is reused, a stall for a diagnostic.
- **Who rings the water is decided above the seam and carried by the frame** (the user's decision, 2026-12-06), by
  `SceneFrame`'s own rule, "handed down rather than reached up for". Upstream's `renderingmanager.cpp` changes in
  the ripple wrappers the fork already points at the seam, and by one line in `updatePtr`; `ripplesimulation.cpp`
  and `water.cpp` do not, the rasterizer pressing the frame's rings through `Water::emitRipple` from `GlWorld`.
  Refused: a fourth seam call, `updateWaterRippleEmitter`, which mends the stale handle and leaves the ray tracer
  asking the world inside `drawFrame` beside the Lua worker, with a list no test can reach.
- **Debug lines are laid about the frame's origin on the host**, the one narrowing a drawn place takes
  (`SceneOrigin::about`), as Unreal's translated world space
  ([Large World Coordinates rendering](https://dev.epicgames.com/documentation/en-us/unreal-engine/large-world-coordinates-rendering-in-unreal-engine-5)).
  Refused: the corner added back in `line.vert`, a float sum a million units out.
- **An entry's file counts by one predicate**, and a short one is written over by the rename a write makes. A
  zero-length file after a power loss is what an unsynced rename leaves
  ([LWN, "ext4 and data loss"](https://lwn.net/Articles/322823/)). Refused: `holds` deleting what it refuses, a
  write on the path that promises one `stat`.
- **The log's listener is assigned under the log's own lock** (the user's decision, 2026-12-06), the lock every
  reader of it already holds, as [CP.2](https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines#Rconc-races).
  Refused: an atomic or a second mutex about the listener alone, a lock more a logged line for a write made three
  times a run; leaving it, on a race that is one assignment wide.
- **Residency's one open frame is an assert and an order**, the hook called after the close. Refused: an RAII frame,
  whose close submits to the device and may throw.
- **An A/B of records that are not one run twice is refused, and says which premise differs**, by the posture's
  "refusing to answer beats answering wrong" and by what `BenchHeader` says it is for. Huge pages are compared as
  stood or not, since the share's value moves a few per cent between runs of one build and no tolerance on it has a
  reason. Refused: the table printed under a warning, which a reader of the table's last lines does not see.
- **Left as they are, each looked at**: `HeldRows`' layers each growing their own vector (one site each; only the
  doubled count goes); `Deformer`'s tag beside its runs; `ContentPreparation`'s hand-written wait;
  `SceneAdopter`; `Schedule::mHeld`, set by one planner and settled at the one door every stop now passes, where a
  second stop type for the unsettled plan would cost more than its two asserts; the device's
  25-module unit; `VulkanRenderer` as a composition root.

# Part two: plan

Each batch leaves the build and the tests green. An item marked **upstream** changes upstream's code: one marked
approved has the user's yes and owes its entry in `.notes/UPSTREAM.md`; any other waits for it. An item marked
*plausible* names what confirms it first. Whoever addresses an item deletes it.

## 1. Bugs with a local fix

Files: as each item names. Each fix comes with the test that fails without it.

- [ ] `apps/openmw/mwrender/rtx/debugwalk.cpp:77,186`, `components/rtxvulkan/shaders/display/line.vert:27`,
  `components/rtx/frame/debuglines.hpp:14` — since `bef32623b4` the frame's origin is the eye about the scene's
  corner, and debug vertices are still world coordinates in floats, so cell borders, collision shapes, the navmesh
  and the pathgrid are drawn `(tileX, tileY) * 8192` units away wherever the eye is not by the world's origin →
  `DebugWalk::walk(root, view, origin)` in `osg::Matrixd`, laid with `origin.about`. Test: a `DebugWalk` case at a
  far corner; a harness check that draws a debug line away from the origin.
- [ ] `components/contentstore/store.cpp:596-606,881-884` — `holds` calls a file shorter than its trailer missing
  and `writeFile` skips any file that exists, so each such entry is made again at every loading screen and never
  written → `Store::stands`, asked by both. Test: after `holds` answers false for a short file, a `write` of the key
  leaves a whole entry.
- [ ] `components/rtx/preprocess/texelreads.hpp:39-40`, `texturehands.cpp:433-437`,
  `contentpreprocessor.cpp:172-174` — `mChainsFoundWhole` and `mCancelled` are summed, differenced and printed, and
  nothing increments them → count the first where `runPooled`'s read answers true and the second where
  `TextureHands::serve` drops a forgotten job. Test: both through `TextureHands`.
- [ ] *plausible* `components/rtx/common/bufferpool.cpp:112-121,146,189` — a size off a content file's header
  reaches `classBytesOf` behind an assert alone, and past `sClassMost` indexes beyond `mFree` in release →
  `FeedAdmission::TooLarge` from `TextureHands::ask`, a refusal filed by residency, and a `static_assert` against
  `Store::sPayloadMost`. Confirm: a `TextureHands` test asking a 32768-square `Rgb565` header.
- [ ] `components/rtx/mirror/cells/cellplacer.cpp:285-315`, `held.cpp:46-63` — a part whose mesh `MeshResolver::adopt`
  answered `sNoRow` for becomes a placement, and standing it indexes no mesh row → `appendPlacements` skips it.
  Test: a streamer case that adopts a cell after a walk refused its template's drawable.
- [ ] `components/rtxvulkan/trace/tracechain.cpp:223-228`, `spritebin.cpp:75-76` — a camera without
  `MASK_PARTICLE` zeroes two of three sprite counts, so a lit sprite anywhere in the scene raises `AIR_LIGHTS` and
  the fog's three passes are recorded for a picture nothing reads the air of, the local map's tiles among them →
  `SpriteSource::withoutSprites`, and `SpriteBin::take` returning `SpriteTables` (`getTables`, `mPuffs`, `mLitPuffs`
  go). Test: `RtxTraceChainTest`, one lit emitter traced by a camera that draws none rests its volume.
- [ ] `components/rtxvulkan/shaders/lib/texturing.glsl:314-316` — `spherePoint` divides by nought where the
  reflection is `(0, 0, -1)` → `max(m, 1e-6)`. `./omw kernels --against` names what moved.
- [ ] `components/rtxvulkan/picturetracer.cpp:44,136`, `device/gputimer.cpp:86,126-128`,
  `device/buffermarkers.hpp:18-48` — the picture tracer's one timer rewrites checkpoint storage the queue and the
  marker ring still point at, so a lost device's report can name another picture or zone → `MarkerRing` of values,
  `FaultReport::checkpoint(commands, const Checkpoint&)`, the number as NVIDIA's marker. Test: a marker read back
  after its timer began another frame names its own checkpoint, and one 256 behind names none.
- [ ] `apps/openmw/mwrender/rtx/rtxrenderer.cpp:1113,1165,1380,562-579` — the run hook's `drawViewsAtStop` opens
  residency frames inside the world frame's, so the totals lose that frame's hand-over and count the last picture's
  twice → the world's frame is closed before `RtxRun::frame`; `Residency::openFrame` and `closeFrame` assert.
- [ ] `apps/rtxtool/worldwatch.cpp:56-58` — a longest frame's "ended" stamp is taken after the arriving frame's
  walk and trace, latest exactly around hitches → `FrameReport::mArrived`, set where `drawFrame` reads `arrived`.
- [ ] *plausible* `apps/rtxtool/measurer.cpp:360-383`, `instruments/framehashes.cpp:361-366` — the still's probe
  returns silently where its loop never met the submitted frame → a contract that it did, and `probeMoved` answering
  `std::optional<bool>`.
- [ ] **upstream, approved 2026-12-06** `components/debug/debugging.cpp:55-58`, `debuglog.*` — `setLogListener`
  assigns a global `std::function` with no lock while loader, navigator and physics threads read it, and
  `Session::beginStop` calls it mid-run → `Debug::lockLog`, taken by the setter. Recorded in `.notes/UPSTREAM.md`.

## 2. The harness's run as a sequence

Files: `apps/rtxtool/session.*`, `measurer.*`, `model/runphase.hpp` (new), `model/runrecord.*`,
`model/measurewindow.*`, `model/benchrun.*`, `plans.cpp`, and their tests.

- [ ] `session.hpp:144-178`, `session.cpp:266-340` — the phase is `mAt`, `mStarted`, `mDone`, `mProbe`, `mHold` and
  a callback's presence → `RunSequence`; the eight getters ask `running()`. Test: `RtxRunSequenceTest`, one table of
  every transition.
- [ ] `session.cpp:187-213`, `model/benchrun.hpp:583-590` — a tour's plan overwrites `mRequest.mStops` and repeats
  four once-a-run steps by hand, missing `refusalUnder` (`tour --upscaler=dlss --filter=false` reaches
  `Reconstruction::resolve`'s assert) → `Session::adoptStops`, `const SessionRequest`. Test: a tour planned with
  `--filter=false` under an upscaler that filters is refused.
- [ ] `model/runrecord.cpp:118-121`, `session.cpp:47,200` — `RunRecord::begin` runs twice for a tour and moves the
  machine-stall baseline to after the content loaded → `begin` once, `expect(stops, request)`.
- [ ] `model/runrecord.cpp:316-320` — `save` writes the header on its first call, which a tour's failed first leg
  reaches before any stop filled it: zero extents and a default reconstruction for the whole record → the header is
  written with the first place or at `finish`. Test: a save with no place writes no header line.
- [ ] `measurer.cpp:167-169,391-395,457-460`, `session.cpp:476-552` — the card watch, the counters and the perf
  fifo are stopped in `finish` alone, one of the ways out, and the refused-texture mark is carried from the stop
  before → `Measurer::leave`, the assert in `begin`, the mark read at the stop's first frame. Test: a stop that
  fails after its window opened leaves the next stop's `begin` its assert satisfied and its refusals its own.
- [ ] `model/measurewindow.cpp:32-40` — a crossing seen on a stop's last frame is handed to a frame that never
  comes, and every eastward tour leg ends on one (`tour.cpp:152-161`) → `takePendingCrossing`, counted in `finish`.
  Test: a window whose last frame crosses.

## 3. The game-side owner in parts

Files: `apps/openmw/mwrender/rtx/rtxrenderer.*`, `contentpipeline.*` and `standwait.*` (new),
`components/rtx/mirror/walkcontext.hpp`, `components/rtx/view/offscreentrace.*`, `tracedview.*`, `viewqueue.*`,
`apps/openmw_tests/mwrender/`.

- [ ] `rtxrenderer.hpp:443,473-490,569-586`, `rtxrenderer.cpp:307-344` — the content pipeline is nine members whose
  destruction order is the contract, declared in three places → `ContentPipeline`; `configureResources`' "handed
  twice" branch goes for an assert.
- [ ] `rtxrenderer.cpp:709-821` — `standWhole` is 113 lines with three lambdas, six clock reads and its own
  restatement of `Rtx::WorldLack` → `StandWait`. Test: `RtxStandWaitTest`, when it gives up, what a hold reports.
- [ ] *plausible* `rtxrenderer.cpp:731-742,833,1113` — every covered frame hands residency the loop's step again,
  and the frame the wait returns into once more, so its clock runs ahead of the wall through a wait and
  `Residency::sWantHold` elapses early at a crossing → one private `residencyStep(now)` asked at both `openFrame`
  calls: on the wall, the time since the open before; under a stated step, the loop's step as now. Confirm first:
  residency's clock logged against the wall over one played crossing, and what `Misc::LoopClock::getStep` answers
  inside a nested frame.
- [ ] `components/rtx/mirror/walkcontext.hpp:20-23`, `rtxrenderer.cpp:211,328`, `offscreentrace.cpp:40,59-60` —
  two nullable renderer pointers written into the mirror's context from outside, one dereferenced unchecked →
  `PictureHost`; `SceneExtractor::getContext` goes.
- [ ] `rtxrenderer.hpp:420-426,555-562` — six knobs copied one by one out of `RunSetup` → a `const RunSetup`.

## 4. Places and rings across the seam

Files: `apps/openmw/mwrender/worldchange.hpp`, `framedescriber.*`, `sceneframe.hpp`, `renderer.hpp`,
`waterwakes.*` (new), `rtx/rippleemitters.*` (goes), `rtx/tracedview.cpp`, `rtx/tracedground.cpp`,
`renderingmanager.cpp`, `apps/openmw/mwworld/scene.cpp`.

- [ ] `worldchange.hpp:24`, `framedescriber.hpp:75`, `renderingmanager.cpp:514`, `rtx/tracedview.cpp:101`,
  `rtx/tracedground.cpp:96` — places cross the seam and the owner as `osg::Vec3f`, two of them narrowed from doubles
  with no line saying so → `Misc::WorldPosition` in `WorldChanged` and `FrameSources`,
  `WaterState::isUnderwater(double)`, the two narrowings by name, `blacklistReference` reading `getWorldPosition()`.
  The three `standWhole` calls in `scene.cpp` are lines the fork added there; they wrap their record's floats as
  `moveObject`'s callers do, and `.notes/UPSTREAM.md`'s entry says so.
- [ ] **upstream, approved 2026-12-06** `renderer.hpp:208-212`, `rtx/rippleemitters.cpp:28,68-76`,
  `renderingmanager.cpp:568,598,885-889,973-974,1004-1016`, `glworld.cpp:244-256` — who rings the water is decided
  below the seam, twice, from actor handles the renderer keeps and by reaching up to `MWBase::World` inside
  `drawFrame` while the Lua worker runs; `updatePtr` reaches neither list, so an actor that walked between two
  loaded cells stops ringing once the cell it left unloads → `WaterWakes` in `FrameDescriber`,
  `SceneFrame::mRings`, three seam virtuals gone, `GlWorld` pressing the frame's rings. Recorded in
  `.notes/UPSTREAM.md`. Test: `add`, `remove`, `updatePtr`, `removeCell`, the wakes with a lambda for `wades`, a
  far strike whole, a still frame keeping its strikes.
- [ ] `framedescriber.cpp:102-157` — `describe` and `describeStill` build the same eleven-field frame in two lists
  → one private `make`. Test: `noteJumped` (3, 1, 3 gives 1, 3), the reset step, a still frame's empty jumps.

## 5. The mirror's walk

Files: `components/rtx/mirror/sceneextractor.*`, `materialresolver.*`, `statesetanimator.*` (new), `chainkeys.*`,
`cells/cellstreamer.*`, `cells/celltable.*`, `cells/cellplacer.cpp`, `components/rtx/renderer/sceneuploader.*`,
`residency.*`, `apps/openmw/mwrender/rtx/worldmirror.cpp`, their tests and the harness's callers.

- [ ] `sceneextractor.hpp:172-237`, `worldmirror.cpp:443-444,462,512-514` — the eye, the clock and the jumps are
  set around the walk, `setJumped` over a borrowed span and reset by hand → `WalkTold`, `stepClock`.
- [ ] `sceneextractor.cpp:29,644,716,750`, `cells/cellstreamer.hpp:160-170` — the extractor calls the ring in the
  middle of its walk and at `detach`, and the ring calls back through `SceneAdopter` → `WorldWalk`, sequenced by
  `WorldMirror::mirror` and `detach`; `adoptsThrough` goes.
- [ ] `chainkeys.cpp:56-98` — a key lives while `referenceCount()` less the sink's copies says so, forty lines and
  two scratch vectors to undo the sink → `ChainKeys::hold`, `drop`, a `Reach` a pair. Test: a key held by a
  material and by a pair above it goes when both let go, and not before.
- [ ] `materialresolver.hpp:325-453`, `materialresolver.cpp:105-229` — 230 lines of state-set controller
  bookkeeping that read none of its materials → `StateSetAnimator`.
- [ ] `residency.hpp:321,352-382`, `sceneuploader.cpp:107-113` — a hand-over's results are read back through three
  getters, and `ResidencyReport` mixes a frame's sums with the last scene's counts, right only because the game
  copies it before the views are drawn → `HandedOver`.
- [ ] `sceneuploader.hpp:47-81` — a class of no state and one function, owned in two places → `handScene`.
- [ ] `cells/celltable.hpp:204`, `cells/cellstreamer.hpp:299-300` — the ring's target is held three times, one
  under the monitor for a reader that never reads it → `findOwed(kind, target)`, a local in `walkRings`.
- [ ] `cells/cellplacer.cpp:336-345,685,692` — every billboard part a held cell has is turned to the eye on every
  walk, standing or not, a 4×4 inversion each → `turn` over `[0, mShown)`, a part turned as it enters the prefix.
- [ ] `apps/components_tests/rtx/mirror/cells/` — the size rule, a moved reference, a gate, the modes and the turn
  are asserted through `CellStreamer` with the reader's thread running, and `GroundAdopter` and `RingAsks` have no
  test of their own → `RtxCellPlacerTest` over a hand-built `PreparedCell`, `RtxRingAsksTest`,
  `RtxGroundAdopterTest`; the streamer's file keeps what needs the thread.

## 6. The ring's record of a reference

Files: `components/rtx/mirror/cells/held.*`, `cellplacer.*`, `referenceword.*`, `cellstreamer.*`,
`apps/openmw/mwrender/rtx/tracedterrain.cpp` (the reader of `placementsIn`), their tests. After batch 5.

- [ ] `cells/held.hpp:40-126,199-231`, `cellplacer.cpp:71-81,179-213,285-315,392-459` — a reference's state, radius,
  model and gate are copied onto every placement of every part and on its lamp, written one by one through an index
  of one spot a placement → `HeldReference`, `Placement` of a `Stood`, a reference index and a part index,
  `mByRefNum` and `mByGate` one entry a reference. `CellStreamer::placementsIn` hands an accessor that composes the
  model and the part from the reference. `static_assert(sizeof(Placement) == 96)`; a Repack tour's held rows
  before and after (`.notes/tour-findings.md`, item 5).
- [ ] A measurement, no code kept: over a Repack tour, the most placements stood on one frame and the time of
  `standingOf` a placement, which say what composing the transform at the stand would cost the frame a cell enters
  the reach on; the figures go to `docs/research/` and reopen the decision or close it.

## 7. The core's tables

Files: `components/rtx/scene/texturetable.*`, `material.hpp`, `materialtable.cpp`, `mesh.hpp`, `placementtable.cpp`,
`components/rtx/image/texturedata.hpp`, `texturekind.hpp` (new), `imageshape.hpp`, `components/rtx/common/slots.hpp`,
`components/rtx/renderer/residency.cpp`, `components/rtxvulkan/texture/texture.cpp`, their tests.

- [ ] `scene/texturetable.hpp:37-118`, `image/texturedata.hpp:100-176`, `renderer/residency.cpp:490-527,645,950-953`,
  `rtxvulkan/texture/texture.cpp:273` — `TextureKind` and `TextureSource` name one fact and are mapped three ways,
  once by testing the format for `Bc7Unorm` → the `TextureRow` and `TextureData` variants, `kindOf`.
- [ ] `scene/material.hpp:252-256,347-368`, `materialtable.cpp:44-77` — a material's maps are listed three times in
  two files, and a map added to two of them is held and never asked → `sMaterialMaps`.
- [ ] `scene/mesh.hpp:305-345`, `placementtable.cpp:11-66` — `InstanceCounts`' ten fields are written out four
  times, three of them gating what the trace compiles → `operator+=`, `operator-=`.
- [ ] `common/slots.hpp:400-493` — `CountedRows::mHolds` under `HeldRows` is the sum of `mByTier`, kept level by two
  writes a hold → `HeldRows` on `SlotRows`.
- [ ] `apps/components_tests/rtx/scene/scenedesc.cpp` — 58 tests in 3,035 lines hold four tables' rules, because
  their `add`, `hold` and `drop` are private to `SceneDesc` → `friend class RtxTextureTableTest;` and its kin, the
  table-only tests in files of their own.

## 8. The backend's memory

Files: `components/rtxvulkan/device/memory/*`, `device/device.*`, `device/physicaldevice.*`, `device/faultreport.*`,
`memorypricing.cpp`, `vulkanrenderer.cpp`, `scene/*` as callers of the staged writes, their tests.

- [ ] `device/memory/buffer.hpp:25-37`, `buffer.cpp:27-29,71-74`, `uploads.*`, `batch.cpp:179-234`,
  `scene/skintables.cpp:126` and some fifteen `stageInto` sites — `HostWritten` is `DeviceLocal` since writes are
  staged, and a staged write has a tracked route and an untracked one → one `BufferKind`, every write through
  `Uploads`.
- [ ] `device/memory/memory.hpp:203-429`, `memory.cpp:224-234,383-521` — the allocator is also the content cap's
  policy; a refused take on a worker reads budget members the frame writes; the limit is stored twice; the cap
  cannot be given numbers without a card → `contentCapOf`, `MemoryBudget`, `MemoryAllocator::reportHeaps`, an
  `OwnedBy` in `ContentArena`. Test: `contentCapOf` with exact values on any machine.
- [ ] `device/memory/contentarena.cpp:101-120` — the arena spells a second buffer by hand, a create-info literal
  that repeats `createInfoOf` → `Buffer::placed`, `Block { DeviceMemory, Buffer }`.
- [ ] `device/memory/accelerationstructure.cpp:52-67`, `memory.cpp:71-100`, `owedgrowth.hpp:28-42`,
  `device/commands.cpp:308-325`, `texture/texture.hpp:118-119` — four owners write their moves by hand beside the
  `Emptying` idiom, and `Texture`'s husk still answers `getBytes()` → `Emptying` members, defaulted moves.
- [ ] `device/memory/memory.cpp:155-157`, `memorypricing.cpp:35-51`, `device/device.cpp:76-79` — three places ask
  the driver again what `PhysicalDevice` read, against "asked here and nowhere else" → `Profile::mUnified`, the
  kept extension list.
- [ ] `device/device.hpp:290` — `DeviceReport mReport` is read only inside the constructor → a parameter.
- [ ] *plausible* `device/memory/slottable.hpp:129-163`, `gui/guidrawer.cpp:37-41`, `vulkanrenderer.cpp:584-595` —
  `finishReads` and `waitIdle` on device-local buffers guard a host write that can no longer happen, and one of
  them is a submit-and-wait on a view scene's third placement in a frame → the waits kept for descriptor sets and
  read-back buffers alone, `ReadStamp` off `Buffer`. Confirm first: no body under `scene/` touches a table's copy
  from the host between `finishReads` and its submit; then `./omw repeat --pairs=10`.
- [ ] `apps/components_tests/rtxvulkan/` — the watched submit route (`mWatchSubmits`) and `ChunkSupply`'s stop have
  no test → one each, as the route a developer turns on to find a stall.

## 9. The backend's trace

Files: `components/rtxvulkan/trace/*`, `scene/sceneacceleration.*`, `scene/scenebuffers.*`, `scene/skintables.*`,
`scene/toplevelplan.*` and `toplevelstructure.*` (new), `denoise/*`, `upscale/upscaler.cpp`, `shaders/trace/denoise/`,
their tests. After batch 8 for the tables' writes.

- [ ] `trace/fogvolume.hpp:142-188`, `fogvolume.cpp` (eight lists), `scene/scenebuffers.hpp:115-149`,
  `scene/skintables.cpp:23-31,68-80,199-207`, `trace/spritebin.cpp:27-58` — a set of sibling images or buffers is
  named members and every whole-set operation a list kept by hand, two tables once forgotten from a byte count →
  `FogImage` and `sFogImages`, `FrameTable`, the same for `SkinTables` and `SpriteBin`.
- [ ] `trace/fogvolume.cpp:31` — the images' owner records passes with the kernels, closing a four-module cycle →
  `recordFog` in `trace/fogrecord.*`.
- [ ] `scene/sceneacceleration.hpp:239-319`, `sceneacceleration.cpp:181,314,526,556` — whether a placement skips,
  updates or builds the top level is five members read in four functions, with one test of a static helper →
  `TopLevelPlan`, `TopLevelStructure`. Test: `RtxTopLevelPlanTest`, a row a case of the rule.
- [ ] `denoise/denoisehistory.cpp:74-163,187-206,367-415` — which digest image each row is stands beside the table
  as forty-eight lines and a run-time assert → `Declared::mDigested`, a `static_assert`.
- [ ] `denoise/compositepass.hpp:41`, `splitblendpass.hpp:36`, `denoisepasses.hpp:78-93`, `atrouspass.hpp:67-80`,
  `trace/spritepasses.hpp:30-31`, `scene/skinpass.hpp:83-84`, `scene/sceneacceleration.hpp:57-101`,
  `scene/scenebuffers.hpp:51-73`, `trace/tracepasses.hpp:26-27` — `record` comes in five shapes, a dozen past four
  parameters, and `TracePasses` takes two adjacent bools `KernelOptions` names → `record(commands, const What&)`,
  stated once in `docs/architecture.md`.
- [ ] `upscale/upscaler.cpp:40-62` — four of an upscaler's facts are decided by `holds_alternative` in the wrapper
  → static members on each backend, visited.
- [ ] `shaders/trace/denoise/composite.comp:126-138`, `splitblend.comp:74-90` — the split pixel's blend is written
  twice, so a summed frame and a composed one agree while two copies do → `lib/splitblend.glsl`;
  `./omw kernels --against` shows both unmoved. With it: `bound()` once in `shared/channeldigest.h`, one
  `TraceInputs::pushOnto`, one `no-shadow` stand-in on `DenoisePasses`.
- [ ] `scene/skintables.cpp:47-48`, `scene/bottomlevelstore.cpp:335-370` — a scene's constructor stages arrival
  poses `SkinPass::record` then writes again, and `mLiveBuilds` copies a run that is already contiguous → no poses
  at construction, the build over `mBuild.mBuilds`.

## 10. The harness's nouns and verbs

Files: `apps/rtxtool/model/place.hpp` (new), `benchrun.*`, `benchspec.hpp`, `viewfile.*`, `film.*`, `finding.*`,
`camerapath.*`, `cameratrack.*`, `tour.*`, `plans.*`, `main.cpp`, `hosted.cpp`, `framed.cpp`, `toolline.hpp`,
`tools/omw/benchab.py`, their tests. After batch 2.

- [ ] `model/benchrun.hpp:472-485`, `viewfile.hpp:55-74`, `film.hpp:24-35`, `finding.hpp:58-64`,
  `standingnote.hpp:47` — a view, a key's place, a finding's place, the note and where a run was left are each a
  whole `Stop` → `Place`, `View`.
- [ ] `model/benchrun.hpp:296-361`, `benchspec.hpp:11-29`, `toolline.hpp:180-186`, `cameradriver.cpp:68-121` — how
  the eye moves and what a span is are optionals and a sentinel side by side, each reader deciding the precedence
  again → `Motion`, `BenchSpan`; `ToolLine::Bench` loses `mSpan`.
- [ ] `model/cameratrack.hpp:21-45,116`, `camerapath.hpp:74-79`, `tour.hpp:149-151`, `film.hpp:222-225` — a track's
  eyes and rests live in its keys and in its path, and both travel together → `PathPoint`, `KeyTiming`.
- [ ] `main.cpp:336-476`, `plans.cpp:467-471` — `noise` and `film` assemble their runs in the executable, out of a
  test's reach, and `planTourRun` is the one plan that creates folders → `planFilmRun`, `planNoiseRun`, folders in
  `runHosted`.
- [ ] `hosted.cpp:43-73`, `main.cpp:96-182,657`, `framed.cpp:168-176` — three places write the settings registry,
  and `main` compares `argv[1]` with two verbs' names → `HostedRun`'s four fields, `VerbPolicy::mRestartsOnHugePages`.
- [ ] `tools/omw/benchab.py:54-83,136-138` — an A/B reads no header, so legs that differ in huge-page share or in a
  remote session are tabled as one switch's difference, and its median of medians interpolates for an even count →
  an A/B refuses, naming the premise, where two legs of one side differ in any header field but `hugePageShare`'s
  value, or the two sides differ in `asserts`, `validating`, `session`, or in whether huge pages stood (`hugePageShare`
  above nought); `statistics.median_low`. Test: a table of headers a case.

## 11. What is held or laid for the session

Files: `components/rtx/preprocess/stampedrecords.hpp`, `sourceindex.*`, `components/contentstore/store.*`,
`apps/openmw/mwrender/rtx/keptsources.cpp`, `framereader.*`, `components/myguirtx/sharedtexture.*`.

- [ ] `apps/openmw/mwrender/rtx/framereader.cpp:39-56` — the frozen loading-screen frame's image stays in main
  memory for the session, 8.3 MB at 1920×1080 and 33 MB at 3840×2160 → written once through
  `MyGUIRtx::Texture::lock`, no image kept.
- [ ] *plausible* `preprocess/stampedrecords.hpp:66,169-203`, `sourceindex.hpp:19-23` — a map node, a key's string,
  a records vector and an offsets vector a source texture, held for the session: by the types about 340 bytes and
  four allocations a file → one names buffer, one keys vector, one records vector. Confirm first: `./omw heap` over
  a Repack start, the index's frames summed.
- [ ] *plausible* `preprocess/sourceindex.cpp:168-185`, `keptsources.cpp:37-42` — the whole index is encoded and
  digested on the thread that filed the last record, ten milliseconds by its own comment, which may be the frame's
  → `Store::writeBeside(name, lay)`. Confirm first: the frame's thread shown to reach `KeptSources::file` in play.

## 12. Leftover vocabulary and small departures

Files: as each item names. No behaviour changes.

- [ ] Comments that name what is gone: `components/rtx/renderer/renderer.hpp:35,156,186,253` and
  `sceneholder.hpp:31` (`setScene`, `placeScene`, `extendScene`), `components/rtx/GLOSSARY.md:11`,
  `mirror/cells/held.hpp:199` and `cellplacer.cpp:259-261` (a sort that is an assert),
  `scene/scenedesc.hpp:418-420`, `preprocess/threadcontent.hpp:30`, `scene/packedstreams.hpp:21-22`,
  `prepare/contentpreparation.hpp:238-241`, `rtxvulkan/device/device.cpp:203-205`, `device/memory/buffer.hpp:25,87`,
  `device/memory/slottable.hpp:130-131`, `vulkanrenderer.cpp:594-595`, `texture/texture.hpp:316`,
  `apps/rtxtool/session.hpp:162-165`,
  `model/tourwatch.hpp:155`, `model/pictureshelf.hpp:15`, `model/benchrun.cpp:82,109`.
- [ ] One name for one thing: `reserveGrowing` and `makeRoomFor` (`common/scratch.hpp:17-22,178-183`);
  `everyIndexBelow` over `everyRow`; `NameHash` declared twice (`preprocess/stampedrecords.hpp:60-64`,
  `prepare/filestamps.hpp:53-57`); a white vertex colour spelled by its bits (`scene/meshtable.cpp:144-150`).
- [ ] Rule departures: `Transform3x4::mRows[3][4]` and `PoseWord::mValues[4]` as C arrays
  (`scene/instancerecord.hpp:22`, `scene/deformertable.hpp:25`); `TextureHands::mMonitor` `mutable` with no `const`
  taker; `Backlog<T>` a `struct` that keeps an invariant (`rtxvulkan/scene/bottomlevelstore.hpp:37-56`); three
  template parameters with no concept (`Backlog`'s `T`, `SceneSlots::forEach`, `FsrUpscaler::Targets`); a
  `reinterpret_cast` with no comment (`upscale/ngx.cpp:15`); `renderer.hpp`'s unused `SDL_Window` declaration.
- [ ] `apps/components_tests/rtxvulkan/support/device/heldsubmit.cpp:45-51` — `releaseAfter` is a `std::thread` and
  a 20 ms sleep in four tests, and `slottable.cpp:444-447` ends on lines that assert nothing → a `std::jthread`
  through `Platform::startThread`, released by a latch; the tail removed with batch 8's waits.
- [ ] *plausible* `rtxvulkan/vulkanrenderer.hpp:293` — `mShownRadiance`, a pointer into a display chain's image,
  nulled by hand and read by the tests' probe alone → a question asked of the display chain at the read. Confirm
  first: who owns the image on each display path.
