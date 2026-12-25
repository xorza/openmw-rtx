# The launcher's and the wizard's look

The decisions behind it. The colours are in `components/graphite/palette.hpp`, and the tests in
`apps/components_tests/graphite/` hold the contrasts, the sizes and every page. *(user)* marks the user's own decision.

- **The Qt programs wear palantir's dark palette** (`Palette::DARK` at `67955d19f`), its window and band a rung lighter
  *(user)*, at Fluent 2's dark backgrounds. Refused: a build reaching into palantir's sources.
- **The accent is Morrowind's leather** *(user)*: the main menu art's mean, lifted at its hue until a focused edge reads
  3:1 on a field.
- **Always dark, on every system** *(user)*, the title bar included; the editor keeps upstream's look.
- **The system's family at 16 px** *(user)*, set in points, as `QWizard` grows its title from the point size.
- **Fusion, the palette and a proxy style; no style sheet**, as Qt Creator draws its dark theme (`Graphite::Style`), so
  code that sets a palette keeps working. Refused: a style sheet with variables, which overrides what code sets and
  turns check marks and arrows into image files.
- **A button, a field, a combo box and a spin box are one row's height** *(user)*, so they line up beside each other; a
  check box and a radio are tighter, and an icon's tool button is a row's square.
- **Error ink is lifted at its hue until it reads 4.5:1** on a field; `Qt::red` reads 2.40:1.
- **A focus is an edge, never a dotted rectangle**, a button's only when the keyboard moved it there (CSS's
  `:focus-visible`).
- **Menus and tooltips are square**: a rounded top-level window is translucent and draws black corners without a
  compositor.
- **Scroll bars have no arrows and are never transient.**
- **Lucide's line icons on every system**, recoloured to the palette's text (`Misc::ScalableIcon`). A dialog's buttons
  carry none.
- **No frame within a frame**: a group box with no title draws none, as KDE's and Apple's guidelines advise.
- **A selected row is a fill and the accent's pill at its start**, as Fluent 2 marks one. Refused: the tint, a muddy
  wash; the accent's full fill.
- **A mnemonic is underlined only while Alt is held.**
