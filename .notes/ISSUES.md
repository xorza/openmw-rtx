# Open issues

- Lua's `KeyEvent.symbol` (`apps/openmw/mwlua/inputbindings.cpp`) is a single byte for a key code from 128 to 255, such
  as `é` on a French layout, which is not valid UTF-8.
