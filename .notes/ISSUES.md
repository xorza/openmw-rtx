# Open issues

- **The wizard writes where an installer's cabinet names** (upstream's): `Wizard::UnshieldWorker::extractFile`
  (`apps/wizard/unshield/unshieldworker.cpp`) joins the cabinet's directory and file names to the destination as they
  stand, so a name holding `..` makes folders and writes files outside it.
- **The set's clang-tidy builds on Windows one character inside the path limit**: from the folder CI checks the tree out
  to, the longest path its build writes (`ConfusableTable`'s version resource) is 259 characters, and the resource
  compiler refuses one past 260 (RC1109). From a clone three characters deeper the port fails.

## Decide

- **Should the GPU tests keep a driver cache of their own?** NVIDIA's driver has twice compiled a kernel wrongly once
  and handed it back out of its disk cache (`docs/research/2026-12-25-nvidia-one-wrong-compile.md`). The cache is a
  file for each process running at once, so a test then fails in some gates and passes in others and alone, and reads
  as a fault of the change under test.
  - *As it is*: nothing to keep, and each wrong compile costs an investigation.
  - *A driver cache in the build directory, beside `rtx-test-pipeline-cache`* (my pick): emptying the two is one step
    that touches no other program's cache. A wrong compile still stays until somebody empties them.
  - *A failed GPU shard run again from empty caches, both results reported*: names the driver's fault by itself. It
    adds a cold compile to every red run, and must never turn a red gate green.
