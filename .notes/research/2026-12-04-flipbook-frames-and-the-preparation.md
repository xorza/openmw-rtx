# Flipbook frames and the preparation — 2026-12-04

What the loading screen's preparation left for play of a flipbook's frames and of the enchanted glow's sheets while
`ContentPreparation::walk` read only what a model's template states at rest, on the desk's four contents, for
`architecture.md`, "A flipbook's every frame stands with its material". Followed
`2026-12-04-glow-sheets-and-flipbooks-at-rest.md`, after which a material holds every frame.

- **What the preparation gives a texture.** A file's key and facts are derived where the file is first read
  (`ImageDerivation`), and the NIF loader reads every frame of a `NiFlipController` with its model, so a frame's are
  made on the loading screen with the model's own. The walk adds two things for a map it meets: the file among the
  model's files in the manifest, and the chain where one is made of it (`isChainMade`). A block-compressed colour that
  carries its chain has none made.
- **Frames by content**, from each mesh's `NiFlipController` and `NiTexturingProperty` blocks and each frame's header:

  | content | meshes | with a flipbook | frame files | a chain made of |
  |---|---|---|---|---|
  | vanilla | 7,319 | 0 | 0 | 0 |
  | the PBR replacers, both profiles | 7,321 | 0 | 0 | 0 |
  | the Fullrest Repack | 48,526 | 157 | 189 | 32 |

  The Repack's 189 are DXT1 (78) and DXT5 (111), every one with its chain, 128 to 1024 square; 164 of its 167
  flipbooks turn the base texture, two the glow map and one the bump map. The 32 with a chain made are that one's,
  read as data: 128 square, 43,744 blocks in all, 27 of them stated at rest by no mesh. No record of the Repack's
  thirteen content files names its model, so nothing asks them.
- **The glow's sheets.** `SceneUtil::addEnchantedGlow` reads them with `ImageManager::getImage`, so each is an image
  holding its texels and not a header: outside the source index, and read from its file every session. Vanilla's are
  32 square, DXT1 with three levels, in all four contents: no chain is made of one.
- **Measured, vanilla, the release flavour on the desk**: a store of the run's own filled from a cave (25,059 entries
  missed, 24,666 written, the preparation's 6,913 models and layers in 1.12 s with 21 chains made), then the census
  office with an enchanted blade drawn for the first time on that store: 2,602 entries found, none missed, none
  written; the same room with no blade found 2,556. The same from a store filled at the office itself.
- **What a frame with a chain made would cost**, were content to ship one: its chain once a store, on a texture hand,
  at the 10 million texels a second the preparation plans a chain by (`2026-11-09-content-preparation-cost.md`) —
  35 ms for a 512-square loose frame, 1.1 s of a hand for a flipbook of 32 — while the completions asked behind it
  wait their turn.
- **What walking every model again costs**, which the preparation's version moving asks once of each store: bounded
  by a cold preparation, the release flavour on the desk on 15 threads — vanilla's 6,913 models and layers in 1.12 s
  with 21 chains made, the Repack's 46,203 in 26.4 s and 249 s of CPU with 669 of 680 chains made.

## The textures the game hangs on a model at run time

`SceneUtil::addEnchantedGlow` and `MWRender::overrideTexture` (an effect's particle texture, from its
`ESM::MagicEffect`) ask `ImageManager::getImage`, so each is an image holding its texels where a model's own texture is
a header.

- **By content**: the 32 sheets, 25,600 bytes, and 36 particle textures named by the 141 effects, 240 KiB, the largest
  21 KiB (128 square, DXT3 with its chain), in vanilla, the PBR replacers and the Repack alike. Every one is
  block-compressed with its chain, so no chain is made of one. 21 of the 36 are stated by a mesh as well, 25 under the
  Repack.
- **What the mirror does for one**: nothing for a glow's sheet. The census office with an enchanted blade drawn against
  the same room without, on a store that stood: no file keyed by its texels and no fact asked on any thread, and the 46
  entries more it found are shapes. A blended diffuse's facts are asked where its material is first read
  (`MaterialResolver::read`), which for an image holding its texels hashes them and asks the store on that thread, once
  a session a file (`ImageFactCache`). Not measured in play: the harness casts nothing, and the saved player readied no
  spell. By the rates of `2026-11-30-bc7-decode-cost.md`, a miss on the largest is 1,024 blocks walked four times at
  16.7 ns, 68 µs.
- **A cast reads its texture's file again on the game's thread** where a mesh states the same file: the texture hands
  let go of a header's texels once the device has them (`Resource::releaseTexels`), which drops the file's image from
  the cache `getImage` answers from, so the next `overrideTexture` of that file finds nothing there. Upstream's
  rasterizer keeps the image cached.
- **Outside the source index**, so each is read from its file every session where it is first hung, on the game's
  thread: 21 KiB at the most.
- **Since**: both ask `ImageManager::getModelImage`, and the preparation reads each from a list. Vanilla's preparation
  went from 6,913 jobs to 6,981: the 32 sheets and the 36 particle textures.
