# Open issues

- **Far from the world's origin an object a script moves by an offset moves on a float's grid.**
  `World::moveObjectBy` adds the offset to the reference's place as its record holds it (`ESM::Position`), so a door
  or a platform under `Move` or `MoveWorld` gathers its way in floats, which step by 0.0625 units past 524,288. An
  actor's place is the physics', which takes the offset in doubles. Upstream's. By the code, not measured.
