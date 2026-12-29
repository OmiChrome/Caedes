# The design

These pictures are the target. Settings are not redrawn yet and only have the new colours; everything else is built. `tools/pictures.sh` takes the same pictures of the program. One picture pixel is one logical pixel. The panel is the part inside the 40 px margin; the wallpaper behind it is only there to show the glass. Where a picture and this page disagree, this page wins.

`Main` is Home. `GlassWhite` and `GlassOff` show the glass at its limits. `Light*` show the light mode. Processes, browser tabs and the web search row are not built yet.

## Layout
- Panel 880 x 580, corner 14. Compact: 880 x 114. Search bar 64, bottom bar 50. Text sizes below are Normal at 100 percent; the text size setting scales text, rows, bars and panel together.
- Text is in Plasma's own font. Search 22; row title 17, medium; row subtitle and type 16; list rows beside a preview 16; everything else 15; section titles, table heads and hints 14, semibold for titles. Nothing is smaller than 14.
- Row 52 high, inset 8, corner 10, icon 30. Beside a preview: list 360 wide, rows 50.
- A row reads: icon, title, subtitle, alias in an outline; the type at the right edge.
- Clipboard, snippets and files: list left, preview and an Information table right, one filter menu in the search bar.
- Actions menu: above the bottom bar at the right, 422 wide, its search field at the bottom. Ctrl+K opens it, and Ctrl+B keeps working. Up and down: arrows, Ctrl+P and Ctrl+N, and Ctrl+J for down.
- Settings: tabs with an icon above the name, 86 high; labels right-aligned in a 270 column, controls to the right. No search bar and no bottom bar. Escape goes back.

## Colours
| | Dark, the default | Light |
|---|---|---|
| Panel, glass Subtle | `#1b090e` at 80% over the blurred desktop | `#fff7f5` at 80% |
| Panel, glass Clear | 76% | 76% |
| Panel, glass Off | `#170b0e` solid, border `#4b2a31`, bottom bar `#2a1015` | `#fff7f5` solid, border `#d9c3c1` |
| Text, second text | `#fbf3f1`, `#d9c8c7` | `#2b1116`, `#5e3a40` |
| Matched letters, danger | `#ff9aa6` | `#a3122a` |
| Lines | `#ffcdd0` at 16% | `#600c1c` at 16% |
| Fields and buttons | `#ffe1e1` at 9 to 14% | `#780c20` at 9 to 14% |
| Panel edge | `#ffbec3` at 26%, top edge `#ffebec` at 40% | white at 70% |

Selected row, both modes: a bead of blood. From the top `#a9172f`, `#7f1024` at 60 percent, `#951529`; a 1 px light line at the top (`#ffc8cd` at 50%) and a fainter one at the bottom; text white, second text `#ffe1e4`.

Bottom bar, both modes: blood in a glass. `#a2142c` at 78% to `#4d0815` at 92%. Its surface climbs 14 px up both sides of the panel in a curve and carries a 1.2 px line of `#ff9aa6` at 75%. It stands still.

## Glass rules
1. **The desktop does the blurring, never Caedes.** Ask for it with `ext-background-effect-v1` (KWin 6.7 and newer), for the rounded shape of the panel. Without it, use glass Off. Caedes never copies the screen.
2. **Text is readable on any wallpaper:** at least 4.5 to 1 over pure white and over pure black behind the glass. A test works this out from the theme's colours. A theme that fails gets less glass, not less contrast.
3. Menus and questions over other text are nearly solid: 95 and 97 percent.
4. Nothing moves by itself, and nothing wakes the program for decoration.
