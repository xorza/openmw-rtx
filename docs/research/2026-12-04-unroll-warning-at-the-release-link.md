# The unroll warning at the release link — 2026-12-04

Why a release link prints `ld.lld: warning: <gcc>/include/c++/bits/stl_algobase.h:2095:7: loop not unrolled: the
optimizer was unable to perform the requested transformation`, and what at the link can act on it. At
`e458b78739`, the pinned Clang and lld 23.1.5 against GCC 15.3's libstdc++, the harness's link taken from Ninja and
run again into a scratch folder.

## Where it comes from

- The line is libstdc++ 15's `std::__find_if`, a `while` under `#pragma GCC unroll 4`. Clang writes the pragma as
  `llvm.loop.unroll.count`, a transformation the author forced, and `WarnMissedTransformationsPass` warns of every
  loop that still carries it after the unroller ran. The pass has no option, and skips only an `optnone` function.
- One loop of the program's some 1,700 ThinLTO modules is left: a cold link prints the warning once, and the remarks
  (`--opt-remarks-passes transform-warning`) name `MWMechanics::Actors::update`, into which the torch search of
  `updateEquippedLight` is inlined, a `std::find_if` over an inventory (`actors.cpp`).
- In the module the link optimized, the loop's latch ends in an `invoke` of
  `ContainerStoreIteratorBase<Ptr>::operator++`, its unwind edge to the caller's cleanup. `llvm::UnrollLoop` leaves a
  loop alone unless its latch ends in an unconditional branch or in a conditional one that exits
  (`LoopUnroll.cpp`: "(2a) latch is unconditional; or (2b) latch is conditional and is an exiting block"), and
  says so under `LLVM_DEBUG` alone.
- The same source compiled alone at `-O3` without LTO unrolls the loop by 4 and warns of nothing. With
  `-pragma-unroll-threshold` raised to 10⁸ the link warns as before: the loop's size is not what stops it.
- `std::ranges::find_if`, which has no pragma, does not compile there: `ContainerStoreIterator` is no C++20
  iterator, so an inventory is no range. Its `operator++` dereferences the iterator, which throws on an invalid
  one, so it cannot be `noexcept`.

## What the link can do about it

- A compile switches the diagnostic off by its group (`-Wno-pass-failed`, `cmake/Checks.cmake`), as LLVM's own
  tree does since [#160472](https://github.com/llvm/llvm-project/pull/160472), "we have no control over this
  pragma"; [#157666](https://github.com/llvm/llvm-project/issues/157666) is open. Under ThinLTO the unroller
  and the warning run in the link's backend, and the group is Clang's.
- lld passes on what the backend reports by its severity alone (`lld::diagnosticHandler`): `--no-warnings` drops
  every warning of the link and `--fatal-warnings` fails on every one; no option names a kind.
- The ThinLTO cache keeps a module's object and not what the backend said of it. Over one module with a cache of
  its own the first link warns and the second is silent; under `--fatal-warnings` the first fails and the second
  passes.
- Without the cache the harness links in 24 s of the wall and 9 minutes of processor time, on the desk.
- With the torch search written as a loop of its own, the harness linked again without the cache prints nothing.
