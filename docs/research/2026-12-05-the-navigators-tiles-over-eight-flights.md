# The navigator's tiles over eight flights — 2026-12-05

Why a flight over stored tiles still hands tiles to the store, which
`2026-12-05-tours-of-the-desk-and-the-handheld.md` counted and did not explain. Vanilla's first four land legs,
`./omw release tour --every=1 --legs=1-4`, flown eight times in a row on the desk at `538f549e0b` over the store nine
whole tours had left, with every key the navigator made written out beside the tile's position and a digest of each
part of its mesh: the objects' triangles, the heightfields, the water. The trace was not committed.

| flight | positions asked | tiles handed to the store | at a position no flight had asked | asked before and not stored | another state of a position asked before |
|---|---|---|---|---|---|
| 1 | 22871 | 1418 | | | |
| 2 | 24273 | 1281 | 1000 | 164 | 117 |
| 3 | 25363 | 1165 | 842 | 165 | 158 |
| 4 | 26208 | 1016 | 694 | 165 | 157 |
| 5 | 26998 | 816 | 551 | 118 | 147 |
| 6 | 27647 | 685 | 493 | 105 | 87 |
| 7 | 28143 | 624 | 425 | 98 | 101 |
| 8 | 28687 | 526 | 377 | 102 | 47 |

- **A tile handed over is asked again**: 1,384 of the first flight's 1,418 by the second. The store is not filling
  with keys nothing reads.
- **A flight outruns the generator, and each one reaches further**: three in four of the tiles a flight hands over
  stand where no flight before it asked, and the positions a flight asks rise from 22,871 to 28,687 as more of them
  are read where they were made. The tiles handed over fall by an eighth a flight.
- **A position has one key**: 27,658 of the 29,153 positions the eight flights asked had one over all of them and
  1,462 had two, whose heightfields, water or objects are those of the cells that stood when the tile was made.
- **A hundred to 165 tiles a flight are asked, missed and not made**, their position out of reach before their turn.
- **28 positions take a key at nearly every flight**, 275 keys between them: the same triangles at other places.
  The eight with the most stand at Vivec's gondolas and at Hla Oad's floating crates (`ex_gondola_01`,
  `crate_de_floater`), whose script, `Float`, turns them two degrees a second up and down, every frame. Their models
  hold no animation. The vertices that differ between two of a tile's keys are the boat's alone, 41 of a tile's 91
  at Vivec, by 0.1 to 0.5 units at the median, and the tile is keyed by where the boat stood when its turn came.
  34 tiles a flight of these four legs.
- **The navigator is told of each such turn**, so the tiles under a boat are made again while its cell stands, at
  the most every quarter second a tile, and none of those is stored: a tile that changed after it was first made
  never is. The one stored is the first, made after the script had already turned the boat.
- **Kept out of the store, they are not written**: with a tile over an object told to the navigator again neither
  read nor written (`architecture.md`, "A tile that holds what moved is never kept"), four more flights of the same
  legs made 64 to 66 keys a flight over such a mesh, at 33 positions that hold all 28, and wrote none of them.
  Five of the 28 were also reached before the script's first turn in some flight, each under one key over the four
  flights, the boat where the content put it: two were written, in the third flight, and none in the fourth, which
  reached all five.
- **Added where a script had left it, an object was not marked**: a film of five stands with a cut between each,
  Hla Oad, Vivec, Hla Oad, Vivec, Hla Oad (`film --keys`, at `e8e2b79fd0`), asked 18 tiles under a floating crate
  or a gondola, and at each return every one of them took a new key over a mesh not marked, the object added as the
  script had last turned it: 6 at each of Hla Oad's two returns and 12 at Vivec's one, 23 of the 24 written. With
  the game saying at the add whether a reference stands where the content placed it (`architecture.md`, "The game
  says at the add whether an object stands where the content placed it"), the same film made one such key a tile,
  the 18 the first stands had made before, the object where the content put it, and wrote no tile.
- **A save loaded adds them the same way**: a save that holds the state of five of Vivec's gondolas, flown to
  Vivec and to Hla Oad (`film --keys --load-savegame`), took an unmarked key at 10 of Vivec's 12 tiles that no
  content's pose has and wrote all 10. With the placement said at the add those 10 take no unmarked key, the two
  tiles under gondolas the save holds nothing of and Hla Oad's six keep the content's, and the film wrote no tile.
- **What is kept elsewhere is what stands**: Unreal's `Dynamic Modifiers Only` saves the mesh built offline with
  the level and lets only modifiers change it at run time
  ([Epic](https://dev.epicgames.com/documentation/unreal-engine/overview-of-how-to-modify-the-navigation-mesh-in-unreal-engine));
  Unity bakes the mesh and has an obstacle that moves carve it at run time, by default once it has stood still
  ([Unity](https://docs.unity3d.com/Packages/com.unity.ai.navigation@2.0/manual/AboutObstacles.html)); Recast's
  `dtTileCache` keeps a tile's layers compressed and marks its obstacles over them when the tile is built.
- **A tile takes a block**: the desk's 374,027 tiles are 643 MiB in 1,534 MiB of 4 KiB blocks, 2.39 times their
  bytes, at a median of 1,616 bytes and 4.9% over one block.
