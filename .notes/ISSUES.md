# Open issues

- **A creature sent across the Balmora Council Club may take minutes, by the random draw.** `nav --walkers` over the leg
  "Balmora, Council Club, across" arrives after 52 s with the default seed and 93 s with seed 3, and with seeds 1 and 2
  is still on its way after 180 s, on a path over the mesh and the pathgrid's links by the stairs in the middle. It took
  the same 52 s before the navigator was rebuilt. The cause is not known.

## Decide

- **Does the setting `region merge area` go?** The navigator's regions are cut by layers now, which join without a
  limit, so nothing reads it. It is still declared in `components/settings/categories/navigator.hpp` and listed in
  `files/settings-default.cfg`, both upstream's files, so taking it out needs a yes.
  - *Take it out of both* (my pick): a setting that does nothing misleads whoever turns it. It costs two lines to keep
    out at each merge from upstream, and a player's `settings.cfg` that names it is still read.
  - *Leave it*: no difference from upstream, and a setting with no effect.
