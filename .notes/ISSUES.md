# Open issues

- **A termination signal asked under a loading screen is heard only once the loading ends.** `SDLUtil::InputWrapper`
  reads the window's events alone there and leaves `SDL_EVENT_QUIT` queued, so a start that prepares content for minutes
  runs on, and a save named on the command line is loaded first. Closing the window is heard at once.
