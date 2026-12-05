# Open issues

- **Far from the world's origin the player's eye moves on a float's grid.** What the physics interpolates in doubles
  between two steps is narrowed to a float on its way to the reference (`interpolateMovements`,
  `World::moveObject`), and the scene node the camera follows is set from that float, which steps by 0.0625 units
  past 524,288: a frame's step stands off the steady one by up to 0.062 units, 1.3 px at 45, by the code's
  arithmetic, and the body's eye moved 0.0833 units a frame at x −966,934 by the harness steps one, one and two. A
  walking actor's node and a projectile's stand on the same grid. Upstream's, under its OpenGL renderer as well, open
  there since 2017 (OpenMW #4175). A walk is not measured;
  `docs/research/2026-12-05-a-far-land-on-a-float-grid.md`.
- **Far from the world's origin an actor moves at a speed rounded to a float's grid.** The movement solver computes
  an actor's place in floats (`ActorFrameData::mPosition`, `MovementSolver::move`), so a step's advance rounds to
  0.0625 units past 524,288: 40 units a second are walked at 41.25, and under 1.875 nothing moves. Upstream's. By
  the code's arithmetic, not measured.
