# Open issues

- **The release flavour's tests run in no gate step and no CI leg.** `tools/omw/gate.py` says a test that differs
  under `-DNDEBUG` "is found by `omw release test`", which nothing runs: one of `RtxInstanceTest`'s failed there at
  master `0b2d797381`, its expectation written for the debug flavour alone.
