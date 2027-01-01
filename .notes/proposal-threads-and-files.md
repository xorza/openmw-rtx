# Proposal: one owner for threads, one for files

Every thread is started by one object and every file is reached through another. `main` makes one of each and hands them
down. Every lock has a name. That gives one place to count, limit and measure from, and a lint that keeps new code from
going round it. What it makes possible later is in `.notes/todo.md`.

The numbers are in `docs/research/2027-01-01-threads-and-files-of-a-start.md`.

## What is wrong

- **Nobody can say how many threads run, or why.** Each owner sizes itself from the CPU count, blind to the others, and
  upstream's threads have no name.
- **Nobody can say which files are read, or how often.** A cold start opened `Morrowind.esm` 11,406 times, and it took
  `strace` to find out.
- **Nothing stops the next one.** Any file may write `std::thread` or `std::ifstream`.

## Who owns them

```
main ── Threads::ThreadSystem          made first, goes last
     ── Disk::FileSystem
     ── Files::ConfigurationManager    (disk)
     └─ OMW::Engine                    (configuration, threads, disk)
          ├─ VFS::Manager              (disk)      every read of the game's content
          ├─ ContentRead               (threads, disk)
          ├─ WorkQueue, SoundManager, ResourceSystem                          (threads)
          ├─ World → PhysicsSystem, Navigator, NavMeshPreparation             (threads)
          ├─ WindowManager → MenuVideo (threads); Console, LogFacility        (disk)
          ├─ LuaManager → Worker       (threads); LuaStorage                  (disk)
          ├─ StateManager, InputManager                                       (disk)
          └─ RendererSpec              (threads, disk)
               └─ RtxRenderer ─ ContentPipeline → Store, TextureHands
                              ├ CellStreamer    → CellSupply
                              ├ StorePreparation, while it starts
                              └ VulkanRenderer  → ChunkSupply, TraceKernels, PipelineCache
```

- **`main` owns them, not the engine.** The configuration is read before there is an engine.
- **They travel as constructor parameters**, as the configuration does. Whoever holds a `VFS::Manager` has its files
  already, so code that only reads content does not change. The settings are static, so their `load` and `save` are
  handed the `FileSystem` at the call.
- **The harness makes its own pair**, and so does each test, which is why "only one" is not built into the classes.
- **Both may be called from any thread.**

## Threads

In `components/threads`, a file each for `ThreadSystem`, `Thread` and `Crew`, beside `Job`, `Monitor` and `OwnedBy`.

```cpp
namespace Threads {
enum class Priority : std::uint8_t {
    Normal,
    /// Only where nothing else wants a CPU (`Platform::lowerThisThreadToIdle`). A refusal is logged.
    Idle,
};

/// A thread started by a `ThreadSystem`: stopped and joined as it goes or is assigned over. Move-only. Nothing else can
/// make one that runs.
class Thread {
public:
    Thread() = default;
    bool isStarted() const;
    void requestStop();
};

/// The threads of one batch, as `Thread` is one: all asked to stop before the first is joined.
class Crew {
public:
    Crew() = default;
    void requestStop();
};

class ThreadSystem {
public:
    /// @param cpus how many CPUs the process may use.
    explicit ThreadSystem(std::size_t cpus);
    /// Asserts that every thread it started has ended.
    ~ThreadSystem();

    /// One thread that waits most of its life: the store's, the sound's, Lua's.
    template <class Work>
    Thread start(std::string_view name, Priority priority, Work work);

    /// How many hands a crew of `hands` gets for `count` pieces of work.
    std::size_t countHands(Hands hands, std::size_t count) const;

    /// `work(hand, stop)` on `countHands(hands, count)` threads, for work that keeps a CPU busy until it is done.
    template <class Work>
    Crew startCrew(std::string_view name, Hands hands, std::size_t count, Work work);

    /// As today. At `Priority::Idle` the calling thread is lowered with the others and stays so.
    template <class Equip, class Body>
    void runInParallel(std::string_view name, std::size_t count, Hands hands, Priority priority,
        const std::stop_token& stop, Equip equip, const Body& body);
};
} // namespace Threads
```

- **Two ways to start, because there are two kinds.** A thread that waits costs no CPU, and its owner needs it to
  itself. Hands that compute compete with all others, so their number is the system's to say. Bevy parts its
  [IO and compute pools](https://github.com/bevyengine/bevy/blob/main/crates/bevy_app/src/task_pool_plugin.rs) for the
  same reason.
- **No caller names a number of hands.** It says `Every`, `AllButOne` or `Half`; the two places that work out a half and
  all but one by hand do so too. Limiting the threads later is then a change in `countHands`.
- **A count the player sets is started one by one**: the physics, the work queue, the navigator.
- **`Job::start` takes the system**, and is otherwise as it is.
- **The kernels nobody waits for run at idle priority** *(user)*: those a start goes on without, compiled beside the
  content's preparation and then beside the game. On a first start the preparation took 1.08 s so, and 1.22 s with them
  at normal priority. A frame that wants such a kernel draws with the full one meanwhile, as now.

## Locks

A new library, `components/common/locking`. It is in `common` because containers there hold locks, and may not depend
on `components/threads`.

```cpp
namespace Common {
/// What a report calls a lock. Made of a literal alone, and kept as its address.
class LockName {
public:
    consteval LockName(const char* text);
};

/// A standard mutex with a name, one for all the locks of a kind. Locked through the standard's own guards.
template <class Held>
class NamedMutex {
public:
    explicit NamedMutex(LockName name);
    void lock();
    bool try_lock();
    void unlock();
    /// And the shared three, where `Held` has them.
};
using Mutex = NamedMutex<std::mutex>;
using SharedMutex = NamedMutex<std::shared_mutex>;
using RecursiveMutex = NamedMutex<std::recursive_mutex>;

/// `std::condition_variable` over a `Mutex`.
class Condition {
public:
    template <class Ready>
    void wait(std::unique_lock<Mutex>& lock, Ready ready);
    /// Whether it was `ready` before `deadline`.
    template <class Ready>
    bool waitUntil(std::unique_lock<Mutex>& lock, std::chrono::steady_clock::time_point deadline, Ready ready);

    /// Until a notify, `deadline` where there is one, or nothing at all: only for a loop that asks again what to do.
    void waitForAny(std::unique_lock<Mutex>& lock, std::optional<std::chrono::steady_clock::time_point> deadline);

    void notifyOne();
    void notifyAll();
};
} // namespace Common
```

- **Every lock is a named one** *(user)*, upstream's too, and stays beside the data it guards. No object is passed for
  it. So far the name is only kept; what reads it is the first measurement of waits, in `todo.md`.
- **A wait says what it waits for.** A condition variable may wake for no reason, and the physics' wait forgets that:
  it returns while the workers still run. With `Condition` the short way to wait is the right one.
- **A `Condition` of our own, not `std::condition_variable_any`**, which takes any lock but
  [may be slower](https://en.cppreference.com/w/cpp/thread/condition_variable_any). It stays where a wait ends by a
  stop token, which only it can do.
- **`ScopeGuarded` takes the name first.**

## Files

A new library, `components/disk`. The name keeps it apart from `VFS`, which is the game's tree of files over it.

```cpp
namespace Disk {
/// A file open to be read by position, by any number of threads at once. Move-only.
class File {
public:
    Result<std::size_t, std::error_code> readAt(std::uint64_t offset, std::span<std::byte> into) const;
    Result<std::uint64_t, std::error_code> size() const;
};

/// One of a folder's entries, a link as what it leads to.
struct Entry {
    enum class Kind : std::uint8_t { File, Folder, Other };
    std::filesystem::path mPath;
    Kind mKind = Kind::Other;
};

class FileSystem {
public:
    Result<File, std::error_code> open(const std::filesystem::path& path);
    /// Closed where the system refused.
    Platform::AppendFile openToAppend(const std::filesystem::path& path, Platform::AppendStart start);

    Result<void, Platform::IoError> readWhole(const std::filesystem::path& path, ByteBuffer& into, std::size_t most);
    Result<void, Platform::IoError> readWhole(const std::filesystem::path& path, std::string& into, std::size_t most);
    /// Also with a folder for the temporary, and for one buffer or text, as `Platform::writeWhole` today.
    Result<void, Platform::IoError> writeWhole(const std::filesystem::path& path,
        std::span<const std::span<const std::byte>> parts, Platform::Durability durability);

    Result<Platform::FileStat, std::error_code> stat(const std::filesystem::path& path);
    /// Whether `stat` answers.
    bool exists(const std::filesystem::path& path);
    Result<std::vector<Entry>, std::error_code> list(const std::filesystem::path& folder);

    Result<void, std::error_code> makeFolders(const std::filesystem::path& folder);
    Result<void, std::error_code> rename(const std::filesystem::path& from, const std::filesystem::path& to);
    Result<void, std::error_code> remove(const std::filesystem::path& path);
    Platform::RemovedSome removeSome(const std::filesystem::path& folder, std::uint32_t most);
};
} // namespace Disk
```

- **It holds no state at first.** It is passed for the right to call it, as Zig passes
  [`std.Io`](https://andrewkelley.me/post/zig-new-async-io-text-version.html) and Rust's
  [`cap-std`](https://github.com/bytecodealliance/cap-std) a `Dir`. The record of reads goes inside it later, and no
  caller changes.
- **A file is written whole or appended to, never in place.** That ends the two saves in `ISSUES.md` that can leave a
  cut file.
- **A folder's entries are our own type.** A `std::filesystem::directory_entry` asks the disk again behind the
  caller's back.
- **No purpose is stated at a call.** A report can tell content, store, saves and settings apart by the folder, and the
  reader by its thread's name.
- **The streams stay in `components/files`**, over a shared `Disk::File`, and a content file's becomes one of them in
  place of a `std::ifstream`.
- **Questions about a name stay the standard's**: the current folder, the temporary one, whether two paths are one file.

### The land's file is opened once

`ESM::Land` keeps the name of its content file and opens it for each cell, deep in the records where no `FileSystem`
reaches. The land store keeps the open files instead, and lends them:

```cpp
// Store<ESM::Land>, filled as the content is read: a file for each content file that has land, by its index, and none
// for a land the game made, which has its data already
const Files::SharedFile& fileOf(const ESM::Land& land) const;

// ESM::Land
void loadData(std::int32_t dataTypes, LandData& data, const Files::SharedFile& file) const;
```

- **The terrain's cache, the navigation mesh, Lua and the harness's map hand it over**, each of which has the store.
- **It holds a file open for each content file with land, until the game ends.** The Repack has 12 content files, and
  Linux allows a process 1,024 open files by default. An editor can still replace one: the game goes on reading the
  old, whose positions it knows.

## What keeps code from going round them

**One lint, in `.clang-tidy`'s `CustomChecks`**, over upstream's code too and on both systems in CI. It refuses:

- `std::thread` and `std::jthread`, `std::async`;
- the standard's and OpenThreads' mutexes, and `std::condition_variable`;
- the file streams, `std::filesystem`'s iterators and entries, and those of its functions that reach the disk;
- `fopen`, and what SDL and OpenSceneGraph open by name;
- `Platform`'s own calls for a thread or a file.

It refuses the types and not their construction, as the physics makes its threads inside `vector::emplace_back`, where
a search for constructions sees nothing. `std::thread::id` and what a template is instantiated with are let through.
The queries were tried on a handful of sources each and found the uses known to be there, all but the one for
`std::async`, of which there is no use. The step that turns a rule on first shows that it finds a known one.

**It lets through, by folder:** `components/threads`, `disk`, `platform` and `common/locking`, which are what it guards;
the crash catcher and the log's set-up, which work before these objects exist and while the process dies;
`components/testing`, the tests and the benches; and the programs beside the game: the launcher, the wizard, the
importer and `rtxbuild`. Those still make a `FileSystem` for the components they call. One place carries a `NOLINT`:
the writer of BSA archives, which writes in place and which only tests call.

**Two smaller checks:** the assert that every thread has ended, and a source rule that a `ThreadSystem` and a
`FileSystem` are made in a program's `main`, in tests and in benches alone.

**What nobody here can hold:** the threads and files of the graphics driver, SDL, OpenAL and FFmpeg, and of the video
player and the key bindings' XML reader in `extern/`, which holds what the fork takes as it is (`docs/build.md`). They
can be counted from outside.

## Upstream's files

**All of upstream's code goes through them** *(user)*, recorded in `UPSTREAM.md` with each step. About 85 of its files
name a thread, a lock or a file today: 15, 42 and 38, some of them two. The constructors between the engine and those
files change too, to pass the systems on. The cost is a conflict where upstream edits the same lines, and a lint error
at the merge for new code of upstream's that uses the standard's types.

## The harness runs without a card when told to

`OPENMW_RTX_BACKEND=null` is how the game is told to draw nothing, and the harness ignores it: `bench` ran on the card.
Only `playedRunSetup` reads the variable, and the harness fills its `RunSetup` itself. The variables for validation do
work there, as the renderer reads those.

- **The harness reads the same variable**, where it fills the `RunSetup`. No option is added beside it, which would be a
  second spelling.
- **A verb says whether it can do without a picture**, in its `VerbPolicy`. `scene`, `bench` and `tour` can: they then
  time the host alone, and the report names the backend. Any other that draws refuses the run with a message, since an
  empty picture would pass for a result. `nav` never draws, whatever the variable says.
- **Drawing nothing is set in one place**: the backend and the shaders left to it, which `planNav` sets by hand today.

## Decisions

- **Passed down, no global.** A `get()` reachable from anywhere is easier to add and hides who uses it, as
  `MWBase::Environment::get()` does at 2,923 places in the game. Two tests could not have one each.
- **Plain classes, no interface.** There is one implementation. Unreal chains
  [wrappers](https://dev.epicgames.com/documentation/unreal-engine/API/Runtime/Core/FPlatformFileManager) round its file
  layer to log and measure; here the class is ours, so it does that itself.
- **The lint and not the library graph holds the boundary.** The graph would need `Platform`'s calls for files in a
  library of their own, and they and the rest of `Platform` use each other.
- **Batches that overlap do not take turns on the CPUs.** What the overlap costs is about 0.14 s of a first start, and
  a priority wins it back. Turns would also need every hand to give up its CPU before it waits for another, or a start
  can hang.
- **No shared job pool yet.** One pool for all computing would replace five owners' queues, each with an order and a
  memory bound of its own. It is worth proposing once the metrics show that the crews get in each other's way.
- **The land's file is lent by its store, not held by each record.** Thousands of records would share the ownership of
  a few files, where their content file's index already names one.
- **Reads are not put in one line.** It helps a hard disk, where switching between readers
  [costs seeks](https://www.cs.rochester.edu/~kshen/papers/eurosys2007.pdf), and would slow an SSD, which serves many at
  once. It belongs in `FileSystem` later, by the kind of disk, and measured.

## Order

One commit each; the tree works after every one. Threads, locks and files are three parts that need nothing of each
other, and the last step needs none of them.

**Threads**

1. **`ThreadSystem`**, made by `main` and the harness, and the fork's threads through it. Tests: the hands for each
   `Hands`, a crew stopped as one, the assert at the end.
2. **The later kernels at idle priority.** Checked by first starts with the kernel cache and the content store empty:
   the preparation no longer than before, and the worst frame of the first minute of play no worse. A frame that waits
   for a lock an idle thread holds would show there.
3. **Upstream's threads**, each named. The menu video stops by its stop token, which ends its data race.
4. **The thread rule on**: the query and the source rule.

**Locks**

5. **`components/common/locking`**, and the fork's 32 locks. Tests: a wake with nothing ready goes back to waiting, a
   deadline ends a wait.
6. **Upstream's 44 locks**, and the physics' wait with its condition.
7. **The lock rule on.**

**Files**

8. **`Disk::FileSystem`**, and the fork's files through it. Tests: the listing's kinds, links among them; the rest is
   `Platform`'s, tested there.
9. **The content's reads**: `components/files`, `vfs`, `bsa`, the readers, the configuration and the settings.
10. **The land's open files.** Checked by `nav --build` before and after: the same digest of all tiles, and `strace`
    showing each content file opened a few times and not thousands.
11. **The rest of upstream's files.** The Lua storage and the shader settings are then written whole.
12. **The file rule on.**

**The harness**

13. **The harness without a card.** Tests: each verb with the variable set either runs on the null backend or refuses,
    and a name that is no backend is refused.

Steps 3, 6, 11 and 13 each close their entry in `ISSUES.md`.

At the end: `./omw gate`, `repeat --pairs=10`, a start under ThreadSanitizer, and `bench` and a warm start against the
commit before the first, where no difference is expected. The decisions then go to `docs/architecture.md` ("Threads",
and a new "Files"), and this file goes.
