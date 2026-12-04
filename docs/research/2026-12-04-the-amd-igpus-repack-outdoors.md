# The AMD iGPU's Repack outdoors — 2026-12-04

Why the AMD iGPU's Repack bench read 19 to 20% longer outdoors in `2026-12-04-three-machines-again.md` than in
`2026-12-03-resolve-order-registers.md`, for `.notes/tour-findings.md`. The default suite at 1280x720 over 200
frames, a place's frame median in ms.

- **The two figures are of two profiles.** That machine holds two of the Repack: `%USERPROFILE%\.config\openmw-mfr`,
  which the A/B of 2026-12-03 named, and `%USERPROFILE%\Documents\My Games\OpenMW-mfr`, which the suite of
  2026-12-04 and every tour named. The second lists two content files the first leaves out, `MFR_Grass.esp` and
  `Sky_Main_Grass.esp`, as the desk's profile does.
- **The grass is the difference**, read from the records each run left on the machine: at the ship 38,677 instances
  with 6,053 cutouts under the first and 68,870 with 33,244 under the second, the walk 9.3 ms against 17.1 and the
  update 11.6 against 17.2. In the guild both stand 2,006 instances, where the two figures agreed.
- **On one build, back to back** (`6a7b17d211`): the ship 72.64 under the first profile and 91.39 to 91.51 under the
  second, the card's zones 67.3 against 82.0 to 82.2.
- **Not the task's priority.** The second profile under the scheduler's default, a background task's, read 83.0 at the
  ship on 2026-11-30 and 79.5 at an interactive program's on 2026-12-04.
- **`.notes/PERF.md`'s Repack figures for this machine are the first profile's**, the Repack without its grass: an
  A/B within them stands, and a figure of theirs beside a tour's or the suite's does not.
- **That evening's figures are not the machine's.** After a restart, with a remote desktop attached, the
  processors' clock read 15% of nominal while the harness ran and 137 to 142% idle; the host's rows stood 2.4 to
  3.3 times the morning's on the same profile (the walk 40 to 49 ms against 17, the update 48 to 57 against 17), the
  process 0.9 of a processor in the system against 0.2, and the card's time in the guild read 54 or 82 ms from one leg
  to the next on one scene. Two legs at each priority, alternated, settled nothing under it.
