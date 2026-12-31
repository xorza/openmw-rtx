# Open issues

- **A creature sent across the Balmora Council Club may take minutes, by the random draw.** `nav --walkers` over the leg
  "Balmora, Council Club, across" arrives after 52 s with the default seed and 93 s with seed 3, and with seeds 1 and 2
  is still on its way after 180 s, on a path over the mesh and the pathgrid's links by the stairs in the middle. It took
  the same 52 s before the navigator was rebuilt. The cause is not known.
- **The upstream merge's review is not told of a conflict resolved to the fork's own file.** `edited.txt` lists the files
  that differ from `HEAD` after the agent (`upstream.yml`, "What the agent changed past git's own merge"), so a
  resolution that dropped all of upstream's change to a file is missing from it, and no review reads it.
- **A termination signal asked under a loading screen is heard only once the loading ends.** `SDLUtil::InputWrapper`
  reads the window's events alone there and leaves `SDL_EVENT_QUIT` queued, so a start that prepares content for minutes
  runs on, and a save named on the command line is loaded first. Closing the window is heard at once.
