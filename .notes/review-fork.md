# Review: the fork's diff with upstream and the ray tracer

2026-12-06, at `58afd8b585`, against upstream's `d14dfb2088`. The scope is everything the fork wrote: the core
(`components/rtx`), the backend (`components/rtxvulkan`), `components/myguirtx`, `components/contentstore`, the seam
and its owner (`apps/openmw/mwrender`), the harness and the driver (`apps/rtxtool`, `apps/rtxbuild`, `tools/omw`,
`.github/workflows`), and the fork's hand in upstream's folders. No code was edited. A proposal for one piece of work:
whoever addresses a plan item deletes it, and what lasts of a decision folds into `docs/architecture.md`.

**What "confirmed" means here.** Nothing was run to prove a finding. *Confirmed* is a path read end to end in the
code, and for the eighteen items marked ✔ read a second time while this file was written; *plausible* names the step
that was not read. Every cost is counted from the code and none was measured; an item that says *measure first* is not
to be taken on the estimate alone.

**What was not read** stands at the end (Coverage). The largest holes: four fifths of the backend's GLSL, most test
bodies, the crash monitor, the Windows platform files, the harness's option parser and tour planner, and 385 of
upstream's files whose changes the notes name.

## Part 1 — Proposal

### Root causes

1. **An outcome is folded into fewer cases than it has.** A `bool` answers "made", "not admitted now" and "cannot be
   made" (`ContentPreprocessor::chain`); a chain refused alone leaves no key, so its walk is filed owing nothing; a
   remote copy's failure is a printed line and the function's value is the remote process's alone; Qt's "someone
   called `abort()`" is read as the player's Cancel. Each loses the case that says *ask again* or *this failed*.
2. **One fact has two statements and nothing holds them together.** Three bodies decode one block format and
   disagree; the formats a frame stores in and the formats asked of a device are separate lists; the set of paths
   kept deleted is in a note and in a workflow; a texture's companion is placed by `price` and again by `make`.
3. **A type can hold a state its callers must keep out.** A plan-only run that owns files to remove; "no frame
   before this one" as a raw time point; a row that is live, awake and held by nothing; a kind tag over fields only
   some kinds use; operands indexed raw beside a checked accessor.
4. **An end of life hangs on an unrelated event.** A chain key goes at some later material's death, a filed model at
   a lend's return that never comes, the loading screen's preparation at whichever exit remembers to abandon it.
5. **The item is the operation where the owner holds the batch**, or a value is derived later than its input was at
   hand: a gate's word walks every held cell once a gate, a drawable walks its whole model, a shared index run is
   hashed on the frame after the reader's thread hashed the mesh.
6. **The folder order is held between folders and not inside two of them.** `device/` and `device/memory/` include
   each other; `mirror/cells/` holds what three threads own, so `prepare/` reaches into it for a walk that knows no
   cell.

Causes 1 to 4 carry every confirmed bug. Cause 5 is unmeasured cost. Cause 6 is layout alone and is last in the plan.

### Data structures

Every type the target adds or changes. A type not shown is kept as it is.

#### A making that cannot start now is deferred (cause 1)

```cpp
// components/rtx/preprocess/contentpreprocessor.hpp
/// What asking for a chain came to. `NotAdmitted` is a state of the machine and may differ at the next asking;
/// `NotMade` is a property of the file and will not.
enum class Making : std::uint8_t
{
    Made,
    NotAdmitted,
    NotMade,
};

class ContentPreprocessor
{
public:
    /// Play's asks, admitted by the hand's own admission (the constructor's) once the store holds none.
    Making chain(const ChainPass::Input& input, std::uint8_t first, PoolCredit& credit, PooledChain& made);
    Making convert(const ConversionPass::Input& input, std::uint8_t first, PoolCredit& credit, PooledChain& made);

    /// The preparation's asks. `alone` admits the run where the store holds none: the preparation's admission for
    /// a chain dispatched alone, null for one its dispatcher's budget holds room for already. The key reaches
    /// `collectKeys` before the store is asked, so a run not admitted and a run not made each leave a key the
    /// store does not hold.
    Making prepareChain(const ChainPass::Input& input, ChainAdmission* alone);
    Making prepareConversion(const ConversionPass::Input& input, ChainAdmission* alone);
};
```

The private `runCached` takes the admission as a parameter and answers `Making`: `chain` and `convert` hand it the
member, `prepareChain` and `prepareConversion` hand it `alone`, and `run` (shapes, facts) null.

```cpp
// components/rtx/preprocess/texturefeed.hpp
/// A request the hand could not start and that is worth asking again: nothing was made, nothing is wrong with
/// the file.
struct FeedDeferred
{
};

using FeedOutcome = std::variant<FeedMade, FeedFailed, FeedDeferred>;

struct FeedArrival
{
    FeedRequest mRequest;
    FeedOutcome mOutcome;
};

// components/rtx/preprocess/texturehands.hpp, private
FeedOutcome make(Hand& hand, const FeedRequest& request, PoolCredit credit);
```

```cpp
// components/rtx/renderer/residency.hpp
/// A row the feed deferred, as `ArenaBlocks::Refusal` is a block the device refused: a wait of one tick of
/// residency's, or of twice the last, `ArenaBlocks::sAskAgainMost` at the most, and the tick it ends at.
struct Deferral
{
    std::uint32_t mPeriod = 1;
    std::uint32_t mAskAt = 0;
};

// in TextureResident
std::optional<Deferral> mDeferred{};

// in ResidencyReport
/// Shown rows the feed deferred that stand nothing: apart from the missing, so no crossing waits for them.
std::uint32_t mDeferredTextures = 0;
```

- `Making` — enforces: no caller can read a refusal for want of memory as a fault of the file; the `enum class` and
  the `switch` over it.
- `FeedDeferred` — enforces: a row is `StandingFailed` only for `FeedFailed`; the variant's exhaustive visit in
  `Residency::openFrame`. On it residency stands the row as it stood before the asking (`TextureArriving::mNow`, or
  not standing), keeps what stood coarser, and sets `mDeferred`.
- `TextureResident::mDeferred` — enforces: a wait and its length exist together or not at all; the `optional`. The
  asking loop (`residency.cpp:1085`) passes a row whose wait has not ended, `mTick` and `mAskAt` compared by their
  difference so the tick's wrap is no case; `FeedMade`, `FeedFailed` and `resetTexture` empty it.
- A crossing does not wait for a deferred row, and a picture kept does: the count of the missing at the hand-over
  (`residency.cpp:1262`) passes a row whose `mDeferred` is engaged and counts it in `mDeferredTextures`;
  `Residency::isSettled` is as it was, so `OffscreenTrace::awaitsImages` holds a map's tile until the row stands.
- A job's keys are what it owes — enforces: the manifest holds a job standing only where the store holds every chain
  it claimed; `PreparationManifest::standingDigest`, which asks the store for each key and already answers so for a
  making that failed. `ContentPreparation::makeChain` takes `alone` (`dispatch.mAlone ? &mAdmission : nullptr`) and
  hands it on, and the branch that cleared the hand's keys on a refusal goes: no flag, and no second statement of
  "this job does not stand".

```python
# tools/omw/exitstatus.py
def worst(statuses: Iterable[int]) -> int:
    """The worst of several runs' statuses, a code no harness ends with read as FAILED. `tour.py`'s, moved here."""

# tools/omw/remote.py
class Fetched(enum.Enum):
    BROUGHT = enum.auto()   # there, and copied back
    ABSENT = enum.auto()    # the run wrote none: asked of the host, never read off the copy's status
    FAILED = enum.auto()    # there, and the copy failed; or the host could not be asked

@dataclass(frozen=True)
class RemoteEnded:
    """What a remote run came to: the harness's status there, and each output the line named."""
    status: int
    outputs: tuple[tuple[Path, Fetched], ...]

    def code(self) -> int:
        """`status`, or FAILED where it passed and an output's copy failed."""
```

Each transport has one `fetch(path) -> Fetched`: `remote.py` asks `ssh <host> test -e <path>` (0 there, 1 absent,
anything else `FAILED`) and then copies with rsync; `remotewindows.py` asks `host.exists`, which it has, and then
copies with scp.

```cpp
// apps/launcher/graphicspage.cpp, in Launcher::GraphicsPage::DlssDownload, replacing `Failure`
/// Who ended the download, written by whoever of ours does: `Reply` while none has, where the reply ended by
/// itself, finished, failed or timed out. `Cancelled` is the player's and the one silent end.
enum class Ended : std::uint8_t
{
    Reply,
    Cancelled,
    TooLarge,
    NotWritten,
};
Ended mEnded = Ended::Reply;
```

#### One statement of a fact (cause 2)

```cpp
// components/rtx/image/blockdecode.hpp
using BlockAlpha = std::array<std::uint8_t, 16>;

/// BC2's alpha: sixteen four-bit values, each widened to a byte.
void decodeBc2Alpha(std::span<const std::byte, 8> alpha, BlockAlpha& into);

/// BC3's alpha: two endpoints and sixteen three-bit indices, each interpolated entry rounded to the nearest byte.
/// The one reader of it, for the cover (`alphaimage.cpp`) and for `decodeBlocks`.
void decodeBc3Alpha(std::span<const std::byte, 8> alpha, BlockAlpha& into);

/// As today. BC2's and BC3's colour in four colours whatever the endpoints' order, their alpha through the two
/// above; BC1, BC4 and BC5 stay rgbcx's.
bool decodeBlocks(TextureFormat format, std::span<const std::byte> blocks, std::uint32_t width,
    std::uint32_t height, std::span<std::uint8_t> into);
```

`components/rtx/image/alphaimage.cpp` loses `bc2Alpha` and `bc3Alpha` and calls the two; its own `decodeBlock`
keeps the switch on the format, which it has already.

```cpp
// components/rtxvulkan/device/memory/formats.hpp
/// Whether Vulkan requires STORAGE_IMAGE of a format, or leaves it to the device.
enum class StorageSupport : std::uint8_t { Mandatory, Optional };

struct StorageFormatRow
{
    Shaders::StorageFormat mStorage;
    VkFormat mVulkan;
    FormatInfo mInfo;
    StorageSupport mSupport;   // Optional: R8, Rg8, R16, R16f, Rg16f, Rgba16, R8ui
};
inline constexpr std::array sStorageFormats{ /* the rows of today, each with its support */ };

// components/rtxvulkan/device/requirements.hpp — the signature stands; the body is a constexpr fold of the table,
// each row's `mFor` "a kernel's storage image".
std::span<const RequiredFormat> getRequiredFormats();
```

- Enforces: every optional format a module stores in is asked of the device, and none that no module stores in. By
  construction, and by a test that holds the two sets equal: each image format a shipped module declares
  (`readInterface`) is a row, and each `Optional` row is declared by a module.

```cpp
// components/rtxvulkan/texture/texture.hpp
/// Where a texture's image and its companion stand in the room one price sizes.
struct TextureLayout
{
    /// The companion, and where it begins from the image's own offset.
    struct Beside
    {
        ImageDescription mImage;
        VkDeviceSize mOffset = 0;
    };

    ImageDescription mImage;
    std::optional<Beside> mCompanion;
    ContentPrice mPrice;
};

class Texture
{
public:
    /// The one statement of where a texture of `shape` stands; nothing where the device takes no image of it.
    static std::optional<TextureLayout> layOut(const Device& device, const ImageShape& shape);
    /// `layOut(...)->mPrice`, for residency.
    static std::optional<ContentPrice> price(const Device& device, const ImageShape& shape);
};
```

- Enforces: the companion begins where the price counted it, both reading one struct;
  `place.mOffset % mPrice.mAlignment == 0`, a debug assert in `make`; a shape with no layout is never made, an assert
  in place of `value_or(ContentPrice{})`.

```cpp
// components/rtxvulkan/trace/tracekernels.cpp, unnamed namespace
struct SingleRow
{
    TraceKernels::Slot::Kind mKind;
    std::string_view mModule;
    std::string_view mName;
};
/// The kernels a frame draws with that no tuple specializes, in the order `list` names them today.
inline constexpr std::array<SingleRow, 5> sSingles{ /* depth, composite, shelter, emitters, integrate */ };
```

`make` reads a kind's module and name off its row; `list` walks the rows and reaches each pipeline through one
private `singleOf(Slot::Kind)`.

```cpp
// apps/openmw/mwrender/simulationfacts.hpp (new)
/// What the simulation says of a frame.
struct SimulationFacts
{
    /// Where the player stands, which `describe` stands the frame in; `describeStill` takes its destination's.
    FramePlace mPlayerPlace;
    osg::Vec3f mPlayerPosition;
    float mGameHour = 0.0f;
    /// Nothing where `[Game] day night switches` is off.
    std::optional<std::int32_t> mNightDayMode;
    double mGameTime = 0.0;
    float mTimeScale = 0.0f;
    std::int32_t mWeatherId = 0;
    std::optional<std::int32_t> mNextWeatherId;
    float mWeatherTransition = 0.0f;
    float mWindSpeed = 0.0f;
    const SkyState& mSky;
};

/// Reads them off the game's environment, on the main thread. `simulationfacts.cpp` is the one file beside
/// `renderingmanager.cpp` that reaches for it on the describer's behalf.
SimulationFacts readSimulation();

// apps/openmw/mwrender/framedescriber.hpp
struct FrameSources { /* as now, and */ SimulationFacts mSimulation; };

class FrameDescriber
{
public:
    /// `wades` answers whether an actor the wakes keep wades, asked here, before any renderer draws.
    template <std::predicate<const MWWorld::ConstPtr&> Wades>
    const SceneFrame& describe(const FrameSources& sources, Wades wades)
    {
        return describeWith(sources, mWakes.decide(mWater, !mPaused, wades));
    }

private:
    const SceneFrame& describeWith(const FrameSources& sources, std::span<const WaterRing> rings);
};
```

- Enforces: `FrameDescriber` reads the simulation through what it is handed alone; its tests describe frames with
  no world stood, where a reach for the environment ends the test. `RenderingManager::frameSources` and
  `describeFrame`, the fork's own two functions in `renderingmanager.cpp`, call `readSimulation()` and hand
  `isWading` over the world.
- **The settings stay where they are read.** The sheathing switches, the sky's model paths, the terrain's map
  patterns, the day-night switch and vertical sync each have a reader in upstream's code (`actoranimation.cpp`,
  `sky.cpp`, `renderingmanager.cpp:152-160`, `animation.cpp:2149`, `glrenderer.cpp`), so the registry is their one
  source and `RtxSettingValues` gains no field.

```cpp
// apps/openmw_tests/settingscope.hpp (new)
/// Sets a process-wide setting for a test's scope and puts back the value it found, a failed assertion included.
template <class T>
class SettingScope
{
public:
    SettingScope(Settings::SettingValue<T>& setting, const T& value);
    SettingScope(const SettingScope&) = delete;
    SettingScope& operator=(const SettingScope&) = delete;
    ~SettingScope();

private:
    Settings::SettingValue<T>& mSetting;
    T mFound;
};
```

```cpp
// apps/openmw/mwrender/terrainsettings.hpp (new, the fork's)
/// The game's terrain storage, as `[Shaders]` names its maps: the one place the five settings are read for it.
std::unique_ptr<TerrainStorage> makeTerrainStorage(Resource::ResourceSystem& resources);
```

`RenderingManager`'s constructor and `contentLayers` both call it, the first in place of upstream's eight lines.

`.github/kept-deleted.txt` holds the paths a merge keeps deleted, one a line; `upstream.yml` reads it and
`omw lint workflows` holds every path `.notes/UPSTREAM.md` calls "kept deleted" to be in it.

#### A state that cannot be built (cause 3)

```cpp
// apps/rtxtool/model/runrecord.hpp
/// The files a flown run writes, each empty where the line asked for none. What `RunRecord::begin` removes of an
/// earlier run is exactly these and each stop's own.
struct RecordFiles
{
    std::filesystem::path mHashes;
    std::filesystem::path mJson;
};

/// A run that flies its stops and answers for them.
struct Flies
{
    RecordFiles mFiles;
    bool mQuitAtEnd = true;
};

/// A run that stands the world only to say what it would fly. It owns no file, so it removes none and owes none.
struct PlansOnly
{
};

using RunPurpose = std::variant<Flies, PlansOnly>;

// apps/rtxtool/model/benchrun.hpp — SessionRequest: mPurpose replaces mPlansOnly, mQuitAtEnd, mHashes, mJson
RunPurpose mPurpose;

// apps/rtxtool/session.hpp
class Session
{
    /// Engaged for `Flies` alone.
    std::optional<RunRecord> mRecord;
    /// The one caller of `RunRecord::finish`: the last stop, an early end, and a sequence that planned no stop.
    void finish(ExitStatus reached);
};
```

```cpp
// apps/openmw/mwrender/rtx/frameledger.hpp — takes FrameTimer's gap, presents and leave, and RtxRenderer's mBehind.
// FrameTimer keeps the title's second; the two histograms stay the renderer's.
class FrameLedger
{
public:
    using Clock = std::chrono::steady_clock;

    /// What a world frame's arrival came to.
    struct Arrival
    {
        /// Update, Interface, Hidden, Sleep, Frame and Present of its spend, each nought with no frame behind.
        Rtx::FrameSpend mSpend;
        /// The frame behind, closed by this one's update (`FrameSpend::closedBy`); nothing on the first.
        std::optional<Rtx::FrameSpend> mClosed;
    };

    /// A world frame arrived, `held` what the pacer held it. Takes the presents summed since the last arrival.
    Arrival arrive(Clock::time_point now, const AsideSpan& aside, Clock::duration held);
    void addInterfacePresent(Clock::duration took);
    /// The world's frame left by its one exit: its present, and the spend the next arrival closes.
    void leave(Clock::time_point now, Clock::duration present, const Rtx::FrameSpend& spend);

private:
    struct Behind
    {
        Clock::time_point mArrived;
        Clock::time_point mLeft;
        Rtx::FrameSpend mSpend;
    };
    std::optional<Behind> mBehind;
    /// Engaged from `arrive` to `leave`.
    std::optional<Clock::time_point> mArrived;
    Clock::duration mPresents{};
    Clock::duration mInterfacePresents{};
};
```

- Enforces: a gap, a span and a close exist only with a frame behind — nothing reads `mLeft` but through the
  optional; presents are summed to the world's arrival, traced or not — `present(PresentOf::World)` is the one caller
  of `leave`, which asserts `mArrived` engaged, as `arrive` asserts it empty.
- The renderer adds `Arrival::mClosed` to its two histograms where the frame is not paused, and counts the title's
  second (`FrameTimer::addFrame`) where `mClosed` is engaged: the conditions `since.has_value()` states today.

```cpp
// components/rtx/scene/texturetable.hpp
struct FileTexture
{
    Run mPath;                                      // into TextureTable::mPathChars
    osg::ref_ptr<const osg::Image> mImage{};        // null while the row rests
    osg::ref_ptr<const osg::Image> mPartner{};
    TextureFormat mFormat = TextureFormat::Unnamed; // Unnamed exactly while mImage is null
    TextureIndex mSpriteLight = sNoRow;
};
struct SpriteLightTexture
{
    TextureIndex mBakedFrom;                        // a live File row, held while this row lives
};
enum class GroundMap : std::uint8_t { Albedo, Gloss };
struct GroundTexture
{
    MaterialIndex mGroundOf;
    GroundMap mMap;
};
struct TextureRow
{
    std::variant<FileTexture, SpriteLightTexture, GroundTexture> mSource;
    TextureWrap mWrap = TextureWrap::Repeat;
    TextureEncoding mEncoding = TextureEncoding::Colour;
    bool mStands = false;
    RestPlace<TextureIndex> mRest{};
    TextureAsks mAsks{};
};

/// Pinned: `mPathIndex` hashes and compares through `mPathChars`, declared before it.
class TextureTable : public ResidentRows<TextureRow, TextureIndex>
{
public:
    TextureIndex add(VFS::Path::NormalizedView path, const osg::Image* image,
        TextureWrap wrap = TextureWrap::Repeat, TextureEncoding encoding = TextureEncoding::Colour,
        const osg::Image* partner = nullptr);
    TextureIndex addSpriteLight(TextureIndex source);
    TextureIndex addGround(MaterialIndex material, GroundMap map);

    /// A file row's path; empty for a bake and a ground.
    std::string_view pathOf(TextureIndex slot) const;
    /// `TextureRow::getName`, here since a row's path is the table's chars.
    std::string nameOf(TextureIndex slot) const;

private:
    std::vector<char> mPathChars;
    RunAllocator mPathRuns;
    SteadyMap<Run, FileSlots, PathRunHash, PathRunEqual> mPathIndex;   // transparent over NormalizedView
};

// components/rtx/scene/deformertable.hpp
struct Rig   { Run mRuns; Run mInfluences; };
struct Morph { Run mOffsets; std::uint32_t mRows; };   // mRows > 0, mOffsets.mCount % mRows == 0
struct Deformer
{
    std::variant<Rig, Morph> mBy;
};
std::uint32_t vertexCountOf(const Deformer& deformer);
std::uint32_t poseWordsOf(const Deformer& deformer);

// components/rtx/scene/mesh.hpp
struct DeformedBy
{
    DeformerIndex mDeformer;
    std::uint32_t mBindOffset = 0;
    std::uint32_t mPoseOffset = 0;
    bool mPosed = false;
};
struct MeshRange
{
    // vertices, indices, shape and bounds as today
    std::optional<MeshKey> mSharedIndexKey;
    std::optional<DeformedBy> mDeformed;
};

// components/rtx/scene/packedstreams.hpp
struct PackedMesh
{
    // streams as today
    std::optional<MeshKey> mSharedIndexKey;         // replaces bool mSharedIndices; set by PackedStreams::append
    MeshKey mKey;
};

// components/rtx/scene/scenedesc.hpp
struct DeformedMesh
{
    MeshHold mMesh;
    DeformerIndex mDeformer;
};
class SceneDesc
{
public:
    MeshHold takeMesh(HoldTier tier, const PackedMesh& mesh);
    MeshHold takeMesh(HoldTier tier, const PackedMesh& mesh, DeformerIndex deformer);
    DeformedMesh takeMesh(HoldTier tier, const PackedMesh& mesh, const RigSpec& rig);
    DeformedMesh takeMesh(HoldTier tier, const PackedMesh& mesh, const MorphSpec& morph);
    MaterialHold takeMaterial(HoldTier tier, const Material& material);
};
```

- `TextureRow::mSource` — a row never changes alternative while it is live (asserted in `takeSlot` and `wake`);
  `release` and residency's shaping (`residency.cpp:491`) are each one `std::visit`, an arm a kind. `TextureKind`
  goes.
- `SceneDesc::takeMesh`, `takeMaterial` — a mesh and a material are made held: named and ordered as `takeTexture`
  and `takeReading` are, they replace `addMesh` and `addMaterial`, and `holdMesh` and `holdMaterial` stay for a
  second holder and a change of tier. `MeshTable::find`'s one caller is the take.
- `TextureTable`'s three adds stay public and unheld, as `scenedesc.hpp:254` states the tables: `GroundAdopter`,
  `EmitterResolver` and `CompositeQueue` write rows a material then names, and `SceneDesc::isConsistent` stays
  their check.
- `mPathChars` — a path is kept once: the row and the lookup both name the run.

```cpp
// components/rtxvulkan/spirv/spirvfile.hpp
/// One instruction of a module, as `walkInstructions` hands it. `operand(at)` never reads outside the instruction:
/// the accessor is the only way to its words.
class Instruction
{
public:
    spv::Op getOp() const;
    std::size_t getOperandCount() const;
    /// Throws `InputError` naming the opcode and its word offset where `at` is past the instruction.
    std::uint32_t operand(std::size_t at) const;
    /// The operands from `first` on; empty where the instruction has no more.
    std::span<const std::uint32_t> operandsFrom(std::size_t first) const;

private:
    spv::Op mOp;
    std::size_t mAt;
    std::span<const std::uint32_t> mOperands;
};
```

`walkInstructions` hands its visitor a `const Instruction&` in place of the opcode, the span and the offset, so
`spirvinterface.cpp` and `spirvdigest.cpp` lose their raw indexing with `spirvpin.cpp`. The pass's own owning record
(`spirvpin.cpp:34`, also `Instruction`) is renamed `OwnedInstruction` and its `operandAt` goes through the same
check.

```cpp
// apps/rtxtool/instruments/png.hpp — struct PngImage becomes a class of the same name
/// A picture of four 16-bit channels a pixel. `samples().size() == 4 * width() * height()`, checked by the one
/// constructor; a reader that meets a file of another shape answers its error.
class PngImage
{
public:
    PngImage(std::uint32_t width, std::uint32_t height, std::vector<std::uint16_t> samples);
    std::uint32_t width() const;
    std::uint32_t height() const;
    std::span<const std::uint16_t> samples() const;

private:
    std::uint32_t mWidth;
    std::uint32_t mHeight;
    std::vector<std::uint16_t> mSamples;
};

// components/rtxvulkan/gui/guitextures.hpp
class GuiTextures
{
public:
    /// Puts every upload recorded so far ahead of the next submit. `GuiDrawer::prepare` calls it once, before it
    /// reads a view.
    void handOver();
    VkImageView getView(GuiSlot slot) const;

private:
    struct Entry
    {
        Image mImage;                       // empty where the slot is free, which mFree lists
        AlphaForm mForm = AlphaForm::Straight;
        Copy mCopy;
    };
    std::vector<Entry> mEntries;            // indexed by GuiSlot; replaces mImages, mForms, mCopies
};
```

#### A life bound to its scope (cause 4)

```cpp
// apps/openmw/mwrender/rtx/storepreparation.hpp — out of WorldMirror
class StorePreparation
{
public:
    struct Setup
    {
        Resource::ResourceSystem& mResources;
        ContentStore::Store& mStore;
        std::size_t mHands = 1;
        /// The session's day (`ContentPipeline::getDay`).
        std::uint32_t mDay = 0;
    };

    StorePreparation(const Setup& setup, Rtx::PreparationContent content);
    StorePreparation(const StorePreparation&) = delete;
    StorePreparation& operator=(const StorePreparation&) = delete;
    /// Ends the threads where they stand; no manifest unless `finish` ran.
    ~StorePreparation();

    Rtx::JobProgress await(std::chrono::milliseconds patience);
    /// The manifest written and the threads ended; what they computed, logged as `finishPreparing` logs it.
    Rtx::ContentStats finish();

private:
    SceneContent mContent;                  // rtx/scenecontent.hpp, which WorldMirror::attach also names
    VfsStamps mStamps;
    Rtx::ContentPreparation mRun;           // after the two it holds by reference
};

// apps/openmw/mwrender/rtx/contentpipeline.hpp
std::uint32_t getDay() const;               // the session's day, read once; KeptSources takes it by parameter
```

`RtxRenderer::prepareContent` holds a `std::optional<StorePreparation>`, engaged where the pipeline has a store, and
resets it once `finish` answered: the hands' memory goes before `Platform::trimHeap` and before the store's tail, as
`finishPreparing` lets it go today. The store's tail is awaited off the store alone, by a closure of
`prepareContent` that keeps the most it saw left. `WorldMirror` loses `startPreparing`, `awaitPreparing`,
`finishPreparing`, `awaitStored`, `abandonPreparing`, `mPreparing` and `mStoringMost`; `rtxrenderer.cpp` loses
`StopsPreparing`.

```cpp
// components/rtx/mirror/meshreader.hpp
class MeshReader
{
public:
    /// The model a drawable is read beside, and the caller's word for when it could last have changed: two reads
    /// of one model under one stamp find its shapes where the first gathered them. A template's walk hands one
    /// stamp for good, as nothing moves a template; the frame's walk hands its epoch, as the game may move a clone
    /// between two walks.
    struct ModelAt
    {
        const osg::Node* mModel = nullptr;  // null where the drawable stands in no model
        std::uint64_t mStamp = 0;
    };
    Result<MeshRead, std::string> read(
        ContentPreprocessor& content, const DrawableRead& read, ModelAt model, MeshReading& into);
    /// Hands the model last read, and the geometries its faces were read off, to `released`.
    void letGoOfModel(Released& released);

private:
    std::vector<ModelShape> mModelShapes;   // mFacesOf's, as walked under mGatheredStamp, sorted by geometry
    osg::ref_ptr<const osg::Node> mFacesOf;
    std::uint64_t mGatheredStamp = 0;
};

// components/rtx/mirror/cells/cellreader.cpp, unnamed namespace — the model's path in place of the model read
/// `ref`'s transform, or nothing and a refusal naming `model` where a number of it is not finite.
std::optional<osg::Matrixf> finiteTransformOf(
    const Terrain::PagedCellRef& ref, VFS::Path::NormalizedView model, std::vector<Refusal>& refusals);

// components/rtx/mirror/cells/celltable.hpp
/// As today, and now every read is one a band wants: the nearest known read is the one to adopt.
PreparedCell* adoptCell();
PreparedGrass* adoptGrass();
/// Where the nearest read of `kind` a band wants and lacks stands, the eye's band or a predicted one: wanted, in
/// hand for a band, or read. Nothing where the bands hold all of their cells.
std::optional<std::size_t> findOwed(ReadKind kind) const;

// components/rtx/mirror/cells/cellsupply.hpp
void awaitOwed(ReadKind kind);
```

- `finiteTransformOf` before `readStanding` — a model is asked for only by a reference that will stand, so none is
  filed that no read lends; by the order of the two calls, and held by batch 4's test of `ReaderMemory`.
- No read outside a band — `relax` (`celltable.cpp:40-66`) gives back at the retarget a read no band wants, and
  marks a read in hand by the band where it marked it by the kept ring; an adopted cell stays while the kept ring
  holds it, as now. Every `Read` is then one the frame adopts, `sReadAheadMost` bounds them whole, and under
  `setSettled(true)` the cell a frame adopts is a function of the targets told so far: every record the walk may
  take is one `findOwed` waited for.

#### The batch is the operation (cause 5)

```cpp
// components/terrain/pagedcellref.hpp — moved from apps/openmw/mwscript/visibilitygates.hpp, where the script
// manager already gathers a frame's changes in a vector of them
struct GateChange
{
    std::uint32_t mGate = sNoGate;
    GateState mState = GateState::Unknown;
};

// components/rtx/mirror/cells/cellplacer.hpp
class CellPlacer
{
public:
    /// What each of `changes`' gates says from now on. One walk of the held cells for all of them: a cell's
    /// `mByGate`, sorted by gate, merged against the gates told, sorted into a scratch the placer keeps.
    void setGates(std::span<const Terrain::GateChange> changes);
};

// components/rtx/mirror/cells/referenceword.hpp
void setGates(std::span<const Terrain::GateChange> changes);

// components/rtx/scene/mesharrivals.hpp
/// Empties the buffers. Past sKeptBytes each stream is cut back to its share of sKeptBytes, in one allocation a
/// stream, here and not on the next arrival.
void clear();
```

The span travels the whole way the one gate does today: `ScriptManager::updateVisibilityGates` hands `mGateChanges`
to `MWBase::World::setVisibilityGates`, and its override in `MWWorld::World`, `RenderingManager::setVisibilityGates`,
`Ground::setGates`, `TracedGround::setGates` and `CellStreamer::setGates` pass it on. Each is the fork's own method;
the first three stand in upstream's files.

Open, behind a bench of a crossing and of a lit torch (`LightGrid::build` on a lamp's coming or going):

```cpp
// components/rtx/scene/lighttable.hpp (new, only if the bench names a cost)
using LightIndex = Index<struct LightTag>;
class LightTable
{
public:
    /// The frame's lamps, any order. Matches each to the slot that held it; what is new takes the lowest free
    /// slot, in sorted order; what was not named goes.
    void set(std::span<const Light> walked);
    std::span<const Light> getRows() const;
    std::span<const LightIndex> getArrived() const;
    std::span<const LightIndex> getFreed() const;

private:
    RowVector<Light, LightIndex> mRows;
    SlotSet<LightIndex> mLive;
    SlotChanges<LightIndex> mChanges;
    std::vector<LightIndex> mByPlace;
};
```

### Ownership graph

Only the changed edges are marked; the rest is today's, as the members show it.

```
OMW::Engine                                        main thread                                     ownership
├─ owns unique_ptr MWRender::Renderer = RtxRenderer        ends after the work queue, before the resource system
│  ├─ owns FramePacer (base) ── owns FramesAside
│  ├─ owns RtxWindow
│  ├─ owns unique_ptr Rtx::Renderer = VulkanRenderer       → its tree below
│  ├─ owns ContentPipeline
│  │  ├─ owns unique_ptr ContentStore::Store
│  │  │  └─ owns jthread "content store" ══ thread boundary: write queue, bound 64 MiB
│  │  ├─ owns unique_ptr KeptSources ── borrows Store; takes the day by parameter              [changed]
│  │  ├─ owns TextureHands ── borrows Store, BufferPool, Resource::MemoryArbiter
│  │  │  └─ owns Hand × n ── owns jthread, ContentPreprocessor
│  │  │        ══ thread boundary: FeedRequest in, FeedArrival{Made|Failed|Deferred} out, a ring [changed]
│  │  └─ owns std::uint32_t day                                                                  [new]
│  ├─ owns Rtx::SceneIdentities
│  ├─ owns WorldMirror ── borrows Store, SceneIdentities; UnrefQueue while attached
│  │  ├─ owns SceneDesc                                    → its tree below
│  │  ├─ owns SceneExtractor                               → its tree below
│  │  └─ owns unique_ptr TracedGroundcover
│  ├─ owns SkyReader, DebugWalk, FrameReader, TraceClocks
│  ├─ owns FrameLedger ── owns optional<Behind>, optional<time_point> arrived                   [new]
│  ├─ owns FrameTimer                                      the title's second alone             [changed]
│  ├─ owns FrameTimeHistogram × 2                          fed FrameLedger::Arrival::mClosed
│  ├─ owns ViewQueue ── owns ViewSchedule<TracedView>; shared OffscreenView tiles (verdict below)
│  └─ borrows MyGUIRtx::RenderManager                      the window manager's
├─ owns unique_ptr MWGui::WindowManager
│  └─ owns MyGUIRtx::RenderManager ── owns map<name, unique_ptr<Texture>>; handle GuiSlot → GuiTextures::mEntries
└─ owns unique_ptr MWWorld::World
   └─ owns RenderingManager ── borrows Renderer; owns WorldAttachment
      ├─ owns FrameDescriber ── owns WaterWakes            the simulation by FrameSources and `wades` [changed]
      └─ owns map worldspace → Ground (TracedGround ── TracedTerrain; borrows CellStreamer)

RtxRenderer::prepareContent                        a call, not a member
└─ owns optional<StorePreparation> (a local) ── borrows Store, ResourceSystem for its scope      [new]
   └─ owns SceneContent, VfsStamps, Rtx::ContentPreparation ── borrows the two before it
      └─ owns Hand × n ── owns jthread, TemplateWalk, PreparedModel, ThreadContent
            ══ thread boundary: Dispatch out, a job's keys in, under ContentPreparation::mMutex

SceneDesc
├─ owns TextureTable ── owns rows of variant<File|SpriteLight|Ground>; mPathChars + mPathRuns; mPathIndex [changed]
├─ owns DeformerTable ── owns rows of variant<Rig|Morph>                                         [changed]
├─ owns MeshTable ── owns MeshArrivals (seven streams, cut back to sKeptBytes at clear)          [changed]
├─ owns MaterialTable ── owns ArrivedRuns
├─ owns PlacementTable, CompositeQueue (ring reserved at the material room)                      [changed]
└─ owns LightGrid                                          LightTable only if the bench asks    [open]
   holds: MeshHold, MaterialHold, TextureHold, ReadingHold — the one way a row is kept; takeMesh, takeMaterial,
          takeTexture and takeReading each return one                                            [changed]

SceneExtractor
├─ owns MirrorPass, Released
├─ owns Kept<…> placements, meshes, materials              identity maps; own the osg objects they key on
├─ owns MeshResolver ── owns MeshReader                    shapes by model and stamp; lets go through Released [changed]
├─ owns MaterialResolver ── owns ChainKeys                 swept after the emitters             [changed]
├─ owns StateSetAnimator, EmitterResolver, FrozenRoots
└─ borrows CellStreamer
CellStreamer
├─ owns CellSupply ── owns Misc::Monitor, CellTable, CellReturns
│  └─ owns jthread "cell reader" ══ thread boundary: targets in, PreparedCell/Grass lent out, read-ahead 8
│     └─ owns CellReader ── owns TemplateWalk (── MeshReader), GroundReader, Spares<PreparedModel|Cell|Grass>
├─ owns CellHolds
├─ owns CellPlacer ── owns ReferenceWord, GroundAdopter, RingAsks, CellRows<HeldCell>, CellRows<HeldGrass>
│     and a scratch vector<GateChange>, bound by the content's gates                 [open, batch 8]
├─ owns MaterialsAhead ── owns TemplateWalk              the preload worker's
└─ owns PredictedBands

VulkanRenderer                                     pinned; members in construction order
├─ owns Instance ── owns LoaderLayers, ValidationLog
├─ owns Device
│  ├─ owns PhysicalDevice ── owns DriverProfile            the one vendor entity
│  ├─ owns MemoryAllocator ── owns MemoryBudget
│  ├─ owns Timeline, Graveyard
│  ├─ owns unique_ptr CommandPool ── owns StagingRing      made by make_unique                  [changed]
│  ├─ owns PipelineCache, PipelineTally, PipelineCodeFolder, FaultReport
│  └─ owns ContentArena ── owns ChunkSupply ── owns jthread "chunk supply" ══ bound sInFlightMost
├─ owns FrameRing ── owns FrameRecord × 2
├─ owns SceneSlots → DeviceScene ── owns SceneAcceleration, SceneBuffers, SkinTables,
│     TextureArray ── owns RowVector<Slot> ── owns unique_ptr Texture ── owns Image, Image (laid by TextureLayout)
├─ owns FrameTracer ── owns ImageArena, TraceChain; TraceKernels ── owns Job (one thread), promise/shared_future
├─ owns DisplayChain, PresentTarget, optional Presenter, PictureTracer
├─ owns Upscaler ── owns variant<NoUpscaler, FsrUpscaler, DlssUpscaler>
└─ owns GuiDrawer ── owns GuiPass, GuiTextures ── owns vector<Entry>                             [changed]

openmw-rtxtool main
└─ owns Command ── owns HostedRun ── owns Framed, SessionRequest ── owns RunPurpose{Flies|PlansOnly} [changed]
   runHosted
   └─ owns Session (EngineHost + RtxRun)
      ├─ owns RunSequence, Measurer, Stager, CameraDriver, TourWatch
      ├─ owns optional<RunRecord>                          none for PlansOnly                    [changed]
      │  └─ owns FileWriter ── owns jthread "file writer" ══ bounded queue                       [named]
      ├─ owns CardWatch ── owns jthread "card watch"
      └─ owns HomeKey ── owns jthread "home key"
```

**Every shared-ownership case, and its verdict.** None is replaced; none is serialized. No `std::shared_ptr` or
`std::weak_ptr` stands in the core, the backend, `myguirtx`, the content store or the harness.

| Case | Where | Verdict |
| --- | --- | --- |
| `std::shared_ptr<OffscreenView>` map tiles | `mwrender/localmap.hpp:173`, `mapoverlay.hpp:51`, `rtx/pendingpaints.hpp:78` | Kept: a paint waits a frame or more for its tile while `LocalMap` may let the tile go; neither holder outlives the other by rule. |
| `std::make_shared<std::vector<osg::ref_ptr<…>>>` a release | `mwrender/rtx/worldmirror.cpp:355` | Kept: one owner, moved at once into upstream's `UnrefQueue::push(std::shared_ptr<void>&&)`. |
| `std::shared_future<ValueType>` in `mFlights` | `resource/budgetedobjectcache.hpp:122,278` | Kept: one load's result goes to every thread that asked while it ran. |
| `Files::SharedFile` | `files/constrainedfilestreambuf.hpp` | Kept: upstream's shape; the last entry stream of an archive closes it. |
| `std::weak_ptr<GuardedNavMeshCacheItem>` | `detournavigator` `Job`, `MeshTile` | Upstream's. |
| promise and `std::shared_future<void> mDrawn` | `rtxvulkan/trace/tracekernels.hpp:189` | Kept: a one-shot latch that also carries the compile's exception to every asker. |
| `std::shared_future<void>` in `Job` | `rtx/common/job.hpp:90` | Kept: a future asked more than once. |
| `osg::ref_ptr<const osg::Image>` in rows, requests and passes | `rtx/scene/texturetable.hpp:92,96`; `rtx/preprocess/texturefeed.hpp:66,81`, `texture/chainpass.hpp:184`, `conversionpass.hpp:139`; `rtx/prepare/contentpreparation.hpp:201`; `rtx/mirror/cells/prepared.hpp:204,254` | Kept: upstream's cache counts the image, and a reader thread's or a hand's use must outlive the cache's own hold. Const, read only. |
| `osg::ref_ptr` keys of the identity maps and what they pin | `rtx/mirror/mirroridentity.hpp:322`, `frozenroots.hpp:72–75,192–194`, `chainkeys.hpp:89–91`, `statesetanimator.hpp`, `emitterresolver.hpp:122,127`, `released.hpp:57` | Kept: the hold is what keeps an address from being reused under a key; all let go through `Released`. `ChainKeys` lets go late (plan, batch 4). |
| `osg::ref_ptr` to templates and drawables a thread lends | `rtx/mirror/cells/prepared.hpp:94,99`, `modelmaterials.hpp:23`, `materialsahead.hpp:131,164,176` | Kept: the address is the index's key and the product outlives the loader's cache. |
| `MeshReader::mFacesOf`, `ShapeFaces::mGeometry` | `rtx/mirror/meshreader.hpp:167,221` | Kept; let go outside `Released` today (plan, batch 4). |
| `osg::ref_ptr` forced by OSG's visitors and arrays | `rtx/mirror/meshreader.hpp:208`, `cells/groundreader.hpp:69–74`, `drawableposer.hpp:47`, `rtx/view/offscreentrace.hpp:219` | Kept: the library's type; one owner in fact. |
| `osg::ref_ptr<osg::Node>` subjects and graph nodes | `rtx/view/offscreentrace.hpp:203`; `RtxRenderer::mSceneRoot`, `WorldMirror::mSea`, `TracedTerrain` | Kept: the scene graph's own counting, one fork-side holder each. |
| `osg::ref_ptr<const HeaderDerived>`, `ImageHeader::mDerived` | `rtx/preprocess/imagederivation.hpp:43`, `resource/imageheader.hpp:101,108` | Kept: immutable once made, shared by a header and its clones. |
| `osg::ref_ptr` sources of the GUI's mirrors | `myguirtx/sharedtexture.hpp:42,47`, `paintedmirror.hpp:35` | Kept: the picture is the game's; `mSeen` pins a replaced image until the mirror next draws. |
| `TextureUse::mImage` | `rtx/mirror/surfacedescription.hpp:175` | Not judged: the file was not read. |

### Call graph

```
Renderer::prepareContent(esmStore, listener)               apps/openmw/mwrender/rtx                    calls
├─ contentModels / contentLayers / contentTextures         read the registry where upstream's readers do
├─ optional<StorePreparation> prep                         engaged where the pipeline has a store   [starts threads]
│     Setup{ resources, store, hands, pipeline.getDay() }
├─ awaitOnScreen(awaitKernels)
├─ awaitOnScreen(prep->await) -> Rtx::JobProgress
├─ prep->finish() -> Rtx::ContentStats                     [I/O: the manifest, through the store's thread]
├─ prep.reset() ── Platform::trimHeap                      any earlier exit: ~StorePreparation
└─ awaitOnScreen(store.flushFor)                           the store's tail, counted by a local closure

ContentPreparation::serveJobs(Hand&)                       components/rtx/prepare, a hand's thread
├─ walkJob ── TemplateWalk::read ── MeshReader::read(content, read, ModelAt{model, 0}, into)
├─ makeChain(hand, queued, alone)                          alone = dispatch.mAlone ? &mAdmission : nullptr
│  └─ ContentPreprocessor::prepareChain | prepareConversion(input, alone) -> Making     [I/O: store]
│        └─ runCached ── key to collectKeys ── found | alone->admit -> optional<Ticket> ── make
└─ fileEnded ── PreparationManifest::keep                  the job's keys, held by the store or not

Renderer::renderFrame(frame)                               base: pacer.takeAtWorldFrame → drawFrame
└─ RtxRenderer::drawFrame
   ├─ FrameLedger::arrive(now, aside, held) -> Arrival{mSpend, mClosed}
   │     └─ mClosed, unpaused -> mStretchTimes.add, mSessionTimes.add
   ├─ Residency::openFrame
   │  └─ TextureFeed::take() -> FeedArrival
   │     ├─ FeedMade     -> stands at the hand-over; mDeferred emptied
   │     ├─ FeedFailed   -> stand(StandingFailed), drop what stood
   │     └─ FeedDeferred -> stand(what stood before); mDeferred = { period, mTick + period }
   ├─ WorldMirror::walk ── SceneExtractor::walk
   │  ├─ MeshResolver::resolve ── MeshReader::read(content, read, ModelAt{root, epoch}, into)
   │  │     └─ SceneDesc::takeMesh(tier, mesh) -> MeshHold         MeshTable::add | find+wake
   │  ├─ MaterialResolver::resolve ── SceneDesc::takeMaterial(tier, material) -> MaterialHold
   │  │     └─ TextureTable::add                                   [allocates: one run of mPathChars when new]
   │  └─ CellStreamer::collect
   │     ├─ CellSupply::retarget ── CellTable::retarget         a read no band wants given back
   │     ├─ CellSupply::awaitOwed(kind) (settled) ── CellTable::findOwed(kind)
   │     ├─ adoptRead ── CellTable::adoptCell() ── CellPlacer::holdCell
   │     └─ CellPlacer::place
   ├─ SceneExtractor::retire ── placements, meshes, materials, animator, emitters, then ChainKeys
   │     └─ MeshReader::letGoOfModel(released)
   ├─ hand-over ── SceneDesc::compact ── backend reads rows and arrivals ── SceneDesc::clearArrivals
   │     ├─ Residency: a row asked of the feed unless its mDeferred still waits
   │     ├─ Residency: the missing counted, a deferred row apart in mDeferredTextures
   │     └─ VulkanRenderer::handOver ── DeviceScene::extend ── TextureArray::execute
   │           └─ Texture::make ── Texture::layOut(device, shape) -> optional<TextureLayout>
   ├─ trace
   ├─ GuiDrawer::prepare ── GuiTextures::handOver() once ── getView(slot) const, a batch
   └─ present(PresentOf::World) ── FrameLedger::leave(now, present, spend)     the one exit

RenderingManager::describeFrame                            apps/openmw/mwrender, the main thread
└─ FrameDescriber::describe(frameSources(), wades) -> const SceneFrame&
      ├─ frameSources ── readSimulation() -> SimulationFacts            [reads MWBase::Environment]
      └─ WaterWakes::decide(water, simulated, wades) ── describeWith(sources, rings)

ScriptManager::updateVisibilityGates                       the game, between frames
└─ MWBase::World::setVisibilityGates(span<const Terrain::GateChange>)
      └─ RenderingManager ── Ground::setGates ── TracedGround ── CellStreamer::setGates
            └─ CellPlacer::setGates ── ReferenceWord::setGates; one walk of the held cells

TextureHands::make(Hand&) -> FeedOutcome                   components/rtx/preprocess, a hand's thread
├─ ContentPreprocessor::chain | convert -> Making          [I/O: store]
│  └─ runCached ── found | mAdmission->admit -> optional<Ticket> ── make
├─ Made        -> FeedMade
├─ NotAdmitted -> the file as it stands, as today, where the trace reads it so and it fits its credit; else
│                 FeedDeferred
└─ NotMade     -> today's branch: FeedFailed for a `_spec` or a BC5 normal, else the file as it stands

CellReader::readStatic | the groundcover's read            components/rtx/mirror/cells, the reader's thread
├─ finiteTransformOf(ref, path, refusals) -> optional<osg::Matrixf>
└─ readStanding ── TemplateWalk::take                      refuses a model of more parts than a part index holds
      └─ PackedStreams::append ── keyOf(mesh), keyOf(shared indices)

decodeBlocks | forEachAlpha                                components/rtx/image
└─ decodeBc2Alpha | decodeBc3Alpha(alpha, into)

Device bring-up                                            components/rtxvulkan/device
└─ PhysicalDevice::profileOf ── getRequiredFormats() -> span<const RequiredFormat>     a fold of sStorageFormats

pinModule | guardFloatArithmetic | withoutRayQueryReconvergence | readInterface        components/rtxvulkan/spirv
└─ walkInstructions(module, visit(const Instruction&)) ── Instruction::operand(at) -> uint32
                                                           [fallible: Rtx::InputError]

openmw-rtxtool tour --plan
├─ planTourRun -> SessionRequest{ PlansOnly }              no path stated
├─ runHosted                                               makes no folder
└─ Session::Session ── no RunRecord ── beginStop: the plan printed ── requestQuit -> Passed

openmw-rtxtool tour | bench | check | noise | shot
├─ plan* -> SessionRequest{ Flies{files, quitAtEnd} }
├─ Session::Session ── RunRecord::begin(files)             [I/O: removes the earlier run's]
└─ Session::finish(status) <- last stop | early end | a sequence with no stop
      └─ RunRecord::finish                                 [I/O: the record, written even with no place]

omw remote <host> <verb>                                   tools/omw
├─ the remote script: the clock held, or said not to be
├─ fetch(path) -> Fetched, an output                       [I/O: ssh test -e | host.exists, then rsync | scp]
└─ RemoteEnded.code() -> exit status

omw noise --ab | bench --ab | tour --each | repeat
└─ legs -> statuses ── exitstatus.worst() -> exit status

Launcher::GraphicsPage
├─ QProgressDialog::canceled ── DlssDownload::mEnded = Cancelled ── QNetworkReply::abort
└─ QNetworkReply::finished ── finishDlssDownload
      ├─ Cancelled -> return
      ├─ TooLarge | NotWritten -> its message
      ├─ Reply, reply->error() != NoError -> "The download failed: …"     OperationCanceledError among them
      └─ size, checksum, commit                                           as now
```

### Module layout

```
components/rtx/image/blockdecode.hpp/.cpp        decodeBc7, decodeBc2Alpha, decodeBc3Alpha, decodeBlocks
components/rtx/scene/                            texturetable, deformertable, mesh, packedstreams, scenedesc,
                                                 mesharrivals as declared above; lighttable only if the bench asks
components/rtx/preprocess/
  contentpreprocessor.hpp                        + Making
  texturefeed.hpp                                + FeedDeferred, FeedOutcome
  contentbytes.hpp                               new: ContentBytes::put, take, putRun, takeRun
  contentcodec.hpp                               the primary template and the StoredOutput concept alone
  shape/shapepass.hpp, texture/chainpass.hpp, texture/filefactspass.hpp      each + its ContentCodec specialisation
components/rtx/renderer/residency.hpp            + Deferral
components/rtx/renderer/nulldevice.hpp/.cpp      loses NullFeed → apps/components_tests/rtx/renderer/nullfeed.hpp
components/rtx/mirror/
  templates/                                     what any thread reads of a model template; knows no cell
    templatewalk.hpp/.cpp, preparedmodel.hpp, modelmaterials.hpp, contentsource.hpp
  cells/read/                                    the reader thread's
    cellreader, groundreader, groundcoversource, preparedcell.hpp, preparedground.hpp, preparedgrass.hpp
  cells/supply/                                  the hand-over
    celltable, cellsupply, cellreturns.hpp (new), readermemory.hpp
  cells/                                         the frame's, as today
components/rtx/prepare/                          includes mirror/templates, and mirror/cells no more
components/terrain/pagedcellref.hpp              + GateChange, from mwscript/visibilitygates.hpp (batch 8)
components/rtxvulkan/device/                     not in this plan: when the backend is next opened for other work
  bringup/       instance, loaderlayers, validation, physicaldevice, requirements, extensionfilter,
                 driverprofile, result, handles, owned, device
  memory/        as today, less batch, uploads, stagingring
  queue/         timeline, graveyard, readstamp, commands, batch, uploads, stagingring
  diagnostics/   gputimer, zonecounters, faultreport, buffermarkers, markerring, notfinitecensus,
                 pipelinecode, pipelinetally, pipelinereport, pipelinecache
components/rtxvulkan/spirv/spirvfile.hpp         + Instruction, which walkInstructions hands its visitor
components/rtxvulkan/texture/texture.hpp         + TextureLayout
components/rtxvulkan/trace/tracemedia.hpp        − getSea, describeSea, describeFog; + friend Testing::RendererProbe
apps/openmw/mwrender/
  simulationfacts.hpp/.cpp                       new: SimulationFacts, readSimulation
  terrainsettings.hpp/.cpp                       new: makeTerrainStorage
  framedescriber.hpp/.cpp                        no Environment
  rtx/frameledger.hpp/.cpp                       new
  rtx/storepreparation.hpp/.cpp                  new, from worldmirror.cpp
  rtx/scenecontent.hpp/.cpp                      new, from worldmirror.cpp's unnamed namespace
  rtx/classmasks.hpp                             + sWorldTraversal
apps/openmw_tests/settingscope.hpp               new: SettingScope
apps/rtxtool/model/runrecord.hpp                 + RecordFiles, Flies, PlansOnly, RunPurpose
apps/rtxtool/model/scenereport.*                 from instruments/
apps/rtxtool/instruments/png.hpp                 PngImage, a class
tools/omw/exitstatus.py, remote.py               + worst(); + Fetched, RemoteEnded
.github/kept-deleted.txt                         new
```

Dependencies: `mirror/templates → mirror/cells/read → mirror/cells/supply → mirror/cells`, `contentsource.hpp`
split from `cellworld.hpp` and `preparedmodel.hpp`, `preparedcell.hpp`, `preparedground.hpp` and `preparedgrass.hpp`
from `prepared.hpp`. The walk and the ring stay one unit, as `docs/architecture.md` records. With the folders made,
`RtxSourceTreeTest` holds the order, and the unit cycle `celltable.cpp ↔ cellsupply.hpp` and the reach
`prepare → cells` become build failures. `device/`, when it is taken: `bringup → memory → queue → diagnostics`,
`Graveyard` taking the two allocation handle types by forward declaration. `simulationfacts.cpp` includes the game's
interfaces; `framedescriber.cpp` includes `simulationfacts.hpp` and no environment.

### Decisions

- **A making put off is a third arrival, not a retry inside the hand.** Refused: the hand keeping the job, which holds
  a ring slot and every completion behind it; admitting at `ask`, which `chainadmission.cpp:60-62` already refuses
  because free memory moves between queueing and starting; one gate closing the feed, which holds back rows the store
  already has. A chain not admitted still stands as its file wherever the trace reads the file so, which is the rule
  `chainadmission.cpp` logs today; the three that cannot are deferred. Asking again later with a capped doubling is
  the tree's own answer to a state of the machine (`ArenaBlocks::refused`, `FeedAdmission::NoRoom`).
  `docs/architecture.md:209-212` refuses an admission value for *a size the content states*, which is the same at
  every asking; this is a state of the machine, so that refusal stands beside it.
- **A deferred row's wait is one optional on the row, counted on residency's tick.** Refused: a frame to ask after
  and a count of deferrals as two fields, either of which can be set without the other; a wall clock, which a
  repeated run does not share.
- **A crossing does not wait for a deferred row; a picture kept does** (the user's, 2026-12-06). The loading screen
  cannot make memory appear, and a tile painted with a stand-in is kept in the save. Refused: nobody waiting, which
  keeps such a tile; everybody waiting, which holds each crossing up to `sStandWholePatience` for one map. Cost:
  while a shortage lasts the map stops filling in, with no bound but the shortage's end; the report's
  `mDeferredTextures` is what names it.
- **A job's keys say what it owes.** The alone chain is admitted inside the preprocessor's run, after its key is
  noted and the store asked, so a chain not admitted leaves a key the store does not hold and
  `PreparationManifest::standingDigest` walks the job again. Refused: a count of chains unmade beside the keys, a
  second statement of what the keys already say; admitting before the lookup, as today, which asks the system's
  memory for a chain the store holds; a "partial" flag in the manifest, a state every reader must handle; a retry
  inside the run, which waits on memory nothing in the run frees. Cost: a job whose chain the machine can never
  admit is walked at every start, each walk a store hit and one admission asked.
- **One reader of a block's alpha, rounded to nearest; BC4 and BC5 stay rgbcx's.** BC2's and BC3's colour is four
  colours whatever the endpoints' order: "treated as though color0 > color1, regardless of the actual values"
  ([EXT_texture_compression_s3tc](https://registry.khronos.org/OpenGL/extensions/EXT/EXT_texture_compression_s3tc.txt),
  fetched). The same text states DXT5's alpha as exact fractions over 7 and 5 with no rounding, so the nearest byte
  is the one closest to what a device samples. Refused: rgbcx's floor everywhere, one step below the cover it is
  compared with; two bodies and a test that they agree, still two bodies; one `decodeAlpha(format, …)`, a switch on
  a format both callers have switched on already; BC5 through the rounded reader too, which moves every stored
  normal chain (`chainbuild.cpp:448` reads BC5 through rgbcx) by under one step of 255 and has no second reader to
  disagree with.
- **Required storage formats are derived from the one table.** Refused: requiring
  `shaderStorageImageExtendedFormats`, which "only adds a guarantee of format support" and whose enabling "has no
  practical effect", so it refuses a device over formats the renderer never stores in; the five listed by hand, the
  list this finding is. Each format is asked through `vkGetPhysicalDeviceFormatProperties`
  ([VkPhysicalDeviceFeatures](https://docs.vulkan.org/refpages/latest/refpages/source/VkPhysicalDeviceFeatures.html),
  fetched).
- **A companion and where it begins are one optional of `TextureLayout`.** Refused: an optional image beside an
  offset that means something only with it.
- **A plan-only run is a variant's case, not a flag beside the paths.** Refused: `if (!mPlansOnly)` in
  `RunRecord::begin`, which leaves the state for the next reader of `mJson`; planning outside a session, which
  cannot be, the plan being a function of where the world stands. The harness's own choice for `RunSequence`.
- **A session ends in one function.** Refused: `mRecord.finish` on the empty path as well, a second route.
- **A failed copy fails the remote run, and absence is asked of the host, not inferred.** rsync's 23 is "Partial
  transfer due to error" ([rsync(1)](https://download.samba.org/pub/rsync/rsync.1), fetched), which a file the
  remote user may not read and a full local disk also end with. Refused: a line the remote script prints, which the
  driver would have to read out of a stream it hands to the terminal (`remote.py:150-170`); rsync's
  `--ignore-missing-args`, which "suppresses that error, and does not try to transfer the file" (the same page) and
  which `scp` has no like of, so the two transports would differ. Each output's local copy is removed before the
  run, as `RunRecord::begin` removes an earlier run's, so a file found afterwards is this run's.
- **The frame behind is one `optional`, and the ledger answers what an arrival closed.** Refused: the three
  representations of "no frame before"; the sum taken in `trace()`, which a covered frame never reaches; the
  histograms and the pause inside the ledger, a `bool` parameter choosing what an arrival does.
- **The preparation is a scope-bound object in `prepareContent`.** Refused: a member of the mirror with
  `abandonPreparing`, a second phase every exit must remember; a member of `ContentPipeline`, an optional state for a
  thing that lives one call; the store's tail awaited through it, which needs nothing of it and would keep the hands'
  memory through the wait. "Manage resources automatically using resource handles and RAII" (Core Guidelines
  [R.1](https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines#rr-raii), fetched).
- **The describer is handed what the simulation says; a setting upstream's code reads stays in the registry.**
  Refused: `Environment::get()` at use, which `FrameSources`' own comment and the seam's "handed down rather than
  reached up for" already refuse; handing `MWBase::World&`, which a test must still stand whole; the sheathing
  switches, the sky's paths and vertical sync copied into `RunSetup`, a second source beside the one
  `ActorAnimation`, `sky.cpp` and the window read, which the harness would then have to write twice
  (`apps/rtxtool/framed.cpp:163-176` writes the registry for exactly these).
- **One maker for the terrain's storage, a function of the fork's** (the user's yes to the change in
  `renderingmanager.cpp`, 2026-12-06). Refused: `TerrainStorage::fromSettings` in upstream's header, two more of
  upstream's files touched for the same call; both spellings left, held together by nothing while every parameter
  of the constructor has a default. Cost: a conflict where upstream edits those eight lines, which is when the
  maker has to change.
- **A mesh and a material are taken held; the texture table's adds stay open.** `takeMesh` and `takeMaterial` are
  named and ordered as `takeTexture` and `takeReading`. Refused: an assert in each add that the caller holds next,
  which cannot see the caller; `add*` names that return holds, a second spelling of one operation; the table's adds
  made private behind a `friend`, against three builders that write rows a material then names and the scene's
  stated design (`scenedesc.hpp:254`). Cost: 326 call sites in the tests, which want one fixture helper that keeps
  the holds it takes.
- **A row's source is a sum.** Refused: the tag with asserts, which leaves the state writable; a class hierarchy for
  a closed set read by value in a flat table.
- **A path is kept once, in one buffer of runs.** Refused: the row's string with the key a view of it, since rows
  move when the table grows; the map's key with the row a view, since a steady map moves entries on erase.
- **An instruction's operands are reached only through a checked accessor, and the walk hands the instruction.**
  Refused: four size tests, after which the fifth site is written the same way; the accessor beside the raw span in
  the visitor's signature, two ways to the same words.
- **`ShaderBindingTable` uploads at its first trace, as now.** The table is made on a compile thread, which records
  nothing (`tracepipeline.cpp:98`). Refused: an `upload` the frame thread must remember once for every kernel a
  compile finished, a duty the `mutable` flag exists to spare it.
- **`PngImage` keeps its name and becomes a class.** "Use `class` if the class has an invariant; use `struct` if the
  data members can vary independently" (Core Guidelines
  [C.2](https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines#rc-struct), fetched). Refused: the rename to
  `Picture`, eighty sites changed for no fault.
- **A throw out of a submit, a wait or an acquire is terminal for the device**, written in `device/result.hpp`.
  Refused: guards that restore state after a throw, code for a recovery nothing performs.
- **No read stands outside a band, and a settled walk waits for every band's** (the user's, 2026-12-06). A read no
  band wants is given back at the retarget, as one not begun is withdrawn. Refused: the read kept for the eye's
  return and adopted by nobody, which holds a slot of `sReadAheadMost`, so eight of them stop the reader and a
  settled walk waiting past them waits for ever; the same read kept behind a flag and left out of the count, bounded
  by the kept ring's cells and not by eight; waiting for the eye band alone, which leaves a predicted band's
  adoption to the reader's clock. Cost: an eye that turns back across a band's edge has up to eight cells read
  again, on the reader's thread; a settled walk waits for predicted bands too, and settled is the harness's mode.
  Taken only once the test in batch 4 fails without it.
- **The gates are told as a batch, the whole way from the script manager.** Refused: a gate-to-cells index on the
  placer, a second structure to keep true at every adoption; a `GateWord` beside the `GateChange` the script manager
  gathers already; the batch gathered below and applied at the next walk, a state to enter and leave.
- **Shapes are cached by model and stamp.** Refused: a `beginModel`/`endModel` pair, a state to enter and leave where
  the frame's walk meets several models' drawables interleaved; by model alone, which reads a clone's stale shapes;
  a stamp value set apart to mean "a template", where equal stamps already say all a caller promises.
- **The hang watch's setting stays in `[General]` and is recorded** (the user's yes, 2026-12-06). Refused: the
  setting in the fork's own category, which stops reading a player's `[General] crash hang seconds` and files a
  watch of the whole game among the renderer's settings; a constant in the catcher, which a player can neither
  lengthen nor turn off.
- **`AsyncNavMeshUpdater::post` keeps its locks until a measurement names them** (the user's, 2026-12-06). Refused:
  one guard a post taken now, which holds the mesh's lock across the loop against the workers on an estimate alone;
  the item deleted, which leaves the next profile to find it from nothing.
- **The kept-deleted set is one file the workflow and the lint both read.** Refused: deriving it from the diff, under
  which a deleted file whose content moved (the crash catcher, the path headers) stops being a conflict; correcting
  the note's sentence alone, which leaves `files/logo/` wrong in the workflow.
- **The driver's runs go under the build folder, replaced each run**, as the harness's own default does. Refused: the
  system's temporary folder, bounded by nothing and emptied by its cleaner.
- **`mirror/` in folders by who runs the code, now; `device/` in four ordered folders, later** (the user's,
  2026-12-06). Refused: both now, the plan's largest diff for no behaviour; the templates moved out alone, which
  cuts `prepare/`'s reach and leaves `cells/` flat with its cycle; neither, where the order exists in the code
  already and nothing holds it. Cost: `device/` and `device/memory/` keep including each other unchecked until the
  backend is next opened. "Point out boundaries between layers and systems as well"
  ([matklad](https://matklad.github.io/2021/02/06/ARCHITECTURE.md.html), fetched).
- **Percentiles and medians stay as they are**: nearest rank and the lower median on both sides of the language line,
  checked for one sample, an even count and 0.5/0.95/0.99 under float rounding.

## Part 2 — Plan

Batches by the code they touch, the most felt first. Each leaves `./omw gate` green and brings its tests. Batches 1
to 6 hold every confirmed bug; 8 is taken only on a measurement; 11 is layout alone.

### 1. A refusal that may pass is not a failure

`components/rtx/preprocess/{contentpreprocessor,texturefeed,texturehands,sourceindex}.*`,
`components/rtx/renderer/residency.*`, `components/rtx/prepare/contentpreparation.*`,
`components/contentstore/store.cpp`, their tests.

- [ ] ✔ `texturehands.cpp:354-356`, `:376-378`, from `contentpreprocessor.cpp:75-77`: a store miss the arbiter
  refuses for want of memory returns the same `false` as a chain that cannot be made, so a classic `_spec` map and a
  BC5 normal map answer `FeedFailed` and a widened loose file fails its credit; `Residency` stands the row
  `StandingFailed` for its tenant's life (`residency.cpp:295-305`). Target: `Making`, `FeedDeferred`,
  `TextureResident::mDeferred`; a chain not admitted still stands as its file wherever the trace reads it so.
- [ ] Tests: a `TextureHands` with an arbiter that reports no memory, for the three cases and for a
  block-compressed colour file that must still stand as it is — every test today passes a null arbiter; a `NullFeed`
  that defers and then makes, the row asked again at the tick the wait ends and what stood kept meanwhile; a second
  deferral waits twice the first, and the ninth no longer than `ArenaBlocks::sAskAgainMost`; a deferred row that
  stands nothing is in `mDeferredTextures` and in no count of the missing, and `isSettled` is false while it waits.
- [ ] ✔ `contentpreparation.cpp:349-369`, `:413`: a chain made alone and refused by `ChainAdmission::admit` leaves
  no key (`hand.mKeys.clear()`), `--mChainsLeft` still reaches nought and the walk is kept in the manifest owing
  nothing, which `standingDigest` then holds standing on every later start; and the admission is asked before the
  store is, for a chain it may hold. Target: `prepareChain(input, alone)`, `prepareConversion(input, alone)`, the
  key noted first; `mChainsLeft` and `fileEnded` as they are. Tests: a chain refused, then a second preparation
  over the same store walks the job again; a chain the store holds is made alone with no admission asked.
- [ ] `contentpreprocessor.cpp`, `runCached`, with `preparationmanifest.cpp:171-190`: a chain that cannot be made
  notes its key and stores nothing, so its job stands in no manifest and is walked at every start, the file read
  and refused again (plausible: whether the store keeps anything of a making that failed was not read past
  `runCached`). Count such jobs over a large mod list's preparation first. Target: open until counted.
- [ ] `sourceindex.cpp:181`: `markWritten()` runs in `serialise`, before the store's thread has written; a write
  that fails is not laid again until another record is filed (plausible). Target: marked by the write's outcome.
  Test beside `aWriteIsDueOnceAnIntervalAndLandsBesideTheStore`: a write that does not land is due again.
- [ ] `store.cpp:442-477`, `:654-660`, `:890`: an entry hard-linked from another kept build and discarded can be
  adopted again before its rewrite, which `writeFile` then skips (plausible, low; heals at the next decoding read).
  Target: a bounded `mDiscarded` list `adopt` consults. Write the test first; drop the item if it cannot be made to
  fail.
- [ ] `store.cpp:292-300`: the marker is written through the three-argument `Platform::writeWhole`, whose temporary
  no sweep reaches; entries pass `mTemporaries`. Target: the marker through the same route.

### 2. One block decoder

`components/rtx/image/{blockdecode,alphaimage,imagedescription}.*`, `apps/components_tests/rtx/image/`.

- [ ] ✔ `blockdecode.cpp:70-73`: BC3's colour goes through `rgbcx::unpack_bc3`, which takes BC1's three-colour
  branch where the first endpoint is not above the second (`extern/rgbcx/rgbcx.cpp:3149`, `3036`): a flat block's
  texels of index 3 decode black. Reached by an interface image a mod ships as BC3
  (`components/myguirtx/slottexture.cpp:149`). Target: BC3's colour through `decodeFourColours`, as BC2's.
- [ ] ✔ `rgbcx.h:408-413` floors the alpha palette and `alphaimage.cpp:59-63` rounds it: endpoints 255 and 0 give
  218 through `decodeBlocks` and 219 through the cover. Target: `decodeBc3Alpha`, the one body both call, and
  `decodeBc2Alpha` beside it; BC4 and BC5 stay rgbcx's (Decisions).
- [ ] Tests: `image/blockdecode.cpp`'s swapped-endpoint case run for BC3; BC3's alpha through `decodeBlocks` and
  through the cover over all 65,536 endpoint pairs, each entry held to its fraction rounded.
- [ ] `imagedescription.cpp:158-161`, `:336-343`: `checkUploadable` promises to refuse an image of no texels and
  checks the sides alone, so an `osg::Image` that states its sides and holds no data yields a null span of non-zero
  length (plausible). Target: `Err` in `checkFormat` where `image.data() == nullptr`, with its test.
- [ ] `blockdecode.cpp:94,115,122`: three `reinterpret_cast`s with no reason beside them; `:115` decodes the first
  block to learn the format and `:121` decodes it again.

### 3. The harness's runs and the driver's answers

`apps/rtxtool/{plans,hosted,session}.*`, `apps/rtxtool/model/{runrecord,benchrun}.*`,
`apps/rtxtool/instruments/{png,framehashes,frametimes,filewriter}.*`, `apps/rtxtool/compare.cpp`,
`tools/omw/{remote,remotewindows,exitstatus,noise,benchab,repeat,tour,gate,system}.py`, their tests.

- [ ] ✔ `runrecord.cpp:142-143`, `plans.cpp:548-553`, `session.cpp:231-235`: `tour --plan` sets `mPlansOnly` and
  `mJson = out / "tour.jsonl"` on one request; `RunRecord::begin` removes the earlier record; the run prints its plan
  and quits without `finish`. The last tour's record is gone and none replaces it. Target: `RunPurpose`.
- [ ] `session.cpp:231-235` against `runrecord.cpp:310`: a flown run whose sequence planned no stop quits without
  `RunRecord::finish`, though "a record that measured no place is written all the same". Target: `Session::finish`.
- [ ] Tests: what a plan-only request may remove (`plans.cpp:435-439` asserts `mPlansOnly` and nothing of it); a
  sequence that ends with no stop writes its header.
- [ ] ✔ `remote.py:245-249`, `remotewindows.py:234-237`: a remote run whose outputs could not be copied back prints
  a note and exits with the remote's status alone, so a script reads the last run's file. Target: `Fetched`,
  `RemoteEnded.code()`; each output's local copy removed before the run.
- [ ] ✔ `remote.py:168-169`: "the GPU clock held at …" is echoed after `&&` whether or not the two properties were
  set; the script has no `set -e`. Target: the echo inside the list, and a line that says the clock was not held.
- [ ] ✔ `remote.py:275-282`, `remotewindows.py:236`: rsync's 23 and any failed `scp` are said as "was not written
  there". Target: absence asked of the host by each transport's `fetch` (`test -e`, `host.exists`);
  `test_remote.py:77-79` holds the wording to change.
- [ ] `noise.py:164-166`, `benchab.py:166-172`, `repeat.py:82-84,99-100` answer 1 for any leg, a refused line (2)
  included; `tour.py:79-82` keeps the class. Target: `exitstatus.worst()` in all four.
- [ ] `gate.py:65-67` drops each step's name. Target: a line naming the step as it starts and the one that failed.
- [ ] `system.py:150-160`, used at `noise.py:149`, `benchab.py:155`, `tour.py:98`, `repeat.py:65`: the A/B, tour and
  failed-repeat runs default to the system's temporary folder and are never removed. Target: under the build folder,
  replaced each run.
- [ ] `noise.py:94,156`: a `--cut` named twice runs two legs into one folder. Target: refused in `plan`.
- [ ] `compare.cpp:136-139`, `:203`: `measureError`, `fireflyShare` and `worstTile` index `PngImage::mSamples` by
  `4·width·height` unchecked. Target: `PngImage`, a class with the one checked constructor.
- [ ] `framehashes.cpp:375-437`, `:590-594` against `model/viewfile.cpp:319-323`: one comment says a view drawn
  twice has two stretches, the other that a name written twice is refused, and `std::binary_search` over
  `mSceneDiffering` needs an order only ascending frames give (plausible). Target: rows keyed by (stop index, frame);
  find first which run writes a view twice.
- [ ] `frametimes.cpp:194-204`: `GpuZone::mCounters` is indexed up to `mCounterNames.size()`, which the array does
  not bound. Target: an assert where the names are taken.
- [ ] `filewriter.cpp:38` starts its thread unnamed, against `docs/architecture.md:1073`. Target:
  `Platform::startThread("file writer", …)`.
- [ ] `apps/components_tests/rtxtool/perffifoposix.cpp:133`: a raw `std::thread`, which ends the binary unnamed if
  the test asserts before the join. Target: `std::jthread`.
- [ ] `gate.self_test` (`gate.py:14-18`) and `ci.yml:66` spell the driver's own tests twice. Target: CI calls the
  gate's step.

### 4. The mirror's ends of life

`components/rtx/mirror/{sceneextractor,meshreader,meshresolver}.*`,
`components/rtx/mirror/cells/{cellreader,celltable,cellsupply,cellstreamer,cellplacer,groundadopter,templatewalk}.*`,
`components/rtx/prepare/contentpreparation.cpp`, their tests.

- [ ] ✔ `sceneextractor.cpp:788-796`: `ChainKeys::retire` runs only where a material was freed, and before
  `mEmitters.retire`, though `EmitterResolver::HeldSprite::mKey` holds a key too. An effect's emitter that ends while
  the eye stands still leaves its pairs, state sets and image held until some later sweep frees a material. Target:
  emitters first, and the sweep gated on anything let go. Test: an emitter retired on a sweep that frees no material.
- [ ] ✔ `cellreader.cpp:302-306`, `:374-378`: `readStanding` files the model before `finiteTransformOf` refuses the
  reference, so a model none of whose references is finite is never lent and never given back. Target:
  `finiteTransformOf` first, taking the model's path, in `readStatic` and in the groundcover's read; a lamp's light
  files no model. Test: `ReaderMemory::mFiledModels` counts no model with parts after such a cell.
- [ ] `cellplacer.cpp:364-372`: a model's part index and a reference's placement count are narrowed to
  `std::uint16_t` under `assert` alone, a count the content supplies. Target: `TemplateWalk::take` refuses the model
  past the bound.
- [ ] `celltable.cpp:40-66`, `:129-141`, `:325-339`: under `setSettled(true)` the walk waits for the eye band's
  nearest read and then adopts any `Read` record, a kept-ring or predicted-band read whose arrival is the reader's
  timing among them, so two `repeat` processes can hold different cells (plausible). Write the test first: two runs
  with the reader held at different points adopt the same cells on the same frames, with and without a predicted
  centre and across a band's move. Target, once it fails: `relax` gives back a read no band wants and marks
  `Reading::mWanted` by the band; `findOwed(kind)` over every band, `awaitOwed(kind)`; `adoptCell` as it is. A test
  that a band's move leaves no `Read` outside the bands. The kept ring's promise for reads (`celltable.hpp:84-86`,
  and `docs/architecture.md` where it states it) is reworded to adopted cells.
- [ ] `meshreader.hpp:167,221`, `meshreader.cpp:496-504`: the last model read and its geometries are let go where
  the next is read, on the frame thread, outside `Released`. Target: `MeshReader::letGoOfModel`.
- [ ] `groundadopter.cpp`: `row.mNormal != Shaders::NO_TEXTURE` after `add(…).at()` holds only because `~0u` is both
  constants' value; the diffuse two lines up asks `sNoRow`. Target: ask `sNoRow`.
- [ ] `contentpreparation.cpp`, `walkJob`: sorts from `hand.mFiles.begin() + 1`, defined only because two callers
  push the job's name first. Target: an assert, or the name kept apart.
- [ ] `cellstreamer.cpp:62` restands every switched placement before `:80` drops them all at a world change. Target:
  `setNightDay` after the `forget`.

### 5. The game-side owner

`apps/openmw/mwrender/rtx/{rtxrenderer,frametimer,frameledger,worldmirror,storepreparation,scenecontent,`
`contentmodels,keptsources,contentpipeline}.*`,
`apps/openmw/mwrender/{framedescriber,simulationfacts,terrainsettings,renderer,renderingmanager}.*`,
`apps/openmw_tests/{settingscope.hpp,mwrender/}`.

- [ ] ✔ `rtx/frametimer.hpp:70-72`, `frametimer.cpp:38-44`, `rtxrenderer.cpp:959-960`: `mLeft` is a plain time
  point at the clock's epoch, and `gapTo` subtracts it before any frame left: the first frame's `Timing::Update` is
  the monotonic clock's age. Target: `FrameLedger`.
- [ ] `rtxrenderer.cpp:557`, `:1031`, `:1290`: every world frame adds its present and only `trace()` takes the sum,
  so the presents of the main menu's frames land on the first traced frame's `Present`. Target:
  `FrameLedger::leave` from `present(PresentOf::World)` alone.
- [ ] Tests (`frameledger.cpp`): the first arrival is all noughts and closes nothing; the second closes the first;
  three covered frames and then a traced one carry one frame's present each.
- [ ] `rtx/worldmirror.hpp:93-115`, `worldmirror.cpp:228-328`, `rtxrenderer.cpp:580-637`: the loading screen's
  preparation is five methods, a pimpl and five null tests on the mirror, with a hand-made guard to abandon it on
  every exit. Target: `StorePreparation`, `rtx/scenecontent.hpp`; the store's tail awaited off the store, in
  `prepareContent`.
- [ ] `framedescriber.cpp:57`, `89-99`, `114`, `132-134`: nine facts, the sky, the player's cell and who wades are
  reached through `MWBase::Environment::get()`, so its test file holds one test, of `placeOf`. Target:
  `SimulationFacts`, `readSimulation`, `describe(sources, wades)`; tests of `describe`, `describeStill`, the sorted
  jumps and the step taken once.
- [ ] `apps/openmw_tests/mwrender/contentmodels.cpp:65-69`, `renderer.cpp:269-297`, `readworld.cpp:436-451` write
  process-wide settings and put a literal back, which a failed assertion skips. Target: `SettingScope`. The registry
  reads in `rtx/` stay, being of settings upstream's code reads too (Decisions).
- [ ] `renderingmanager.cpp:152-159` and `rtx/contentmodels.cpp:129-134` each build a `TerrainStorage` from the same
  five settings, every parameter of whose constructor has a default. Target: `makeTerrainStorage`, called by both;
  upstream's eight lines become one, recorded in `.notes/UPSTREAM.md` with the user's yes of 2026-12-06 and its
  cost, a conflict where upstream edits them.
- [ ] `keptsources.cpp:11-15` and `worldmirror.cpp:245-248` each compute the session's day. Target:
  `ContentPipeline::getDay`.
- [ ] `renderer.cpp:182` rests a hidden interface frame by `std::this_thread::sleep_for` where `framepacer.cpp:56`
  waits by `SDL_DelayPrecise` and says why. Target: one wait.
- [ ] `rtxrenderer.cpp:186` a C array of `std::pair`; `tracedterrain.cpp:138,179`, `contentmodels.cpp:42,64`
  template parameters with no concept; `tracedterrain.cpp:247` a `static_cast<BandView*>` on trust where
  `tracedgroundcover.cpp:33` asserts first.

### 6. What a device is asked, and what a module may hold

`components/rtxvulkan/device/{requirements,device,driverprofile,gputimer,result}.*`,
`components/rtxvulkan/device/memory/formats.hpp`,
`components/rtxvulkan/spirv/{spirvfile,spirvpin,spirvinterface,spirvdigest}.*`,
`components/rtxvulkan/vulkanrenderer.*`, their tests.

- [ ] ✔ `requirements.cpp:322-331`: storage-image support is asked for R8 and RGBA16 alone, while images are also
  stored in R16F, RG16F, R8UI, RG8 and R16 (`shaders/shared/{fogvolume,fsr,shadow,dlss,accumulate}.h`,
  `components/rtx/shaders/gbuffer.h:57,107`), all optional. A device lacking one is chosen and fails at
  `vkCreateImage`. Target: `StorageFormatRow::mSupport`; a test holding the modules' image formats and the table's
  `Optional` rows equal, each way.
- [ ] ✔ (the first three sites) `spirvpin.cpp:622-627`, `:629-631`, `:646`, `:1587`, `:1615` index `operands`
  raw where every other case uses `operandAt`: an instruction shorter than its opcode reads past itself where
  `pinModule` documents `InputError`. Target: `Instruction`, handed by `walkInstructions`, so `spirvinterface.cpp`'s
  22 raw reads and `spirvdigest.cpp`'s one go with `spirvpin.cpp`'s 14; a row of a too-short instruction in
  `whatCannotBePinnedIsRefusedByName`, for `pinModule`, `guardFloatArithmetic` and
  `withoutRayQueryReconvergence`.
- [ ] `spirvinterface.cpp:429-437`: a member index is refused only past the module's size. Target: held to the
  structure's own `OpTypeStruct` member count.
- [ ] `vulkanrenderer.cpp:309-323`: `mShownRadiance` is nulled only `if (moves.mRenderExtent || moves.mArena)`
  inside a block that also releases targets for a moved upscaler, trace or output extent (plausible; read by
  `RendererProbe` alone). Target: nulled unconditionally in the block.
- [ ] `device/memory/batch.cpp:149-158`, `contentarena.cpp:89-117`, `present/presenter.cpp:233-262` are right only
  while a thrown `VkResult` ends the device. Target: the rule written in `device/result.hpp`; no code.
- [ ] `device.cpp:248`: `mPool.reset(new CommandPool(*this))`. Target: `std::make_unique`, a passkey if the
  constructor stays private.
- [ ] `driverprofile.cpp:38`: the AMD ray-query workaround holds for every later driver. Target: bounded by the
  version once a fixed one is known; until then the comment says what observation closes it.
- [ ] `device.cpp:87,146` call `std::strcmp` without `<cstring>`; `gputimer.cpp:33-35`'s comment gives a reason the
  code no longer has; `device.hpp:62` puts an input (`mAskedExtensions`) in the record a caller reads the outcome
  from.
- [ ] `apps/components_tests/rtxvulkan/present/presenter.cpp` brings up an instance, a surface and a device for each
  of four tests and once more in the death test's child. Target: one suite-level device.

### 7. The scene's tables

`components/rtx/scene/{scenedesc,texturetable,deformertable,mesh,meshtable,mesharrivals,packedstreams,`
`compositequeue,materialtable}.*`,
`components/rtx/CMakeLists.txt`, `apps/components_tests/rtx/{scene,sourcetree.cpp}`. Touches most of
`scene/scenedesc.cpp`'s 58 tests.

- [ ] `scenedesc.hpp:114-145`, `meshtable.cpp:198-207`, `texturetable.hpp:163-186`: `addMesh`, `addMaterial` and
  `MeshTable::find` hand back rows nothing holds, and `SceneDesc::isConsistent`, a debug walk of every row, is what
  finds one. Target: `takeMesh`, `takeMaterial`; `MeshTable::find` called by the take alone; one fixture helper for
  the tests' 326 call sites. The texture table's adds stay public (Decisions).
- [ ] `texturetable.hpp:66-118`, `deformertable.hpp:67-95`, `mesh.hpp:225-283`: flat records under a kind tag;
  `TextureTable::release` switches on the tag (`texturetable.cpp:242-272`); `wake` leaves `mFormat` set while
  `mImage` is null. Target: the variants and `DeformedBy` above.
- [ ] `texturetable.cpp:66`, `:84`, `:117`: a new texture's path is built twice, a bake's a third time, and
  `scene/scenedesc.cpp:346-358` counts zero allocations with a fourteen-character path that fits inside the string.
  Target: `mPathChars`; the test with a path as long as content's.
- [ ] `meshtable.cpp:75-79` hashes a shared index run on the frame (96 KiB a land chunk by its own comment) after
  `packedstreams.cpp:170` keyed the mesh on the reader's thread; `MeshTable::reserve` covers every keyed set but
  `mSharedIndices`. Target: `PackedMesh::mSharedIndexKey`.
- [ ] `mesharrivals.cpp:119-135`: past 64 MiB each of seven streams is replaced by an empty vector, so the next
  crossing grows them from nothing on the frame; `ArrivedRuns::clear` likewise at 1 MiB. Target: cut back to the
  kept bound inside `clear`. The test's bound handed in, so it fills kilobytes and not 68 MB.
- [ ] `compositequeue.cpp:84-100` doubles its ring on a frame and states no bound. Target: reserved at the scene's
  material room; `wait` asserts room.
- [ ] `common/halffloat.hpp`, `common/maproom.hpp`, `common/steadymap.hpp`, `image/alpharange.hpp`,
  `scene/structurerevision.hpp`, `world/cloudshell.hpp`, `world/nightsky.hpp` are in no list of
  `components/rtx/CMakeLists.txt`; `RtxSourceTreeTest` holds this for the backend alone
  (`sourcetree.cpp:926-943`). Target: the test walks both files.
- [ ] `deformertable.hpp:25`, `instancerecord.hpp:22` name `std::array` without `<array>`; `world/frameworld.hpp`'s
  `describeWorld` writes a `WorldOptions` whole through an out-parameter.

### 8. Work a batch does once — measure first

Every figure here is an estimate. `./omw profile` at the widest reach, and a bench of a crossing and of a story's
step, before any of it; an item whose cost does not show is deleted.

- [ ] `cellplacer.cpp:123-135`: `setGate` walks every held cell with an `equal_range` each, once a gate; a thousand
  gates over 625 to 4,225 held cells is 0.6 to 4.2 million visits on the frame a story steps. Target: `setGates`,
  the span handed down from `ScriptManager::updateVisibilityGates`. `MWBase::World`, `MWWorld::World` and
  `RenderingManager` each change the one method the fork added to them (`.notes/UPSTREAM.md`, "The visibility
  gates"): a change in upstream's files, asked of the user with the bench's figure.
- [ ] `meshreader.cpp:488-494`: `gatherBeside` clears and re-walks the whole model for every drawable; the faces are
  cached a model and the shapes are not. 300 shapes over 600 nodes is 180,000 visits a model. Target: `ModelAt`.
- [ ] `cellplacer.cpp:698-788`: `place` runs `askByDistance` and a `partition_point` through two row tables for
  every held cell on every frame, moved eye or not; `:319-329` moves every turned placement likewise. Target: a cell
  whose distance to the eye did not change skips the search, as it skips the asks.
- [ ] `scene/lightgrid.cpp:106-110`: a change in the lamp count runs `build`, up to 1 MiB of entries rewritten and
  uploaded on the frame a torch is lit. Target: `LightTable`, only if the bench names a cost.
- [ ] `preprocess/contentcodec.hpp:235`, `scene/packedstreams.cpp:144-145`: a split normal is unpacked at every store
  hit and packed again. Target: the pass's output in the device's words.
- [ ] `detournavigator/asyncnavmeshupdater.cpp:432`, `:927`: `post` locks the mesh once a changed tile on the main
  thread, some 40 ns a tile uncontended by estimate. Upstream's file: by the user's answer of 2026-12-06 nothing is
  edited until a profile or a tour's navigator rows name these locks, and the change is then asked with its figure.

### 9. The backend's small ones

`components/rtxvulkan/{texture,gui,trace}/`, `components/myguirtx/rendermanager.cpp`, their tests.

- [ ] `texture/texture.cpp:143-149` and `:182-183` each work out where a companion stands, agreeing only through the
  slot's alignment; `make` asks the driver four times where two answer; `:194` counts a refused shape as nought
  bytes. Target: `TextureLayout`.
- [ ] `gui/guitextures.hpp:122,124,137`: three parallel vectors a slot. Target: `Entry`.
- [ ] `gui/guitextures.hpp:63`, `gui/guidrawer.cpp:78`: `getView` defers the upload batch as a side effect, the only
  thing ordering a frame's uploads ahead of its draw. Target: `handOver()` named in `prepare`; `getView` const.
- [ ] `gui/guidrawer.cpp:79-83`: one condition asserted in debug and skipped in release; the skip is dead behind
  `myguirtx/rendermanager.cpp:218`. Target: the assert alone.
- [ ] `texture/texture.hpp:295`, `texture.cpp:484`: `TextureArray::Slot::mGeneration` is written and never read.
  Target: asserted where a stand names `mFrom`, as `bottomlevelstore.cpp:223` does, or deleted with its comment.
- [ ] `trace/tracekernels.cpp:331-354`, `:459-464`: the single kernels' names twice and `sSingles = 5` by hand.
  Target: the `sSingles` table.
- [ ] `trace/tracemedia.hpp:60,63,66`: three public methods whose one caller is `Testing::RendererProbe`. Target: a
  `friend` line.
- [ ] `myguirtx/rendermanager.cpp:228-229`: a `push_back` and a `bit_cast` a vertex. Target: one `resize` and one
  copy a batch.
- [ ] `trace/tracechain.cpp:74-75`: two asserts carry one message; `texture/texture.cpp:387`: a `count(slot)` that
  does nothing.
- [ ] Tests: no test draws a frame through the whole tuple while the wanted one is unmade
  (`TraceKernels::tupleFor`), the path a player's first frames take; `TexturesHeld::mBytes`, `mBySource` and
  `mCanvasBytes` are asserted nowhere; `TextureArray::bakeComposites`' drop and queued-twice branches are unnamed.

### 10. Notes, records and one-liners

- [ ] ✔ `.notes/UPSTREAM.md:6-7`, `:16` say `upstream.yml` keeps every deleted path deleted; 42 of the 318 files
  deleted since the base match no entry of `kept_deleted` (`.github/workflows/upstream.yml:205-237`), `files/logo/`,
  the logo shaders, `components/platform/filestdio.cpp` and upstream's crash catcher among them, and
  `docs/CMakeLists.txt` is listed though upstream has none. Target: `.github/kept-deleted.txt`, the lint, and the
  note's sentence.
- [ ] ✔ `.notes/UPSTREAM.md` has no entry for the hang watch: `crash hang seconds` in `files/settings-default.cfg:432`,
  `mCrashHangSeconds` in `components/settings/categories/general.hpp:35`, `Crash::setHangLimit` in
  `apps/openmw/main.cpp:65`. Target: one bullet under "What a crash report says", by the user's yes of 2026-12-06,
  with its reason and its cost, a conflict where upstream edits those lines. The entries at `:528` and `:539` are
  dated 2026-12-07, after the day they were written.
- [ ] ✔ `.notes/todo.md:12`, a tracked file, holds an account at a private address, a second private address and
  two machines' names. Target: out of the tree.
- [ ] ✔ `docs/architecture.md:275-279` and `283-286` state `FrameReader::freeze`'s decision twice; `:1119-1127` and
  `:1130-1140` state a stop, its motion and a verb's plan twice. Target: one bullet each.
- [ ] ✔ `apps/launcher/graphicspage.cpp:232`, `:291`: the request carries a 60 s transfer timeout, Qt ends a timed
  out reply through the same `abort()` and `OperationCanceledError` as a caller's
  ([`_q_transferTimedOut`][qt-timeout], fetched), and the page returns silently on that code. A stalled download
  ends with no word. Target: `DlssDownload::Ended`.
- [ ] `.github/workflows/deps.yml:49`: `gh release view … > /dev/null 2>&1` reads every failure as "not published"
  (plausible). Target: absence told from failure.
- [ ] `components/resource/cachebudget.cpp:120-121`: the comment says a concurrent insertion makes the look evict
  less than `most`; it evicts more. Target: the comment.
- [ ] `components/crashcatcher/crashpadclient.cpp:299`: `(void)owned;`. Target: `[[maybe_unused]]`.
- [ ] No test names `WeatherManager::getMoonPhase`, `RenderingManager::getFieldOfView`'s override,
  `Debug::lockLog`, `MouseManager::takeFrameMotion` or `Platform::sweepStalePartial` (by name search).

### 11. Layout

Moves alone; no behaviour. After everything above.

- [ ] `mirror/cells/`: forty flat files of what three threads own; `prepare/contentpreparation.cpp` includes
  `cells/templatewalk.hpp`, `prepared.hpp` and `cellworld.hpp` for types that know no cell; `prepared.hpp` declares
  eleven types, four of them major; `celltable.cpp ↔ cellsupply.hpp` is the slice's one unit cycle, through
  `CellReturns`. Target: `templates/`, `cells/read/`, `cells/supply/`, `cellreturns.hpp`; `RtxSourceTreeTest` and
  `docs/architecture.md`'s table of the core's folders name them.
- [ ] Not in this plan, by the user's answer of 2026-12-06; taken when the backend is next opened for other work.
  `rtxvulkan/device/`: nine non-memory headers are included from `device/memory/` and eight non-memory files include
  memory headers. Target: `bringup/`, `memory/`, `queue/`, `diagnostics/`.
- [ ] `preprocess/contentcodec.hpp:19-20,30-87`: the byte primitives share a header with every pass's codec, so
  `stampedrecords.hpp`, `sourceindex.cpp` and `preparationmanifest.cpp` compile every pass. Target:
  `contentbytes.hpp`.
- [ ] `renderer/nulldevice.hpp:136-182`: `NullFeed` is named by four test files and by nothing that ships. Target:
  the test tree.
- [ ] `apps/rtxtool/instruments/scenereport.cpp` includes `<apps/openmw/mwrender/rtx/framereport.hpp>`, and
  `RtxSourceTreeTest` (`sourcetree.cpp:635`) would pass a game header from `instruments/`. Target: `model/`.

## Coverage

**The suites, run once** (debug, a high-end NVIDIA laptop GPU): `components` 7.0 s and 7.3 s over two shards,
`openmw` 1.6 s, the crash matrix 10.2 s, all passing; the two tests past a second there are upstream's navigator
tests (2.1 s and 1.5 s). The GPU binary's four shards failed 17 tests. Those read were the machine's: another
program held about 70% of the card's memory at full use, and `vkCreateDevice` refused or `Testing::budgetForCap`
found no room for the cap it asks; not every failure was read, and none was run again on a free card. The GPU
binary's times from that run (21 to 24 s a shard; three tests past 2 s, in `trace/ripplepass.cpp` and
`trace/visibility/shadow.cpp`) are not to be quoted. It owes one run on a free card.

**Read in full:** `components/rtx/{common,image,scene}`; the code of `frame`, `world`, `environment`, `view`,
`tables`; the mirror's walk, resolvers, identity maps, cell table, supply, reader, placer and streamer and all of
`prepare/`; `components/contentstore`, `preprocess/` and most of `renderer/`; every header and source of the
backend's top level, `device`, `pipeline`, `spirv`, `display`, `present` and `frame`; about 60% of the backend's
`scene`, `trace`, `texture`, `denoise`, `upscale` and `gui`, and `myguirtx`; the seam, its satellites and all of
`mwrender/rtx/` but `debugwalk.cpp`; the harness's session, plan, record, comparison and statistics paths and ten of
the driver's modules; `ci.yml`, `rtx-release.yml`; `.notes/UPSTREAM.md`; the resource caches, budget and arbiter, the
platform's POSIX files, the navigator's updater and cache, the world-position path.

**Not read, and so not spoken for:**

- About 21k of the backend's 26k lines of GLSL: `trace/{visibility,landing,panes,media,unbounced,paint,lamplists}`,
  most of `lib/`, all of `scene/`, `texture/`, `gui/` and the FSR kernels. The backend's "no bug" is of what was read.
- The backend's texture passes, most denoise passes, the sprite and stress passes, `structurebuild.cpp`,
  `toplevelpackpass.cpp`, the NGX library files.
- Some 35 small headers and helpers of the mirror (`surfacedescription`, `modelderivation.cpp`, `modelfold`,
  `posecull`, `drawableposer`, `billboardfacing` among them); `shaders/look.h`.
- Test bodies almost everywhere: tests were judged by name, fixture and search.
- `glrenderer.cpp` and the other `gl*` files of the seam; the diffs of 62 of upstream's files in `mwrender` and the
  large ones of `localmap`, `globalmap`, `characterpreview`, `sky`, `water`.
- The harness's `options.cpp`, tour and film planning, most of the record's JSON writer, `stager`, `cameradriver`,
  `checks`; the driver's `tidy`, `deps`, `package`, `kernels`, `liveness` and the rest; every `cmake/*.cmake`,
  `vcpkg/`, most of `upstream.yml` and `deps.yml`.
- About 3,000 lines of the crash monitor and package and every `*win32.cpp` of it; the platform's Windows, heap, fifo
  and thread files; `resource/entrybytes.cpp` past line 140; `components/graphite`, `components/sky`;
  `FontLoader::fit` and the GUI's refit; the editor; 385 of upstream's files whose changes name something the notes
  name. The mechanical rewrite itself was separated by script — of 2,487 modified sources, 1,128 are identical once
  integer spellings, includes, guards, whitespace, casts and qualifiers are stripped, and 12 statements change an
  integer type off the mapping, none a hazard.

**Upstream's, not ours** (listed, not planned): `ConstrainedFileStreamBuf` drops its buffer on `tellg()`
(`constrainedfilestreambuf.cpp:105-116`; the fork rewrote this function, so it is the nearest to a plan item);
`ImageManager::getImage` keys by path alone, so the first caller's `disableFlip` decides (`imagemanager.cpp:81-84`);
three touchpad events call `mConListener` unchecked (`sdlinputwrapper.cpp:203-209`); `filewin32.cpp:39,56` throw
`std::runtime_error` where the POSIX file throws `std::system_error`; an idle navigator worker wakes every 10 ms
(`asyncnavmeshupdater.cpp:825`); `postprocessor.cpp:387` polls with a 5 ms sleep.

[qt-timeout]: https://raw.githubusercontent.com/qt/qtbase/6.8/src/network/access/qnetworkreplyhttpimpl.cpp
