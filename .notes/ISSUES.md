# Open issues

- Configuring a build warns that the 2026 copyright year predates the 2027 revision.
- `Delaunay::cut` discards detail triangles with a missing corner. A cold build reports 1,950 of these in
  vanilla and 5,595 in the Fullrest Repack.
- A cold build reports regions with multiple outlines 10 times in vanilla and 199 times in the Fullrest Repack.
- Triangulation stops partway through a self-crossing polygon 7 times in vanilla and 121 times in the Fullrest Repack.
- Two tile preparations fail in the Fullrest Repack because the ground exceeds the supported height range.
