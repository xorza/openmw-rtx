# The interface

MyGUI draws the whole interface, as upstream; only its backend changes. `MyGUIPlatform::GuiRenderManager` is the seam,
implemented by upstream's OSG manager and by `MyGUIRtx::RenderManager` over `Rtx::GuiRenderer`. A picture inside the
interface is traced from a scene of its own, with no history.

*(user)* marks a decision the user made.

- **The interface is drawn in the present's submit, and in one of its own where the present takes no image**
  (`GuiDrawer::present`), as a minimised window's does (GitHub #94), or where what is shown is read ahead of it
  (`VulkanRenderer::readShownPixels`), as a film reads each frame. Refused: no interface on an unshown frame, which
  leaves a screenshot without it.
- **The frame a loading screen holds up is written through its texture's own lock, and the interface owns the texture**
  (`FrameReader::freeze`).

- **No font is kerned**, where MyGUI 3.5 kerns by default: a book's page is set by the game's own code, which does not,
  so a book and a widget would set one font two ways. A build with it also asks about every pair of a font's
  characters, millions of them for a mod's font that states no range.

## HDR

- **A picture over white is held in SDR's own display values, carried on past one** (`PictureRange::Hdr`), and is
  written as PQ once, after the interface, so a menu blends as it does in SDR. Refused: the frame made in PQ, where the
  interface's edges and glass blend wrong and every pass would know of nits; scRGB, which NVIDIA's Linux driver does not
  offer.
- **SDR is HDR at a headroom of one**: one curve whose end is the display's peak over white (`toneMap`), so what stands
  under the compression is one picture on both, and SDR's is what it was to the bit. Refused: a curve of HDR's own.
- **Up to white, HDR shows the light an SDR display does**: the picture's values, encoded by the sRGB curve, are decoded
  at a gamma of 2.2 (`shownLight`), as a monitor shows them and as KWin shows an SDR window. The sRGB curve's own
  inverse put the darkest tenth of a dark room at two to seven times that light, a grey haze
  (`.notes/research/2026-12-30-hdr-darks-against-sdr.md`). Past white the inverse stays, so a highlight keeps the light
  the tone curve gave it. The cost is on Windows, which decodes SDR windows by the sRGB curve in HDR, so a dark grey in
  a menu is darker than the desktop's. Refused: a toe on the HDR picture's tone curve (GitHub #132), which left most of
  the haze and moved the screenshots.
- **White is the system's**: its SDR white in nits on Windows, and 203 on Wayland, whose compositor scales the picture
  to where the player's slider puts it ([KWin's scaling](https://bugs.kde.org/show_bug.cgi?id=494134)). Refused: a paper
  white and a peak of the game's own, which repeat the system's settings and disagree with them.
- **The display is the one the window stands on, asked each settled frame** (`Presenter::followDisplay`). Refused: the
  first display that has HDR, read at the start; a patch of SDL 3.4, which on Windows reports neither a move to another
  display nor the brightness slider until
  [c0044f8b19](https://github.com/libsdl-org/SDL/commit/c0044f8b1987edfab54eb7ae97f27e8168a5732d), so the game is
  started again there.
- **What leaves the device as a picture is SDR**, and a measured run is SDR unless `--hdr` asks, whatever the shipped
  setting says.

## A live scale and font size

`[GUI] scaling factor` and `[GUI] font size` apply while the game runs
(`.notes/research/2026-10-31-mygui-font-lifetimes.md`, `.notes/research/2026-10-31-mygui-list-line-height.md`).

- **Derived, not cached**: the fit is computed at every layout and compared with the last. Refused: one raster for the
  largest scale, always paid; a restart.
- **One owner, one call** (`Gui::InterfaceFonts::fit`), and **a font is rebuilt in place**. Refused: loading the fonts
  again by name, which leaves every text holding a deleted font.
- **Every font user is known by construction**: texts and lists stand in MyGUI's factories and enter a registry.
  Refused: a walk of the widget tree, which misses skin children and popups.
- **A window that keeps sized rows lays them out again** (`WindowBase::refitText`). Refused: rebuilding the whole
  interface, which loses every window's and Lua element's state.
