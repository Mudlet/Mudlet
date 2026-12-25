# Main Toolbar Customizer & Global Command Palette

## Adaptive Main Toolbar fitting & customizer

### Zero-overflow fitting

`mudlet::fitMainToolBar()` removes Qt's extra horizontal `QToolButton` padding and, when needed on tighter widths or larger desktop fonts, gently steps button label size down in `0.5pt` increments to an `8pt` readable floor so standard desktop widths show every main toolbar action without collapsing behind the overflow button. On very narrow windows (or when a profile stylesheet takes ownership of the toolbar), Mudlet falls back cleanly to standard overflow handling.

### Right-click toolbar customization

Right-click anywhere on the Main Toolbar to:

- Switch density presets: **Compact** (default), **Standard** (wider spacing), or **Icon-only**.
- Show or hide individual toolbar buttons, or choose **Show all buttons** to reset.
- Jump straight to **Command Palette (`Ctrl+K`)** or **Hide Main Toolbar**.

Settings persist in `Mudlet.ini` under `mainToolBarDensity` (`0` = Compact, `1` = Standard, `2` = Icon-only) and `mainToolBarHiddenButtons`.

## Global fuzzy Command Palette (`Ctrl+K` / `Ctrl+Shift+P`)

Press **`Ctrl+K`** or **`Ctrl+Shift+P`** from anywhere in Mudlet to open `TCommandPalette`:

- **Fuzzy matching:** Type partial words or initials (for example `pref`, `tool`, `dark`, or a profile name) to rank matching entries by prefix and subsequence score.
- **Categories covered:**
  - **Profiles:** Open Profile Manager, Quick Connect, switch to an open profile tab, or connect to any saved profile on disk.
  - **Editors & Tools:** Triggers, Aliases, Timers, Buttons, Scripts, Keys, Variables, Map, Notepad, Package Manager, Settings, Full Screen, Mute All Media, Manual, and About.
  - **View & Appearance:** Dark / Light / Follow System appearance and Compact / Standard / Icon-only toolbar density presets.
- **Keyboard controls:** **`↑`/`↓`** to select, **`Enter`** to run, **`Esc`** to close.
