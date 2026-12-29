# Open issues

- **The wizard writes where an installer's cabinet names** (upstream's): `Wizard::UnshieldWorker::extractFile`
  (`apps/wizard/unshield/unshieldworker.cpp`) joins the cabinet's directory and file names to the destination as they
  stand, so a name holding `..` makes folders and writes files outside it.
- **The set's clang-tidy builds on Windows one character inside the path limit**: from the folder CI checks the tree out
  to, the longest path its build writes (`ConfusableTable`'s version resource) is 259 characters, and the resource
  compiler refuses one past 260 (RC1109). From a clone three characters deeper the port fails.
- **A no-bounce frame digests an unwritten filter image.** With indirect light off, the single wavelet level never
  writes the narrow fill scratch. The digest still includes it whenever accumulation runs. Changing the arena layout
  changes `wavelet-fill-narrow` on exterior frames even when every rendered channel and the picture agree.
- **The workgroup memory check misses arrays with specialized lengths.** On the original 8×8 groups the
  interface test counts 8,064 bytes for the history clamp and zero for each wavelet module. Freezing the
  modules' boolean inputs exposes 10,816 and 7,488 bytes respectively. The shadow tile check counts 1,828
  bytes where one specialization takes 4,900.
