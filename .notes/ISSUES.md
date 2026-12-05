# Open issues

- **A texture's plan row with no want yet reads as wanting level 0** (`TexturePlanRow::mWanted`,
  `TextureTable::getWant`): the row has no value for a texture nothing has asked, and the rule for a fall that
  lowers nothing answers for it.
