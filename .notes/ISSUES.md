# Open issues

- **An actor's drawn path outlives its walk.** With `tap` on, `ActorsPaths` keeps a copy an actor. `AiPackage::pathTo`
  returns ahead of `updateActorPath` when no path is found, and a package that is removed or stops walking calls no
  `removeActorPath`, so the old line stays until the actor walks again, dies or is unloaded.
- **Cosmetic: the main menu's version text is cut at a larger font.** At `font size = 18` its second line
  reads "d on OpenMW 0.53.0 (c11b70f2e8)", its first letters gone; at 15 it is whole. `VersionText` in
  `openmw_mainmenu.layout` is 280 units wide whatever the font. Seen in 26.12.7 on Windows, at a scaling factor of 1.2.
