# Content read once, and starts and saves made faster

| | today | trial |
|---|---|---|
| a large mod list, launch to the first video | 3.45 s | 1.99 s |
| the same, launch to New Game's intro | 3.62 s | 2.17 s |
| the same, a save loaded in play | 0.57 s | 0.36 s |
| vanilla, launch to the first video | 0.79 s | 0.60 s |

The trial was a throwaway build with the shape below only in part. Its numbers, and every count named here, are in
`docs/research/2026-12-31-what-a-start-and-a-load-cost.md`.

## What is wrong

**1. The content's references have no home.** A reference is an object placed in a cell. The start reads them and throws
them away, so everyone who needs one opens the files again: the counts at the start, play for each cell, each cell of a
save, the navigation mesh, distant objects, the harness.

Each of them also decides for itself what stands when several files write one reference, and they disagree:

- An object a mod moved into a cell that no file records is drawn far off, and is not there in play.
- Where a mod turns an object into another kind, the old one may stay in the distance.
- Distant objects are read without the text encoding, so a name past ASCII would be missed.
- A move [into a room](https://en.uesp.net/wiki/Morrowind_Mod:Mod_File_Format/CELL) ends the reading of its cell, and
  the rest of the cell is lost.

**2. The start waits in a line.** The content is read after the renderer and the interface stand, and needs neither.

**3. The file reader asks the stream for every field**, four bytes at a time.

**4. A save rebuilds cells it has nothing to say about.** Half the cells of a save, 1,127 of 2,145 on the large list and
133 of 312 on vanilla, hold a water level and a clock and no object. Each is still built in full. In the others, each
saved object is searched for from the start of a list.

**5. Three smaller costs.** The script search scans every script that holds a dot. The local map sorts all its tiles
again at each one added. The navigation mesh's key counts files that hold no records, so a mod of scripts alone costs a
large list about 20 s.

**6. None of it can be tested alone.** Reading the content is a method of the world, applying a save calls the running
game, and nothing in the project times a start.

## Target

```
content files ──> ESMReader ──> ESMStore: records
  (once)          (a window)       └────> CellReferences: every reference, resolved
                                              │ read by
        ┌──────────────┬──────────────┬───────┴──────┬─────────────┐
     counts, keys   cells in play   saves     navigation mesh   distant objects, harness
```

### References have one home and one rule

```cpp
/// A reference as the content leaves it: 56 bytes.
struct PlacedReference {
    RefId mName;
    RefNum mNumber;
    Position mPlace;
    float mScale;
    std::uint32_t mExtras; // a row of `ReferenceExtras`, the first of which is empty
};

/// What few references carry (owner, lock, key, door, charge, deleted), one row for all that carry the same.
struct ReferenceExtras { /* the rest of CellRef's fields, and mDeleted */ };

/// Every reference of the content. Never changed once built, so any thread reads it without a lock.
class CellReferences {
public:
    std::span<const PlacedReference> of(const RefId& cell) const;
    const ReferenceExtras& extrasOf(const PlacedReference& placed) const;
    CellRef toCellRef(const PlacedReference& placed) const;

    std::int32_t count(const RefId& name) const;
    std::span<const RefId> cellsHolding(const RefId& name) const; // land first, as the lookup by name wants
    std::span<const RefId> keys() const;
};

class CellReferencesBuilder {
public:
    /// Reads the references of the cell record `file` stands in, and answers the cells it moves some into.
    std::span<const RefId> read(ESMReader& file, const RefId& cell);
    CellReferences finish() &&;
};
```

`ESMStore` owns the table. `Store<ESM::Cell>` feeds the builder as it reads each cell, and makes the cells that a move
names and no file records.

The rule is play's, as that is what a player walks into:

- The last file to write a reference in a cell decides it, its name included.
- A moved reference stands where the last move put it, whatever is written of it later in the cell it left.
- A deleted one keeps its row, marked, as a save may name it.

A cell is then one loop, with no file and no rule in it:

```cpp
for (const ESM::PlacedReference& placed : references.of(cell.mId)) {
    loadRef(references.toCellRef(placed), references.extrasOf(placed).mDeleted);
}
```

**What goes:** six of the eight loops that merge files, `mMovedRefs`, `mLeasedRefs`, `readRefs`, the navigation mesh's
lock on the readers, and the readers each distant chunk opens. The two left are the grass's, below.

**What it costs:** 131 MB on the large list, 22 MB on vanilla. The bytes of the same cells take more, 186 MB and 27 MB.

### The content is read on its own, beside the renderer

```cpp
/// What the content files come to, with no world and no game behind it.
struct LoadedContent {
    ESMStore mStore;
    ESM::ReadersCache mReaders;
    std::vector<ESM::GameFormat> mFormats;
};

/// Reads the files in their order. A file that is missing or broken throws, as today.
void readContent(const ContentList& list, const VFS::Manager& vfs, Loading::Listener& reports, std::stop_token stop,
    LoadedContent& into);

/// `readContent` on a thread of its own, from before there is a screen.
class ContentRead {
public:
    explicit ContentRead(ContentList list, const VFS::Manager& vfs, LoadedContent& into);
    ~ContentRead(); // stops after the file at hand, and joins
    void finish(Loading::Listener& screen); // shows the reading until it ends, and throws what it threw
};
```

`ContentList` is the paths, the content's names and the encoding. The thread makes an encoder of its own from it, as an
encoder holds a buffer.

The engine is then made in two steps, and the second alone needs a window:

```
prepareContentSide   archives, resources, world, sounds, scripts ── ContentRead starts
prepareScreenSide    renderer, input, windows
load                 ContentRead::finish ─ grass, Lua, globals, checks ─ renderer ─ navigation ─ world ─ save
```

What reads the store before it is whole moves after `finish`: the lookup of game settings by the translations and by the
windows. `AsyncListener` takes its screen at `update`, so reports wait for one. `Engine::load` logs each job's time.

### The reader keeps a window of the file

`Files::WindowedStream` holds 64 KiB of a stream. A field is a copy out of it, and a seek inside it is free. `ESMReader`
reads through it, so saves, grass and land gain as well.

### A save builds only what it changes

- **A cell with no saved object keeps its level, fog and clock, and is built when something asks for it.** Writing it
  again does not build it either. Lua's `hasBeenLoaded` stays true for it, as its document promises.
- **A saved object is found by its number**, in a map made once a cell.
- **A save is opened, and its records walked to the end, before the running game is taken down.** A file cut short or
  from a newer version then leaves the game as it was.
- **`CellStore::readReferences` answers what it moved and disabled**, and the world applies it, in place of calling the
  world from inside. The global map's picture is unpacked on the work queue that already packs it.

### The three smaller ones

- The script search hands its scanner only lines with a `set` and a dot before a name.
- The local map keeps its tiles and its fog in a widget each, so adding one sorts nothing.
- `makeNavMeshContentKey` leaves out `.omwscripts` files.

## Layout

```
components/cellreferences/   placedreference.hpp, cellreferences.*, cellreferencesbuilder.*
components/files/            windowedstream.*
apps/openmw/mwworld/         contentread.*  (LoadedContent, readContent, ContentRead)
apps/openmw_tests/support/   contentbuilder.*
apps/benchmarks/content/     the reading, over the files OPENMW_CONTENT_BENCH_FILES names
```

## Tests

`ContentBuilder` writes small content files for a test. It is `testnavmeshpreparation.cpp`'s `addContent`, moved out for
all to use:

```cpp
ContentBuilder content(testDir);
content.file("base.esm").cell(0, 0).place(1, "chair", at);
content.file("mod.esp", { "base.esm" }).cell(0, 0).move(1, { 5, 5 });
const LoadedContent loaded = content.read();
EXPECT_EQ(numbersIn(loaded, 0, 0), std::vector<int>{});
EXPECT_EQ(numbersIn(loaded, 5, 5), std::vector{ 1 }); // a cell no file records
```

| what | cases |
|---|---|
| the rule | edited, renamed, deleted, moved, moved twice, moved and then written plainly, moved into a room, moved into an unrecorded cell; a master its plugin does not list |
| one answer for all | for each case: play, counts, navigation mesh and distant objects name the same objects |
| the table | every `CellRef` field comes back as read; equal extras share a row; an old and a new file version lock alike |
| the reader | reads, skips and seeks ending on, before and past the window's edge, held against a plain stream |
| the reading | reports before a screen exist in order after; a stop; a missing and a broken file; a deleted topic and then a line of it |
| a save | a cell with nothing saved opens nothing, and writes back the same; changed, deleted, added, moved objects; a save cut short leaves the game |

On the real content, a dump of the table's counts, cells and keys has to equal today's on both lists, and a save loaded
and saved again has to hold the same records as today's build writes.

## Decisions

- **All of it, in upstream's files too** *(user)*: the start, the table and the saves. Refused: the start alone, which
  leaves the files read again in play and the readers at odds.
- **The references stay in memory, the land does not.** The references are asked for over and over, and are smaller
  decoded than in the files. The land is 138 MB on the large list, a session walks a small part of it, and each cell is
  one short read, so holding it all would mean more reading, not less.
- **Rare fields stand apart, and equal ones once**, as
  [data-oriented design](https://tweedegolf.nl/en/blog/88/data-oriented-design/) does. 435,280 references with such
  fields share 47,099 sets of them. As whole `CellRef`s, the large list would take about 540 MB.
- **The grass keeps its own reading.** It thins the plants in the order the files give them, before a later file
  overrides, so it cannot use a resolved list. Its readers get the encoding.
- **Play's rule, not a new one.** No reference in the two lists meets a case where the readers' move rules differ, so
  nothing in them should shift, except distant objects that a mod turned into another kind.
- **A window, not a memory map.** A file that shrinks under a map kills the process, and each system maps in its own
  way. The reads left cost 0.04 s.
- **One thread reads.** Several would need a store a file and a merge that knows each record's rule, for a wait that the
  renderer mostly hides.
- **Cells with saved objects are still built at the load.** Followers, scripts and Lua look objects up by number, and
  one missed would lose a player's items without a word. About 0.2 s stays for it on the large list.
- **The navigation mesh's own walk stays as it is.** It was tried with the table and no lock, and took the same 18.9 s:
  the time is in the geometry.
- **The first spelling of a name still wins**, and with two threads that can be the code's or the content's. It shows
  only where a region has no name.

## Plan

Each batch leaves the tests green and is timed against the one before.

1. **`ContentBuilder` and the bench**, with tests of the rule as play has it today. No change in behavior.
2. **The window.**
3. **The table**, built beside today's lists and held against them on both contents. Then the counts and keys read it,
   and the second reading goes. The fault where a deleted topic's next line is written to freed memory goes too.
4. **Everyone reads the table**: play, saves, navigation mesh, distant objects, harness. The loops and lists go.
   `omw shot --views=all` names the pictures moved, `omw release nav --against` the ways, and `omw repeat --pairs=10`
   holds.
5. **The smaller three.** Each player's next start prepares navigation once more, about 20 s on the large list, with no
   tile rebuilt, as every key holds `builtin.omwscripts` today. The map is held to pictures from before.
6. **Saves.**
7. **The content beside the renderer**, last, as it changes the start's order. The thread sanitizer runs a start, and a
   missing file, a broken file, a refused card and a quit each end as they do today.

When it lands, `docs/architecture.md` takes the table and the start's order, and `.notes/UPSTREAM.md` the files below.

## Upstream's files

Approved with the scope above.

| file | change | its commits there in a year |
|---|---|---|
| `esm3/esmreader`, `loadcell` | the window; the moved lists gone | 3 |
| `loadinglistener/asynclistener` | its screen named at `update` | 7 |
| `mwworld/store`, `esmstore`, `esmloader` | cells feed the builder; the counts come from the table | 37 |
| `mwworld/cellstore`, `worldmodel` | cells from the table; saves | 14 |
| `mwworld/worldimp` | the reading leaves it | 50 |
| `engine` | made in two steps | 28 |
| `mwrender/objectpaging`, `globalmap` | the table; the picture unpacked on the queue | 53 |
| `mwgui/mapwindow` | two layers | 11 |
| `mwstate/statemanagerimp`, `mwlua/cellbindings` | a save checked first; `hasBeenLoaded` | 18 |

`worldimp`, `objectpaging` and `engine` are the likeliest to conflict.
