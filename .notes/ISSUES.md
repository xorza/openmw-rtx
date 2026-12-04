# Open issues

- An enchanted object's glow sheets (`SceneUtil::GlowUpdater`, 32 of them, sixteen a second) are known to the mirror
  only as each is shown: a sheet whose file has not stood yet draws no glow on its frame, and one the glow left before
  it stood is asked by nothing until its next turn. The updater's list is private to upstream's class.
- What the game preloads is asked ahead of a cell for the one texture a flipbook's model names at rest
  (`MaterialsAhead`): its other frames are first asked by the walk that places the object, and the change of cells
  waits for their files.
