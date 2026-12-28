# Open issues

- **A loaded model outlives the game**: with the leak check on, `test_script_placed` under the asan flavour ends with
  1.1 MB in 253 allocations, nearly all of it allocated under `Resource::SceneManager`'s load of a file
  (`components/resource/scenemanager.cpp:702`). Every block is reported as indirect and none as direct, as a cycle of
  references is. What holds the cycle is not known.
- **The NIF reader reserves room for whatever count a file states** (upstream's): the records and roots of
  `Nif::Reader::parse`, `NIFStream::readVectorOfRecords`, `KeyMapT::read` and `NiTexturingProperty::read`. A damaged
  file asks for more than 2 GB in one allocation.
- **The settings window shows the interface scale as "1.1%"** where the scale is 1.1, which is 110%:
  `InterfaceScaleValue` in `files/data/l10n/OMWEngine/*.yaml` formats the factor itself with `::percent`.
