# Open issues

- Configuring a build warns that the 2026 copyright year predates the 2027 revision.
- `Delaunay::cut` discards detail triangles with a missing corner. A cold build reports 1,950 of these in
  vanilla and 5,595 in the Fullrest Repack.
- A cold build reports regions with multiple outlines 10 times in vanilla and 199 times in the Fullrest Repack.
- Triangulation stops partway through a self-crossing polygon 7 times in vanilla and 121 times in the Fullrest Repack.
- In the Fullrest Repack, tiles (3, 6) and (3, 7) in Akulakhan's Chamber exceed the supported height
  range of 65,533 voxels. Their spans are 122,666 and 122,980 voxels.
- The Fullrest Repack pathgrid check fails on 1,330 comparisons where a larger walker has a route and a
  smaller one has none between the same endpoints. In Abernanit this includes edges 30–32 and 32–33 for
  both the smallest walker and the person.
