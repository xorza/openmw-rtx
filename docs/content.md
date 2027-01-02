# The content

What is read from the game's files, what is made of it, and where that is kept (`components/resource`,
`components/rtx/preprocess`, `components/contentstore`). Kept in the fork rather than offered upstream *(user)*.

*(user)* marks a decision the user made.

## What is computed from the content

- **`Rtx::ContentPreprocessor` is the one way anything is computed from the content**: every pass states everything it
  reads, which is the key its output is filed under in the content store.
- **A chain's holders are the reference count its rule reads** (`ChainKeys`).

## Textures and models from files

- **A model holds a texture's header, not its texels** (`Resource::ImageHeader`): texels are read when wanted and let go
  once the device has its copy (`.notes/research/2026-11-16-texture-uploads-and-host-memory.md`). Refused: freeing a
  shared image's texels in place, which every reader would race.
- **A file is keyed once, where its texels are first read** (`Rtx::ImageDerivation`, `Rtx::FileKeys`): the header
  carries the file's key and every fact a material asks. Refused: a key hashed, or facts read, at each ask.
- **A model's geometry carries its fold from where the model is loaded** (`Rtx::ModelDerivation`), as Unreal's derived
  data rides its asset. Refused: the store's memory holding every shape for the frame.
- **A file whose stamp stands is a header with no read of it** (`Rtx::SourceIndex`), as Git's index answers a file whose
  stat stands; a record is filed only of a file settled two seconds ([racy-git](https://git-scm.com/docs/racy-git)).
- **A stamp is a file's size and both its times** *(user)*. Refused: the size and the modification time alone, which a
  copy restores.
- **The source index and the manifest are one mechanism, and written as the session goes**
  (`ContentStore::StampedRecords`, `.notes/research/2026-12-06-the-source-index-held-and-laid.md`). Refused: a write at
  the owner's end alone, which a crash never reached; a journal, a second format; laying on the store's thread, a
  callable that outlives the index it reads.
- **A size the content states is checked where it enters and failed as content is** (`FeedFailed`), and texels read
  through a header are held to it there.
- **A chain the system's memory has no room to make defers its request, and a failure is the file's** (`FeedDeferred`).
  A change of cells does not wait for it and a picture kept does *(user)*, since a tile painted with a stand-in is kept
  in the save. Refused: failing the row for good; retrying by a wall clock, which a repeated run does not share.
- **A chain holds sixteen levels at the most** (`sChainLevelsMost`), and a longer side is refused where it is described.

## Texture chains

- **Every normal and data map's chain is rebuilt, and a colour file keeps its own** *(user)*: data maps' shipped chains
  are often wrong below level 0 (`.notes/research/2026-11-08-normal-map-chains.md`).
- **The filter is a box of the level above, a normal averaged as a vector**, in linear light for a colour, as Unreal's
  `SimpleAverage`; the spread measured from the finest level (Toksvig).
- **A normal map is whole in BC7, in one encoding** *(user)*: the normal in three channels, its height in alpha
  (`.notes/research/2026-11-09-content-preparation-cost.md`). Refused: BC3, a normal at 5:6:5.
- **A loose chain is whole in BC7** *(user)*.
- **Every chain the store keeps is whole** *(user)*, so a slot reads every level from the store and none from the file
  (`.notes/research/2026-11-17-store-chain-forms.md`).
- **A BC7 file is read as it is, both BPTC spellings one format in the encoding its slot reads**
  (`.notes/research/2026-11-30-bc7-decode-cost.md`). Refused: the file's `_SRGB` flag deciding. BC6H stays refused.
- **A BC7 file's chain keeps its finest as the file holds it**. Refused: the finest encoded again, a second generation
  of loss.
- **A block format has one reader, each interpolated entry rounded to the nearest byte, and BC2's and BC3's colour is
  four colours whatever the endpoints' order**, as [the
  format](https://registry.khronos.org/OpenGL/extensions/EXT/EXT_texture_compression_s3tc.txt) states and a device
  samples. BC4 and each half of BC5 are BC3's alpha block and read as it. Refused: rgbcx's readers, which floor every
  entry and take BC1's three-colour branch in BC3.
- **A coarser level is encoded on the host in the file's format**, by the searches of Geldreich's rgbcx and bc7enc
  (`.notes/research/2026-11-13-preparation-cpu-by-codec.md`), written again as the fork's own code. Their blocks come
  out as they were, but for one colour in BC7's mode 7, whose error bc7enc weighed without the lowest two bits a reader
  gives an end. Refused: a search of our own; encoding on the device.
- **The block encoders' tables are `constexpr`.** Refused: a table the build makes (`openmw_rtx_table`), whose maker
  would need BC7's weights from the library that waits on the table.
- **A ground composite is made only of layers the device stands whole.** Refused: rebaking a chunk once a late layer
  lands.

## The content store

What the preprocessor makes of the content is kept across sessions in `ContentStore::Store`, filled on the loading
screen.

- **The store is the game's input**: every form the renderer reads of a file is made on the loading screen and read in
  play; the game computes only a miss, through the same pass. The scene graph stays the renderer's one input.
- **The store is filled on the loading screen, in the game's own process** *(user)* (`Rtx::ContentPreparation`).
  Refused: a child tool behind a pipe; a launcher tab, a second route.
- **The preparation's memory is dispatched** *(user)*: the largest queued chain that fits the budget goes first and
  smaller ones backfill (EASY, Lifka 1995).
- **A job's keys say what it owes**: a chain not admitted leaves a key the store does not hold, and its job is walked at
  the next start (`PreparationManifest::standingDigest`).
- **The preparation is incremental by each file's stamp; the lookup is by content** (`ContentStore::Key`: the pass's
  name and version and every byte it reads), as ccache's direct mode: a lying stamp costs a miss, never a wrong answer.
  Refused: a key of path, size and time, which a file inside a BSA makes quietly wrong.
- **A pass's version is held by a test** (`RtxPassVersionsTest`). Refused: the build's revision in every key, which
  empties the store at every build.
- **A texture pass states a version an encoding** (`ChainPass::sVersions`), so a change to what is made of a normal map
  leaves every colour's chain found.
- **One file an entry, and every entry untrusted**, as ccache and Bazel's disk cache: a trailer with a digest, a
  mismatch a miss, a write a rename, and a short file, which an unsynced rename leaves after a power loss
  ([LWN](https://lwn.net/Articles/322823/)), written over. Refused: SQLite *(user)*; a pack file a pass; a sync before
  each rename.
- **An entry's file stands in its kind's version's folder, and what no build kept makes is a folder retired by a
  rename** *(user)* (`Store::start`), as Chromium's disk cache moves a stale cache aside. Refused: a sweep that read
  every entry's trailer, minutes on a player's store (GitHub #95, `.notes/research/2026-12-04-content-store-sweep.md`).
- **A change of layout or of a kind's version takes over what it left as it was** (`Store::adopt`,
  `.notes/research/2026-12-05-the-last-releases-store-taken-over.md`), and a build that changes a payload brings its
  converter. Refused: an upgrade that opens every entry; a copy, which doubles the store; a move, which has an A/B make
  the entry twice.
- **The layout's version and an entry's format are two numbers** (`Store::sLayout`, `Store::sEntryFormat`), every format
  back to the oldest known read.
- **The store keeps the entries of the last two builds' versions** *(user)*, so an A/B of two trees sweeps nothing. **No
  size cap** *(user)*: an evicted entry is one play computes.
- **The frame asks the store nothing, and the store holds nothing in memory**: what a frame needs rides what it reads.
- **The device's derivations stay at arrival** (the normal spread, the sprite light bake, the ground composite), and no
  acceleration structure is stored, as a driver update invalidates it.

## Content the renderer cannot use

Never an assert and never the end of a frame: readers answer with a `Result`, every refusal is reported once to
`Rtx::Refusals`, a refused texture draws as a stand-in, and anything else refused is left out.

- **State is read by what it does, not by its presence**: only a stencil test that can reject is unread.
- **An image file is read where upstream's reader reads it, and nowhere else** *(user)*. Refused: a reader of the fork's
  own, for content upstream cannot show.
- **Faces a wireframe draws are lines, left out as an `NiLines` is** *(user)*.
