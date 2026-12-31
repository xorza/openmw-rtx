# Open issues

- **A creature sent across the Balmora Council Club may take minutes, by the random draw.** `nav --walkers` over the leg
  "Balmora, Council Club, across" arrives after 52 s with the default seed and 93 s with seed 3, and with seeds 1 and 2
  is still on its way after 180 s, on a path over the mesh and the pathgrid's links by the stairs in the middle. It took
  the same 52 s before the navigator was rebuilt. The cause is not known.
- **Cosmetic: the main menu's version text is cut at a larger font.** At `font size = 18` its second line
  reads "d on OpenMW 0.53.0 (c11b70f2e8)", its first letters gone; at 15 it is whole. `VersionText` in
  `openmw_mainmenu.layout` is 280 units wide whatever the font. Seen in 26.12.7 on Windows, at a scaling factor of 1.2.
