# Open issues

- **A run of the harness under heaptrack ends with exit code 1 and a crash report** after `Quitting peacefully.`,
  its checks passed: the Repack tour's first leg in the release build, the one run looked at.
- **`SceneUtil::OsgAnimationController::getHeldBytes` states none of an emulated animation's name** past what a
  string holds in itself (`EmulatedAnimation::mName`), not measured.
