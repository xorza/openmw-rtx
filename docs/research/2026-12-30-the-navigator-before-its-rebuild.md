# What the navigator finds, before its rebuild

Taken on 2026-12-30 over vanilla Morrowind with both expansions, in the release build, by `./omw release nav`. It is the
record the rebuild is held to.

## Asking the edges of the pathgrids

Every edge of the content's pathgrids is asked of the bare mesh, without the links that carry the same edges into it.
Outdoors everyone paths at a person's size. The smallest walker is 32 units wide, a person 59, and the largest 357.

| walker | where | edges | no way | led round |
|---|---|---|---|---|
| a person | outdoors | 19,477 | 1,044 (5.4%) | |
| a person | indoors | 58,522 | 1,313 (2.2%) | |
| a person | both | 77,999 | 2,357 (3.0%) | 322 |
| the smallest | indoors | 58,522 | 583 (1.0%) | 100 |
| the largest | indoors | 58,522 | 45,470 (77.7%) | 17 |

- **The losses gather in a few places.** Two outdoor cells hold 711 of the 1,044, and one sewer 132 of the 583.
- **The smallest is shut out of 75 edges a person has a way over**, 22 of them in one cave. No cause is known yet.
- **Two runs agree to the byte.** One takes about four minutes with the store filled.

A first run asked the outdoor cells with the player's body left elsewhere, and lost 99% of their edges. The mesh is
built about the body, not about the cell that was entered.

