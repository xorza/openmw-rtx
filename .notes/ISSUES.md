# Open issues

- **`bsatool extractall` writes where an archive names** (upstream's): `extractAll` (`apps/bsatool/bsatool.cpp`) joins
  each file's name to the output folder as it stands, so a name holding `..`, or one that begins at a root, makes
  folders and writes files outside it.
