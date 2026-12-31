# Proposal: Recast, Detour, rgbcx, MurmurHash3 and Base64 become the fork's own code

All of it is done but the last step of the log's buffer, which waits on the dependency set. What was decided stands in
`docs/build.md`, `docs/navigator.md`, `docs/content.md` and `.notes/UPSTREAM.md`.

## Plan

1. **The dependency set** without Boost.Iostreams, built from this branch: once it is published, `driver/pins.py` names
   it. Then this file goes.
