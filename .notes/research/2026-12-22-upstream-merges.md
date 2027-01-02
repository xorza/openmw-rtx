# What a month of upstream merges cost, 2026-11-24 to 2026-12-22

Every run of `upstream.yml` and every CI run of its pull requests, from their logs. Times are UTC, minutes of a job.

- **24 merges landed, each without a person.** 8 passed CI at once; the other 16 took 21 rounds of fixes, three at the
  most. One merge stopped half resolved on 26 November and blocked the next two days, its agent having left the work to
  helpers that ended with it; the cage has denied helpers since.
- **The wait is CI.** A round's agent takes 1 to 4 minutes, its CI run 11 to 131.
- **No merge was followed by a CI run of master**, as the merge is pushed by the workflow's own token, so only a
  person's push refreshed the caches. The hosted Windows image moved its compiler from 19.52.37029 to 19.52.37032
  between 17 and 18 December, two days after the last push:

  | Pull requests' `windows-msvc` | Runs | Median | Range |
  |---|---|---|---|
  | 12 to 17 December | 10 | 42 | 11 to 56 |
  | 18 to 22 December, one object of 2,427 found | 9 | 126 | 92 to 131 |

- **What failed, of the 21 rounds:** clang-tidy in 19, `checks` in 11, a build or a test in 9. All 11 of `checks` were
  upstream's header guards, include order or integer spellings, in files upstream added or git merged by itself, which
  no formatter had been over. Its steps stopped at the first that failed, so a guard hid the format behind it.
- **Three rounds were for layout alone**: two for the format a guard had hidden, and one for `std::int32_tvalue`, a type
  an agent respelled by hand. A fourth round's build failed on the same slip.
- **Replayed**: each of 23 of these merges as its agents left it, `omw format` over every file it changed. 9 failed
  `checks` before, none after.
- **Tokens**: 25 merges, 24 reviews and 21 fixes came to $89 at list price: $50, $22 and $18.

## The first merge laid out before CI and followed by master's

Pull request 121, the same evening, on caches a run of master had just saved: 33 minutes from its start to master, 3
commits of upstream and 2 conflicts, one round of fixes.

- 6 minutes to the pull request, 19 seconds of them the layout, which found nothing to change.
- CI took 12 minutes, twice. `checks` passed at once; clang-tidy linted 6 sources of 2,147.
- The round was one `modernize-use-auto`, in a file the resolver had edited and the review had read. The review's
  instructions name such findings since.
- Master's CI began 3 seconds after the merge.
