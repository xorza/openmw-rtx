# Open issues

- Configuring a build warns that the 2026 copyright year predates the 2027 revision.
- `Delaunay::cut` leaves one detail triangle without a corner in the Fullrest Repack and none in vanilla. Where three
  detail vertices lie within a few ten-thousandths of a column of one line, two triangles can still overlap by a sliver:
  one polygon in the 4,874 meshes of a vanilla sample, over 0.2% of its area.
- A door's two ends join the mesh within the walker's own radius, so a slim walker can miss one that a wider walker
  reaches. In the Fullrest Repack's Othmura, High Wall Cornerclub, the smallest walker's ground ends 27.5 units from a
  door's far end and its reach is 27.2, while the person's ends at 47.1 of 47.6. It is the one edge of the content's
  pathgrids where `nav` finds a way for a larger walker and none for a smaller.
