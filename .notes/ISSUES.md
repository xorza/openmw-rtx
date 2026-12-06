# Open issues

- **Standing a reference on the ground puts its x and y back on its record's floats.** `World::adjustPosition` reads
  the reference's place from `ESM::Position`, traces down and moves the reference to those floats, so a body whose
  world position stood between two floats, as one that walked does a hundred cells out, is moved up to 0.031 units
  aside when its collision is turned on or a script places it. Upstream's.
- **A wading body's ripple is pressed at its record's floats** (`RippleEmitters::pressWakes`), up to 0.031 units from
  the body a hundred cells out, where the reference holds its world position whole.
