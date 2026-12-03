# Open issues

- **A run on a Windows host is a background task** (`tools/omw/remotewindows.py`): `schtasks /create` makes the task at
  the scheduler's default priority 7, so the harness it starts runs in the below-normal priority class, at I/O
  priority 1 (low) and memory priority 2, read off the running process during a tour (`GetPriorityClass`,
  `NtQueryInformationProcess`, `GetProcessInformation`); the desktop's own shell beside it has the normal class,
  I/O priority 2 and memory priority 5. Every frame time, working set and paging figure taken there is of a
  process the system treats as background work.
