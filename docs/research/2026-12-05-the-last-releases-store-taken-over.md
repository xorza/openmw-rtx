# The last releases' stores taken over — 2026-12-05

What a build of layout 4 makes of a store a release of layout 3 filled, for `architecture.md`, "A change of layout or
of a kind's version takes over what it left as it was".

Two harnesses of layout 3 each filled a store of its own on vanilla at the ship of Seyda Neen, the whole content
prepared: `rtx-v26.12.0`, whose marker holds tables of versions, and `rtx-v26.11.10`, whose marker is eight bytes that
state none, as is the marker of a store whose first start under 26.12.0 never ended its sweep (GitHub #95). Each wrote
24,666 or 24,667 entries in three kinds, a manifest and the kept sources' index. Two builds then ran `scene` at the
same place, each over a copy of the store, in the debug flavour on the desk.

| store of | build | found | missed | written | refused | outdated files |
|---|---|---|---|---|---|---|
| 26.12.0 | `f133828537`, which retires the layout before | 8,923 | 25,037 | 24,714 | 0 | 24,669 |
| 26.12.0 | the take-over, under the versions the marker states | 29,676 | 47 | 48 | 0 | 0 |
| 26.11.10 | `f133828537` | 8,907 | 25,053 | 24,714 | 0 | 24,669 |
| 26.11.10 | the take-over, under the build's own versions | 33,913 | 47 | 48 | 0 | 1 |

- **Nothing the older build filed was made again.** The 47 misses are what the newer build prepares and the older did
  not, 6,981 models, ground layers and textures against 6,913 models and ground layers, and the writes are those
  entries and the files beside them. The one outdated file is the older layout's marker.
- **The take-over that read the older marker for its versions took nothing of a 26.11.10 store**: the marker does not
  read as tables, and every entry went with the layout, as under `f133828537`. The folders are moved under the build's
  own versions instead, which need no marker; the 26.12.0 store's row was measured before that change, and its two
  builds state one table.
- **The manifest and the index came with the entries**, and the preparation walked every model once all the same, in
  0.43 to 0.66 s and 4.8 to 4.9 s of CPU: its own version moved between the builds, apart from the store's. A build
  whose preparation stands where the last one's did reads the manifest as it was written.
- **No entry was taken over on a miss**: the builds state one version a kind, so every entry stood where the newer
  asked.
