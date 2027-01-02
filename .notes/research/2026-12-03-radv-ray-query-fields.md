# What a ray query leaves in a wave's registers on RADV — 2026-12-03

RADV, Mesa 26.2.3, compiled for the handheld's chip under Mesa's `amdgpu` drm-shim
(`2026-11-15-radv-wave-tiers.md` says how), the shipped modules of master `178dfed25c`. A wave's registers before
scheduling (`Pre-Sched VGPRs`), the registers the driver gives it (`VGPRs`) and the waves a SIMD then runs.

## What rides

`2026-11-15-radv-wave-tiers.md` found eleven registers riding the loop a traversal stands in. They are the query's
own intersection records, read off the eye's stage with a relief (`visibility maps relief`, 111 before scheduling)
by a backward liveness over ACO's listing:

- **The candidate's**: its barycentrics, its primitive, its distance, its type, and the address of its triangle,
  two registers, which the position fetch reads (`RTX_READ_CANDIDATE_EDGES`): seven.
- **The closest hit's**: its barycentrics, its primitive and two words more: five.

`radv_nir_lower_ray_queries.c` lowers `rayQueryInitializeEXT` to stores of the ray, the traversal's state, the
closest hit's distance and type and both records' instance address, and of nothing else of the two records. What a
shader reads of a candidate stands behind `rayQueryProceedEXT` answering true, and of the closest hit behind its type,
which NIR cannot tie to the stores inside the traversal: so each field's value from the query's last traversal is
live into the next, through everything the loop holds between the two. A stage's one traversal site
(`queryScene`) makes that every stage's loop.

## Said dead at the initialization

Mesa's tree at 26.2.3 with the two records' remaining fields stored undefined in `lower_rq_initialize`, sixteen
lines, built beside the stock driver and run under the same shim with Mesa's disk cache off and the set's pipeline
cache cleared, since two builds of one commit share a cache UUID:

```c
   nir_deref_instr *isecs[] = {closest, candidate};
   for (unsigned i = 0; i < 2; ++i) {
      isec_store(b, isecs[i], primitive_addr, nir_undef(b, 1, 64));
      isec_store(b, isecs[i], primitive_id, nir_undef(b, 1, 32));
      isec_store(b, isecs[i], geometry_id_and_flags, nir_undef(b, 1, 32));
      isec_store(b, isecs[i], opaque, nir_undef(b, 1, 1));
      isec_store(b, isecs[i], frontface, nir_undef(b, 1, 1));
      isec_store(b, isecs[i], sbt_offset_and_flags, nir_undef(b, 1, 32));
      isec_store(b, isecs[i], barycentrics, nir_undef(b, 2, 32));
   }
   isec_store(b, candidate, intersection_type, nir_undef(b, 1, 32));
   isec_store(b, candidate, t, nir_undef(b, 1, 32));
```

| kernel | before scheduling | registers | waves |
|---|---|---|---|
| `panes` | 182 → 170 | 192 | 5 |
| `panes maps` | 197 → 179 | 256 → 192 | 4 → 5 |
| `panes maps relief` | 191 → 175 | 192 | 5 |
| `panes sea` | 188 → 176 | 192 | 5 |
| `panes sea maps` | 203 → 185 | 256 → 192 | 4 → 5 |
| `panes sea maps relief` | 198 → 181 | 256 → 192 | 4 → 5 |
| `visibility maps relief` | 111 → 110 | 128 → 112 | 8 → 9 |
| `visibility sea maps` | 110 → 109 | 112 | 9 |
| `visibility sea maps relief` | 112 → 110 | 128 → 112 | 8 → 9 |

- **The two stages whose traversal stands in a peel's loop move**, the layers' by twelve to eighteen registers,
  since their peak stands between two traversals. Every other stage's peak stands where the records are live
  anyway, inside its traversal's candidate test or in a resolve past its last ray, and holds what it held: the
  bounce at 73, the landing at 89, `direct` at 95, `media` at 157, the water's stage at 135.
- **Thirty-eight of 114 pipelines compile to other code**, each by tens of instructions.

**Not measured**: a frame. The change is the driver's, and nothing a module can say reaches the records: a query is
opaque to GLSL, and neither a second query nor `rayQueryTerminateEXT` writes them. Whether the stores hold on a card
is not shown by a shim, which executes nothing: the Vulkan specification makes every read they reach invalid usage,
a candidate's before `rayQueryProceedEXT` answers true and a committed hit's where its type is none.
