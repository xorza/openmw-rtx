# Open issues

- **A slot is left that is not live.** `./omw shot --views=seyda-neen-shore,seyda-neen-ship --upscaler=off` aborts in
  the debug build within a second of its first stop, at `SlotLedger::leave`
  (`components/rtx/common/slotledger.cpp`), "a slot left that was not live": at master `260110017a`, three runs of
  three. `--views=all`, which opens on the ship, runs through.
