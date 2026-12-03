# Open issues

- `bench --counters` under RADV reports the `direct` zone at 7169 waves and 0.74 M instructions at
  `seyda-neen-ship`, a hundred instructions a wave and 3.7 MB read, in a frame whose `direct` zone takes 11 ms:
  the zone's counters are not the stage's (`docs/research/2026-12-03-frame-memory-traffic.md`).
