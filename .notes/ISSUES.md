# Open issues

- **The physics' wait for its workers can end early.** `PhysicsTaskScheduler::WorkersSync::waitForWorkers`
  (`apps/openmw/mwphysics/mtphysics.cpp`) waits on a condition variable once and does not look at the counters again, so
  a spurious wake returns while the workers still move bodies.
- **The Lua storage and the shader settings are written over the old file in place** (`LuaStorage::save`,
  `Settings::ShaderManager::save`). A crash or a full disk part way leaves a cut file and the old one is gone. The Lua
  storage also does not notice that a write failed.
- **The harness ignores `OPENMW_RTX_BACKEND` without a word.** `bench` with `null` runs on the card; only the played
  game reads the variable (`askedBackend`).
