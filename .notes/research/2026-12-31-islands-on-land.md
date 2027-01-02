# Islands and the larger search on land

What the islands and a larger search do over vanilla's land, taken with a probe in the `nav` verb that was not kept. A
third of the blocks of three by three cells, their whole mesh built, asked 49,920 questions a run: between the middles
of two polygons drawn at random, half of them within one cell of each other, for a person and for the largest creature
that walks, with the pathgrid's links and without. What is in reach was found by a walk over the polygons, link by link.
One thread of a high-end laptop, release build.

## What is found

| search, in nodes | in reach | lost |
|---|---|---|
| 8,192 | 16,406 | 21 |
| 8,192, and 4,096 polygons a path | 17,190 | 11 |
| 65,535 | 16,375 | none |
| 65,535, drawn again | 17,292 | none |

- **The nodes alone lose a goal**, and never the 1,024 polygons a path may have.
- All 21 lay further off than a cell, 11,290 to 23,483 units. A search looked at 9,699 polygons at most, and at 9,049
  for a goal within a cell: 8,192 would lose one the game asks for as well.
- **The islands were right each time**: no goal in reach was called out of it, and none out of reach was called in it.

## What it costs

| µs, 65,535 nodes | mean | median | p99 | worst |
|---|---|---|---|---|
| person | 21 | 1.1 | 293 | 959 |
| person, links | 24 | 1.1 | 373 | 952 |
| largest | 24 | 4.6 | 279 | 825 |
| largest, links | 27 | 4.5 | 398 | 1,234 |

- With 8,192 the means were 21, 24, 22 and 27, and the worst 1,370. Two thirds of the goals were out of reach, and are
  answered without a search.
- Within a cell the worst was 840 µs.
- A tile's update of the islands took 2.4 µs, and 113 at worst. Numbering them for the first question after a change
  took 205 at worst.

## Floor a tile leaves apart

Of 20,180 tiles 5 held floor that their voxels join and their polygons do not. 3 pieces stayed apart in the whole mesh,
of two squares each. The one that was traced is water at the end of a shore that runs diagonally, one square wide:
Recast draws no polygon for a region one square across, so what lies past it has no neighbour. It is left so.
