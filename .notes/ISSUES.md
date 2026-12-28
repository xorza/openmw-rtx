# Open issues

- **The wizard writes where an installer's cabinet names** (upstream's): `Wizard::UnshieldWorker::extractFile`
  (`apps/wizard/unshield/unshieldworker.cpp`) joins the cabinet's directory and file names to the destination as they
  stand, so a name holding `..` makes folders and writes files outside it.
- **The set's clang-tidy builds on Windows one character inside the path limit**: from the folder CI checks the tree out
  to, the longest path its build writes (`ConfusableTable`'s version resource) is 259 characters, and the resource
  compiler refuses one past 260 (RC1109). From a clone three characters deeper the port fails.
