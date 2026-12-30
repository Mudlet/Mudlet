# Design System Adoption: IRC, Debug Filter Bar, and Mapper

Three desktop surfaces now share Mudlet's `uiDesign` tokens and stylesheet helpers so Light and Dark appearances stay consistent without hardcoded chrome colors.

## Restyled surfaces

- **IRC client (`dlgIRC`):** Applies `uiDesign::themeTokens()`, `inputStyleSheet()`, `itemRowStyleSheet()`, and `scrollBarStyleSheet()` to the channel/nick trees, chat display frame, and message input, and updates live on `mudlet::signal_appearanceChanged` and palette changes.
- **Central Debug Console filter bar (`TDebugFilterBar`):** Styles `QToolBar#debugFilterBar`, the filter input, category combo box, and popup menus via `uiDesign::toolBarStyleSheet()`, `inputStyleSheet()`, and `menuStyleSheet()` inside `restyleIcons()`.
- **2D Mapper panel & overlays (`dlgMapper`):** Styles `widget_panel`, `mpEmptyStateOverlay`, and `mpProgressOverlay` from `uiDesign::themeTokens()` inside `refreshColours()`, gives the map download action primary button styling (`uiDesign::scmProp_primaryButton`), and reacts live to `mudlet::signal_appearanceChanged`.

## Quick verification

1. Open an active profile, launch the **IRC client**, toggle the **2D Mapper** (`Alt+M`, and expand the bottom control drawer), and open the **Central Debug Console** (`Alt+E` → `Ctrl+0`).
2. Switch between **Dark** and **Light** appearance in **Settings → General**. All three surfaces should restyle immediately with readable contrast.
3. Run the automated suite:
   ```bash
   ctest -R "^(DebugFilterBarGlyphTest|DebugConsoleFilterTest|IrcWindowMarkupTest|EmbeddedMapperCreationTest|ReadabilityAuditTest)$"
   ```
