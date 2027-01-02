# What a read of the system and the heap takes on the handheld — 2026-11-20

At `631b42ce02` the arbiter read the system's figure and glibc's heap report (`malloc_info`, every arena walked under
its locks) once a second, and the harness said the slowest read since each stop: on the first stops of a sampled
Repack tour, 9.0, 9.8 and 11.0 ms at the most, where the desk's vanilla shot read in 1.6. The heap is read every 30 s
since (`Resource::SystemSampler::sHeapPeriod`), the system's figure every second.
