# Open issues

- Configuring a build warns that the 2026 copyright year predates the 2027 revision.
- A door's links are placed once, as its cell is inserted (`addObject` in `mwworld/scene.cpp`), and stay where the rays
  ended then. Outdoors a link that reaches over the cell's border meets the neighbour's land only where that stands
  already: in the Fullrest Repack the door 104929 of Thresvy (-123, -49) has an end at 452 after cell (-124, -49) and at
  -1, on the water under the land, before it. Four of its 175 outdoor doors reach over a border, and no other came out
  differently. Water that a script moves later leaves the links at its old level.
