# Open issues

- Configuring a build warns that the 2026 copyright year predates the 2027 revision.
- A link's end in the corner of two walls joins no ground, which lies 1.4 radii of the walker away. With the pathgrid's
  links allowed, a reach of that length gives a person a way over 40 more of vanilla's 77,999 pathgrid edges and 287
  more of the Fullrest Repack's 315,245, and takes none away.
- A door's links are placed once, as its cell is inserted (`addObject` in `mwworld/scene.cpp`), and stay where the rays
  ended then. Outdoors a link that reaches over the cell's border meets the neighbour's land only where that stands
  already: in the Fullrest Repack the door 104929 of Thresvy (-123, -49) has an end at 452 after cell (-124, -49) and at
  -1, on the water under the land, before it. Four of its 175 outdoor doors reach over a border, and no other came out
  differently. Water that a script moves later leaves the links at its old level.

## Decide

- **Shall one command take a navigator change's whole before and after?** Each round of the cold-build work set it up by
  hand: the old revision built beside the new one, both run over vanilla and the Fullrest Repack, and what moved listed.
  - `omw nav --ab[=<revision>]` (my pick): builds the revision, `HEAD` unless named, in a worktree of its own, runs the
    pathgrids' edges and the walkers over each content the line names, and `micro nav` over the content's tiles, and
    prints one table of what got worse, which meshes moved and each stage's time. It reuses `nav`, `micro` and their
    `--against`. Cost: driver code to keep, and a second release build on disk.
  - Keep the parts: each `--out` and `--against` by hand, with the old build made before the change.
