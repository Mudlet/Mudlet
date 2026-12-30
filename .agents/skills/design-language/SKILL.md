---
name: design-language
description: >-
  Read before adding, changing or restyling any window, dialog, panel, form, toolbar, button,
  field, icon or colour in Mudlet's C++ UI. Gives the shared recipes in src/uiDesign.h, the
  rules every styled surface follows, which windows have adopted the design and which have not,
  and the checklist for bringing a surface in. docs/design-language.md holds the reasoning.
license: GPL-2.0-or-later
---

## When to use

Any task that touches what a user sees in a Qt widget: a new dialog, a new row on a form, a
new button, an icon, a colour, a stylesheet, a `.ui` change, a palette tweak, "make X look like
Y". Read this first, then the sections of `docs/design-language.md` this file points at. The
script editor (`src/dlgTriggerEditor.cpp`) is the reference look; the settings dialog
(`src/dlgProfilePreferences.cpp`) is the worked example of shelling an existing `.ui` file.

## The rules that never bend

1. **No colour literal.** Every colour is mixed at runtime from `uiDesign::themeTokens()`
   with `blend()`, `rgba()`, `readableOn()` or `stateColor()`. `test/DesignColourLiteralTest.cpp`
   scans every adopted file and fails on a hex string, an `rgb(`/`rgba(` with its channels
   written out, `Qt::red`, `QColor(r, g, b)`, CSS colour words in a declaration and a literal
   that is a colour word on its own - `qsl("black")` fed to an `.arg()` counts. A colour that
   is a *value being shown* (a colour well, a console palette)
   is marked `// theme-fixed: <why>` on its line. Never use that marker to skip mixing chrome.
2. **Read `qApp`'s palette, not the widget's.** Assigning a stylesheet freezes a widget's
   palette. `themeTokens()` reads the application palette; `darkPage` is measured from the
   page colour, never from `MudletApp::darkMode()`.
3. **One recipe per control kind.** A field, a check mark, a button, a card, a sidebar, a
   scrollbar each have exactly one stylesheet builder in `src/uiDesign.h`. Call it. Never write
   a second rule for the same control in a window's own sheet, and never copy a builder's rules
   out into another file.
4. **Scope input and control rules, never set them on a window.** `inputStyleSheet()`,
   `choiceStyleSheet()` and `buttonStyleSheet()` take a `selectorPrefix`. The settings dialog
   passes `#settingsStack`, the editor sets them on each form widget. Unscoped on a window they
   reach search fields, tree inline editors and the code pane's find bar.
5. **Glyphs are Lucide SVGs, loaded only through `uiDesign::glyphPixmap()`** and tinted with
   `tintedGlyph()` / `tintedIcon()`. Stroke width is the token `scmGlyphStrokeWidth`. A
   stylesheet that needs a picture points at a PNG written into the glyph cache by a helper
   shaped like `themedArrowFile()` in `src/uiDesign.cpp` (1x file plus an `@2x` twin). Never
   `QPixmap(":/icons/foo.png")` for chrome; never a new raster icon. See `docs/design-language.md`
   section 2.
6. **Radius follows control size** (`scmRadiusChip` 4, `scmRadiusInput` 5, `scmRadiusPanel` 8,
   `scmRadiusProminentInput` 8). No rule writes a radius of its own.
7. **A sheet names a size only through `uiDesign::typeSize()`**: four whole-point steps,
   `Caption` / `Body` / `Title` / `Display`, never a percentage (Qt's parser ignores it, so the
   rule silently sets nothing) and never a written number. `DesignColourLiteralTest` fails on both.
8. **Chrome words are `mutedText`; typed values are `text`; chosen or hovered is `accentText`.**
   Every ink is walked to a measured contrast floor (`scmTextMinimumRatio` 4.5:1,
   `scmQuietMinimumRatio` 3:1) and `ReadabilityAuditTest` checks both appearances.
9. **Shell over `.ui`.** Do not rewrite a `.ui` file to restyle it. Detach widgets with
   `detachFromLayout()` / `removeFromLayoutTree()` and move them into a runtime-built shell, so
   object names, connections and translations survive. The exception is a form whose layout is
   itself wrong (the Buttons form was rewritten as one grid).
10. **Object names and dynamic properties are the test interface.** Prefix them per window
    (`settings*`, `editor*`, `about*`); three are shared by contract: `settingsRail`,
    `settingsFocused`, `settingsSurface`. Setting a property after show needs
    `uiDesign::repolish()`. Full tables: `docs/design-language.md` section 3.
11. **Human copy.** Controls say what happens in a player's words; every user-visible string
    is `tr()` with a `//:` translator note on the line above.
12. **Measured responsiveness.** Breakpoints come from font metrics, the style's own metrics
    and `sizeHint()`s, with a different collapse and restore threshold so nothing oscillates. A
    breakpoint inside a scrolling page is taken against the width with the scroll bar's room kept
    whether it is showing or not: a section that wraps can make the page tall enough to need the bar,
    and the width the bar then takes would hold it wrapped.
    What a style leaves round what it draws is the style's, not a constant: it changes with the
    appearance, so anything measured against it is taken again on `QEvent::StyleChange`.

## Tokens

`uiDesign::ThemeTokens` (`src/uiDesign.h`). Pick by what the widget *is*:

| Token | Use for |
| --- | --- |
| `page` | The window and its scaffolding: toolbar, status bar, sidebar pane, columns, scroll areas |
| `card` | A panel raised off the page; menus and popups |
| `pane` | A column told apart from the page beside it (a fifth of the card lift) |
| `field` | Anything typed into or picked in; a check mark's fill |
| `border` | The hairline round a card, field, button or mark |
| `separator` | The seam between two panes |
| `text` | Typed values and body copy |
| `mutedText` | Every word of chrome: labels, headings, status, chips |
| `disabledText` | An unavailable word |
| `accent`, `accentText`, `accentSoft`, `hoverSoft` | The chosen thing, its ink, its wash, the hover wash |
| `focus` | Every keyboard-focus frame, ring and underline, never the accent: the accent walked to `scmQuietMinimumRatio` on `page`, `pane`, `card` and `field` at once, since the platform's accent can be a pastel (macOS light `#a5cdff`, 1.65:1 on a card). The frame is `scmFocusBorderWidth` (2px), its extra pixel given back out of the padding so nothing moves |
| `marker` | The search highlight pen |
| `darkPage` | Which of the two treatments a rule takes |

State colours (ok, warning, error) come from `stateColor(scmStateHue_*, darkPage)`.

## Recipes (all in `src/uiDesign.h`)

| Need | Call | Notes |
| --- | --- | --- |
| Line edit, text edit, combo box, spin box | `inputStyleSheet(tokens, contentHeight, prefix)` | Claims combos and spin boxes only once the chevron PNGs exist; the focus frame on focus. Every single-line kind (line edit, combo box, spin box, colour row) is one height, held there by the sheet's `max-height` as well as its `min-height`: 28px (`scmInputHeight`), or the font's line plus the frame where the font is taller. Pass `inputContentHeight()` of the widget the sheet is set on, the same to `buttonStyleSheet()`, and call `restyleOnInputHeightChange()` once, so the window is styled again when a font change moves that height; a text edit is not capped. A control that has to be another height keeps it with `holdHeight()` where it is sized, never with a rule of the window's own. Then `lineUpNumberBoxesWithFields(container)`, so a spin box's value starts where a field's text does, and `letPopupsTakeTheFieldsCorner(container)` on the container the sheet was set on, and again wherever a combo box is built after that pass, or a dropped-down list's corner is cut out over the square corner of the window it lives in, and a list opened from a focused box comes up short of its last row |
| Check box, radio button, checkable card mark | `choiceStyleSheet(tokens, prefix)` | One mark: field fill, hairline, accent when set, a dash for `Qt::PartiallyChecked`, the focus frame on focus at the mark's own size; cards get it through `cardIndicatorStyleSheet()`. Then `keepClickFocusOffControls(container)` on the container the sheet was set on, or a click leaves the focus frame behind on every base style that answers `SH_Button_FocusPolicy` with `Qt::StrongFocus` |
| Push button, button with a menu | `buttonStyleSheet(tokens, contentHeight, prefix)` | Same height and radius as a field; Lucide chevron as the menu indicator; the focus frame on focus, with the chevron and a split button's menu half put back where the hairline had them. A tool button that has to keep a split - the body acts, the trailing half opens a menu - is drawn by the same rule once it carries `scmProp_menuButton` (`uiMenuButton`); opt-in, so a window's self-painting tool buttons are untouched. Colour wells keep their own per-widget sheet. Same follow-up call as the row above - one `keepClickFocusOffControls()` covers both recipes |
| The trailing half of a split button | `splitButtonMenuHalfStyleSheet(buttonSelector, cornerRadius, tokens)` | Two click areas have to read as two: the seam on the half's leading edge, its own wash a step ahead of the body's, and the Lucide chevron in place of the platform triangle. `buttonStyleSheet()` calls it for a `uiMenuButton`; a window drawing a split button of its own face - the editor toolbar's Save Profile - calls it with that button's selector and its own radius, and holds the words clear itself with `padding-right` of `scmInputDropDownWidth` |
| Flat toolbar | `toolBarStyleSheet(toolBarSelector, seam, tokens)` | The bar on the page's own surface, the hairline seam on the edge `ToolBarSeam` names (`Bottom` for a bar across the top of a window, `Top` for one at its foot), the `::separator`, the `::handle` grip and the buttons - flat and frameless at rest, `hoverSoft` under the pointer, `accentSoft` while held or switched on, the word in `accentText` throughout so it lights with the glyph beside it. Scoped to the bar, not the window, so a window holding two bars draws each. `scmToolBarGripExtent` and `scmToolBarButtonRadius` / `scmToolBarButtonPadding*` are the measurements a caller reads for anything of its own that has to line up. What one bar carries on top - a split button - follows the shared part in that window's sheet. Never `buttonStyleSheet()` here: it gives every button a face and a frame |
| Disclosure button (a strip or row that opens and closes) | `disclosureButtonStyleSheet(buttonSelector, tokens)` | A checkable button carrying a glyph and a word: a button's own face, the chrome tone and the border hairline at rest, `accentText` on the accent's wash and hairline while checked, so it says the thing it opened is on show, and the focus frame from the keyboard. The selector names the one button, or every tool button on the form is claimed. Set the height from the caller - the padding is air round the contents, not the height |
| A button that is a glyph and no word | `iconButtonStyleSheet(buttonSelector, tokens, inset)` | No face: a frame round a glyph this small reads as a second control. A hairline in no colour at rest, `scmRadiusChip`, `hoverSoft` under the pointer and the focus frame with the keyboard on it, its extra pixel out of the padding, so focus changes no size and moves no glyph. The selector names the buttons it claims, or every push button under the sheet is taken. The caller fixes the size - a square of `inputHeight()` beside fields - and re-inks the glyph with `tintedIcon()` at `scmIconButtonGlyphSize` on every restyle; the default `inset`, `scmIconButtonInset`, centres that glyph in a square a field's height. Not `keepClickFocusOffControls()` here: it makes a push button `Qt::TabFocus`, which Tab passes over on macOS while Keyboard navigation is off. A button that has to stay a Tab stop keeps `Qt::StrongFocus` set in code, not left to the style, and hands the keyboard back when a click gives it focus (`Qt::MouseFocusReason`), so a click leaves no focus frame behind and still presses it. The script editor's find bar uses it, handing the keyboard back to wherever it was - the code or a field |
| Menu, context menu | `menuStyleSheet(tokens, prefix)` + `letPopupsTakeTheFieldsCorner(container)` | The list a combo box drops, on the card tone: the field's hairline, `scmRadiusInput`, the chip's corner on a row, `accentSoft`/`accentText` under the pointer's row, and the one choice mark on a checkable one - or, on one carrying a picture, which Qt draws in the mark's place, an `accentSoft` wash behind the glyph while it is switched on, which `menuIconWashStyleSheet(tokens)` alone gives menus a script's sheet draws, ringed there in a 1px `accent` outline, as the wash alone reads near 1.2:1 on a dark script menu. Set it on whatever the menu hangs off - a button's menu is reached by the bar's sheet - and open the corner on that same container. A menu built at the moment it is needed gets both from the code that builds it, before `exec()` |
| Tab strip | `tabBarStyleSheet(tabWidgetSelector, tokens, paneInset, direction)` + `prepareTabStrip(pTabBar)` | A tab is a word on the line it switches, for view and document tabs alike: one `border` hairline across the whole width of what is under the strip, the chosen word `accentText` at `scmTabChosenWeight` on a `scmTabUnderlineWidth` accent underline laid over that hairline, every other word `mutedText`, hover moving only the word's ink to `accentText`, and nothing behind a tab in any state. The first word starts on the content's left edge; tabs are parted by `scmTabGap` trailing each word. From the keyboard the underline thickens to `scmTabFocusUnderlineWidth` in the `focus` colour, up into the air under the word, so nothing moves - a border round the word would push it off the content's line. Every state is measured semibold, since `QStyleSheetStyle` sizes each tab by its own state's rule font and `setCurrentIndex()` re-lays the strip when the chosen tab's size changes; the strip's style that `prepareTabStrip()` sets under the sheet draws an unchosen word back at the bar's own weight, from its leading edge. In a `QTabWidget` the hairline is the pane's `border-top`, lifted onto the bar's bottom row; the pane keeps `paneInset` (default `scmTabPaneInset`, 0 where the content already stands inside a margin) and `::tab-bar` starts the strip there. `prepareTabStrip()` gives that `QTabWidget` a style whose `CT_TabWidget` is the room the pane takes, in place of Qt's fixed 4px frame, so its size hint and minimum are what its pages, strip and inset need and a dialog can size itself from them, with no size policy or minimum of its own. A bare `QTabBar` spans its pane and draws the hairline as its base through the strip's style (`PE_FrameTabBarBase`), which also answers leading alignment and no eliding. `prepareTabStrip()` also turns document mode off (a document-mode tab widget paints no pane), turns `expanding` off and keeps every cross to `scmTabCloseBoxSize` and after its word: Qt's close button sizes itself from `PM_TabCloseIndicatorWidth` in its constructor and no `::close-button` size is asked, and Qt places that box on the tab's raw rectangle, in the gap to the next tab. The cross is `editor-clear.svg` through `themedGlyphFile()`, on `hoverSoft` under the pointer and `accentSoft` held down, cut to `scmToolBarButtonRadius`. A crowded strip's scroll buttons are left alone. A bare `QTabBar` that has to keep painting of its own - a font per tab, an indicator - cannot take this sheet, since a `::tab` rule hands the tab to Qt's stylesheet style: see `TTabBar`, which paints the same look from these same constants and `paintTabStripHairline()`. A script's sheet that names `QTabBar` takes a strip's tabs whole, dialog strips and profile tabs alike (`scriptSheetTakesTheTabs()`): for a strip on the recipe it may be on the application, the window or any widget above the window, since Qt carries a parent's sheet into a window made under it, so never put the recipe on the window or an ancestor of it. A new strip calls `prepareTabStrip()` where its window builds its sheets and includes `tabBarStyleSheet()` only when it answers true, and on the window's `StyleChange` builds them again when `tabStripOutOfDate()` answers true |
| Notice / banner | `noticeStyleSheet(frameSelector, tokens)` + `applyNoticeGlyph(label, kind, tokens)` | A line or two of words a window has to say something with: the accent's wash, a 1px accent hairline, `scmRadiusPanel` and `mutedText` words at the window's own font, with one 20px tinted Lucide glyph (`NoticeKind::Information` / `Warning` / `Error`) beside them. The selector names the one frame - the editor's `frame_notificationArea`, the connection dialog's `notificationArea` - and the caller sets `scmNoticePaddingHorizontal`/`Vertical` and `scmNoticeSpacing` on that frame's layout. Both `.ui` files ship a 3px box round 64px full-colour bitmaps at 16pt; undo those in code (rule 9), including `autoFillBackground(false)` on the frame and its labels, or the palette's window colour is painted over the wash and through the rounded corner. The words also take a `color:` sheet of their own on the message label: the area is hidden while the window is styled and the polish that brings it out writes the application's ink into the label's palette. Never place one under or over a list a double-click acts on: notices differ in height and move its rows between the two clicks |
| Card with a title inside the frame | `cardStyleSheet(CardMetrics, tokens)` + `cardIndicatorStyleSheet()` + `measuredCardTitleHeight()` | Measure the title height with the indicator rules in force, or the first control paints over the title |
| Sidebar list with rail collapse | `sidebarStyleSheet(...)` + `setSidebarCollapsed(...)` + `sidebarRowWidth(...)` + `SidebarItemDelegate` + `SidebarToggle` | The rail width, the paddings, the row height and the glyph are the component's own `scmSidebar*` constants; `SidebarMetrics` carries only what a window has a reason to differ by - the expanded width, which each measures off its widest row, and the vertical padding. A row is never a constant: `sidebarRowWidth()` asks the *base* style what an item of that name in bold and that icon needs (`CT_ItemViewItem`, widget `nullptr`, so a stylesheet style defers to the style underneath) and adds the accent bar and `::item` padding the sheet writes - a style leaves its own margins round an item's text, four pixels either side on macOS light against two under the dark theme, and a row measured for one elides in the other. `SidebarToggle` is the chevron on the seam, a child of the shell holding both panes, kept under `<window>SidebarLabelsShown` |
| Scrollbars on a surface | `scrollBarStyleSheet(prefix, tokens, surface)` | A scroll area's bars answer only to a descendant selector. The bar is `scmScrollBarThickness` (12) wide |
| Room for a vertical scrollbar | `keepRoomForVerticalScrollBar(pArea)` | For a tree, list or scroll area whose content must not change width as it starts or stops scrolling: a form's fields, a tree's rows. The bar's width is taken from the viewport at all times and only the bar is hidden while there is nothing to scroll, so nothing is laid out again when it comes or goes. Call it once, when the view is built; `ContentScrollArea` calls it for itself. Never get the same by switching viewport or layout margins as the bar shows and hides: one frame is painted at the old width first. Not for a view that is short of width, such as a sidebar rail, where the bar's 12px are better given to the content |
| A bar standing clear of the cards it scrolls | `scrollBarGapStyleSheet(scrollAreaSelector, direction)` after `scrollBarStyleSheet()` | The area's own vertical bar widened by `scmScrollBarGap` (8), given as a margin on the content's side - the settings pages' bars. Pass the area's selector, matched as a child selector so the bars of what it holds keep their width, and the window's `layoutDirection()`, and build the sheet again on `QEvent::LayoutDirectionChange`: Qt moves the bar to the left right to left but leaves the margin where it was. Pair it with room kept for the bar, `scmScrollBarThickness` + `scmScrollBarGap` beside the content whether or not the bar shows, or the content changes width as the bar comes and goes |
| Primary button | `buttonStyleSheet(tokens, contentHeight, prefix)` + `scmProp_primaryButton` (`uiPrimaryButton`) | The one act a window exists for, and never two on one window: `accentSoft` behind `accentText` on a 1px accent hairline, the wash deepened to `scmAccentWashStrength` under the pointer and with `hoverSoft` laid over that while pressed - the word then inked with `primaryPressedInk()`, walked on from `accentText` for that one fill so `accentText` need not move - and the ordinary unavailable look while it is switched off rather than an invitation that cannot be taken. Opt-in, so every other button on the form keeps the plain face. The package exporter's Export, the connection dialog's first-launch Start Tutorial and the About dialog's Patreon button carry it; that last one keeps `aboutPrimaryButton` only for its bold word and taller face, and writes no colour under it |
| A colour row: shown, typed, chosen, reset | `uiDesign::ColourValue` (`src/ColourValue.h`) + `setColourButtonGlyph(button, ColourButton::Choose` / `Reset, tokens)` | The colour apart from the buttons that change it, in the order field, opacity, Choose, Reset. The field is a `QLineEdit` drawn by the window's `inputStyleSheet()` like any other: it shows the code and takes one typed as `#RGB` or `#RRGGBB`, with or without the `#`, over a swatch painted at its leading edge - the checkerboard under it where the colour is see-through - with the text held clear of it by `setTextMargins()`. Return or leaving the field takes the code; Escape, or a code that is not a whole colour, puts the colour back; Return and Escape go on to the dialog only when nothing was typed. A typed code keeps the colour's alpha. `setDefaultWord()` ("Automatic", or the code of the colour the item is drawn with where that is one fixed colour, as the room border's is the map's) is the placeholder an item with no colour of its own shows, its swatch the colour it is drawn with, and makes an emptied field go back to the default; without a word an emptied field is put back. `clear()` is a selection that does not agree: no code, word or swatch. `opacityBox()` is the spin box for a colour that may be see-through (0 to 100, `%`, applied on Return, on leaving it and on each arrow step), laid out right after the field and kept in step with it, and fitted by `fitNumberBoxes()`. `colourEntered` (a typed code), `opacityEntered` (a new opacity, with the field's colour at it) and `defaultEntered` are wired to the same slots the colours window and Reset use, except where one row stands for items that differ in colour: the room properties give each room the opacity alone, with its own colour, until a colour is decided for them all. A dialog with instant apply takes the field into its snapshot once the profile holds the colour, or the field reads as an edit waiting to be applied and the dialog stops re-reading its settings. Choose (`control-choose-colour.svg`, Lucide swatch-book) opens the colours window, and so does a click on the swatch once `setChooseButton()` names the row's Choose: the swatch then presses that button, so it does whatever the button does and nothing while it is unavailable, and under the pointer it shows a pointing hand, a ring in `accent` in the inset round it and Choose's tooltip; Reset (`control-reset.svg`, rotate-ccw) is there only where the item has a default and is disabled with nothing to reset. Both are icon-only, square at the row's height, their words in the tooltip and the accessible name, and re-inked and re-sized on every restyle. The row is a field's height, `inputHeight()` of its window, so it meets the fields and lists beside it wherever it stands. A window that is not styled by the design gives the row widget `inputStyleSheet()` and `buttonStyleSheet()` scoped to it. The colour wells (`mTEXT_ON_BG_STYLESHEET`) are the older recipe, one target that shows a value and acts; the script editor still has them |
| Spin boxes holding one kind of number, one above the other | `fitNumberBoxes(boxes)` | One fixed size for the group, a field's height, measured from the widest value any of them can hold with its suffix; every value right-aligned with an inset from the trailing edge that puts that widest value in the middle, so the `%` signs stand in a line and "100%" is centred. Kept up on polish, style and font changes. The opacity boxes and the Player room marker's two Diameter boxes |
| Colours seen in use | `uiDesign::ConsoleColourPreview` / `MapColourPreview` | Display-only self-painting widgets beside the sixteen console colours: game text in the profile's display font over any picture a script set behind the main console, or a small map, read from the Host at every paint, framed by the `border` hairline at `scmRadiusInput`. Policy (Expanding, Ignored), so the row beside them sets the height and they never add to it; the owner calls `update()` on every colour change and hides them below a useful width rather than letting them wrap |
| A table | `tableStyleSheet(viewSelector, tokens)` | The field's surface, hairline and corner, the header in `mutedText` at the caption step over a separator, with a separator between headings, the chosen row in `accentSoft` behind `accentText`, and the shared chevron at the trailing end of a sorted heading, up for ascending. Turn the grid, striped rows and `setHighlightSections()` off in code. A path column: `Qt::ElideMiddle`, word wrap off, stretched; the horizontal bar off |
| Check mark on a row of a view | `itemCheckMarkStyleSheet(viewSelector, tokens)` | The very mark `choiceStyleSheet()` draws, written for a view's `::indicator` instead - same size, same field fill, same hairline, same accent once it is set, same tick and same dash for a part-checked row. Apart only because a view's indicator is a sub-control of the view rather than of a control on a form; a ticked row and a ticked option must not come to look like two different acts. `viewSelector` is that view's own selector |
| The arrow that folds a group of a tree away | `treeBranchStyleSheet(viewSelector, tokens, surface)` | For a tree keeping its own indentation and branch column, where the editor's item trees give both up to `EditorTreeDelegate`: the design's chevrons in `mutedText`, right while closed and down while open, and no picture at all on a row with nothing inside it. The column is held to the view's surface rather than washed with the row - a tree draws one square branch cell per level of indentation, so a wash carried through them reads as a block glued to the leading edge of the rounded pill rather than as part of it, and the chosen row is filled across the whole of its width by the palette's highlight before a branch is drawn, so a rule painting nothing there leaves that band on show. Empty where the chevrons could not be cached |
| Rows of a list or a tree | `itemRowStyleSheet(viewSelector, tokens, surface, rowGutter)` | The view on its own surface with no frame and no platform focus outline, every row cut to `scmRadiusPanel`, washed in `hoverSoft` under the pointer and filled with `blend(surface, accent, scmAccentWashStrength)` and inked `accentText` while chosen. The `border-left` it writes is the gutter the accent bar stands in - transparent on every row, coloured only where the focus frame takes its place, and given back out of the row's leading padding, so what a delegate draws at the leading edge stays where it was. The bar itself is `paintAccentBar()` in that view's delegate, which cuts it to the pill's own corner rather than to the arc a `border-left` is bent into. The row the keyboard is on takes the focus frame, border and padding keeping their width, once `showRowFocusFromKeyboard(view)` has been called where the view is built: from Tab, a shortcut or a key pressed in the view, never left behind by a click; code handing the view the keyboard after a shortcut passes `Qt::ShortcutFocusReason`. `viewSelector` is `QTreeWidget` for the editor's trees, `QTreeWidget#treeWidget_exportSelection` for the package exporter's and `QListWidget#packageList` for the package manager's list; `surface` is the pane in all three |
| A toolbar too narrow for its buttons | `ToolBarOverflow::restyle(pBar, tokens)` (`src/ToolBarOverflow.h`) | Turns Qt's overflow button into a chevron and "3 more". Call it from every restyle of the bar's window; the first call sets it up, and the rest follows the bar by itself. Never a `qt_toolbar_ext_button` rule of a window's own |
| Toolbar or sidebar glyphs | `tintedIcon(glyph, tokens)` / `restyleActionGlyphs(ActionGlyph ledger, tokens)` | Re-run on every appearance change |
| A glyph in its old picture's colour | `ActionGlyph::identity` (`scmIdentity_*`) + `restyleToolBarGlyphs(ledger, tokens, coloured)` on a bar, `restyleMenuGlyphs(ledger, tokens, coloured, MenuDrawnBy)` in a menu, where `MenuDrawnBy` says who draws it - `NativeMenuBar` while `QMenuBar::isNativeMenuBar()`, `ScriptSheet` while a script's sheet names `QMenu`, `BaseStyle` otherwise (its row under the pointer is the `QMenu` class palette's `Highlight`, so the glyph there takes the words' `HighlightedText`, walked to `scmQuietMinimumRatio`, or stays as at rest under a script's sheet; on a `BaseStyle` menu, which draws the icon in the tick's place, a switched-on entry's `On` pictures carry a 1px outline at the glyph's own raster - `accent` over `accentWash` at rest, the row's ink under the pointer, `disabledText` unavailable - with the glyph drawn smaller inside it by `glyphInsideOutline()` (`scmOutlinedGlyphScale`), a menu pixel clear of it at 16px, which a native bar and a script's sheet, drawing a mark of their own, never get; such an entry carries `scmProp_outlinedMenuGlyph`, and `MudletProxyStyle` hands Fusion and the Windows styles its row as one that is not checkable, holding only those pictures, so they sink no panel behind it, as the outline reads under 3:1 against that panel), or `identityIcon()` | The default, app-wide, on the main toolbar and in the script editor; "Grayscale icons" on the Experiments card turns it off, kept in `Mudlet.ini` as `greyscaleIcons`. Line from `identityInk()`, wash from `glyphFillPixmap()`; a glyph whose lines leave its middle open ships a `<name>-fill.svg`, and one with dots of paint a `<name>-dots.svg`. On macOS 27 the native menu bar hides a menu entry's picture unless the app asks for it; `setMacMenuImagesAlwaysVisible()` (`src/MacMenuImageVisibility.h`) asks when "Show icons on menus" is set to "Always". See `docs/design-language.md` section 2 |
| A word in a box (chip) | `uiDesign::ChipRow` / `Chip` (`src/ChipRow.h`), `chipFont()` | `scmRadiusChip` |
| A heading over a section of a form | `sectionHeadingInk(tokens, surface)` | `TypeStep::Caption`, bold, capitals drawn by the font (`QFont::AllUppercase`, letter spacing 106%) so translations keep their words; the ink is `scmHeadingHue` walked to `scmTextMinimumRatio` on the surface it stands on. Space above it sets the section apart, never a hairline under it. Configure room's three headings. See `docs/design-language.md` "Section headings" |
| Segmented two-way control | Editor's `QRadioButton[editorSegment]` rules | Read before adding a third |
| A row of "word field word" | `buildControlSentenceRow(row, sentence, controls)` | Placeholders reorder per language |
| Grip dots on a draggable thing | `gripGlyphFile(colour, alongTheBar)` | Background image, not `image:` (it stretches) |
| Focus ring for a deep link | `spotlightStyleSheet(accent, strength)` | |
| A placeholder in a field drawn in the profile's input colours | `setReadablePlaceholder(palette)` | Halfway from Base to Text, walked to `scmQuietMinimumRatio`; the command line, the password box and script text boxes. Call it on the palette after Base and Text are set |
| A link in rich text | `withLinkColour(richText, colour)` and keep the raw text in a property | A label bakes link colour at `setText` time |
| Instant apply and dirty tracking | `SettingsSnapshot`, `controlValue()`, `beingTypedInto()` | See `docs/design-language.md` section 5 |
| Search over a widget tree | `collectSearchText()`, `foldForSearch()`, `setSearchMatch()` | Section 4 |

## Which surfaces are in

Adopted (styled through `uiDesign`, guarded by the tests below):

- Settings dialog `dlgProfilePreferences` (shell, sidebar, cards, fields, marks, buttons, search); the
  Player room marker card's two ring colours are colour rows (`ColourValue` with its opacity box
  and a Choose button, no Reset), each followed by its "Diameter" label and stepper after `scmFieldPairGap`,
  the two Diameter boxes and the two opacities each one group of `fitNumberBoxes()`. The Main display's
  Colors card and the Mapper's Map colors card are colour rows throughout, no Reset beside any
  (the card's "Reset all colors to default" stays, on the Main display's card showing "Reset all colors and remove
  the background image" while a script has put a picture behind the main display): the card's own colours a label and a row to a pair
  in `PairGridLayout` - the Main display's read across, two pairs to a row and one to a row in the same
  order, each column as wide as its own rows on any window width (`setControlsKeepTheirWidth(true)`; a footer wider than its pair widens the row column, not the label column), so the leading
  one keeps no room for Background's opacity box; the map's read down (`ReadingOrder::DownColumns`), a leading column holding the five see-through
  colours (`setLeadingPairs(5)`) so their opacity boxes stand in one, and a trailing one of three, side by
  side or the trailing column under the leading one whole, never taking turns. Two to a row or one is decided by
  `arrangeColourCards()` from the width the page gives the card, used as it is: the page's
  `keepRoomForVerticalScrollBar()` already keeps the scroll bar's room whether it shows or not, so taking
  it off again drops a row to one pair. Plus `scmColourArrangementHysteresis` (4px) before an arrangement is
  taken up, and handed to the grid through `setPairsPerRow()`, so the same window always shows the same
  arrangement; under the divider the sixteen console colours as a table,
  "Normal" and "Light" over two columns and the eight names down the side once each (the light twins'
  own labels hidden, their names in the fields' and buttons' accessible names); and beside the table the
  preview, `ConsoleColourPreview` or `MapColourPreview`, hidden below 200px by the same decision. The rest of the Main
  display (`reflowMainDisplayCards()`) keeps each field as wide as what it holds and beside its label on any
  window width: font and scrollback rows flow, the border boxes are a `PairGridLayout` with
  `setControlsKeepTheirWidth(true)`, the wrapping boxes and the display options' fields a grid column each,
  with an empty stretching column after them; never let a field take a card's spare width
- Room properties `dlgRoomProperties` ("Configure room") - two tabs on the tab recipe, Room and
  Script data, with no pane inset so the pages' words start on the first tab's, the window as
  tall as the Room tab needs on both. The Room tab is three sections under bold
  capital headings in `sectionHeadingInk()`, set apart by space rather than a hairline: the room
  itself (its ID, or the count and IDs of several), with name, area and "Room hash"; "On the map",
  the room colour as a read-only colour row showing the map's colour number, the symbol
  field beside the symbol's colour row, the border's row and the border width beside "Hide on the
  map", the boxes sharing one width so they stand in a column, and beside those four rows, behind a
  1px hairline as tall as they are, a column of its own holding "Preview" on the Room color row's
  line over the 48px tile, midway between the hairline and the window's edge; and "Pathfinding".
  Name, area, hash and the Pathfinding rows run across under and over that column. The Script data tab is a table
  of every key scripts keep, `description` included, sized to its rows, over a value box that shows
  and edits the chosen value whole - a compact JSON list or table indented and saved back in the
  shape it was stored in. One sheet on `roomPropertiesShell`; OK is the primary button. See
  `docs/design-language.md` section 3
- Script editor `dlgTriggerEditor` (toolbar, sidebar, trees via `EditorTreeDelegate` /
  `VariableTreeDelegate` - the Folders view's tree included, see `docs/design-language.md`
  "One sidebar for both windows" - seven forms, pattern rows, options strip, chips, code heading, notice).
  A package's top folder carries `RowMark::Package` - the package manager's own glyph - so it
  reads as the package rather than as a folder somebody made. The find bar over the code
  (`dlgSourceEditorFindArea`, `editorFindBar`) sets its own sheet: a card in the pane's trailing
  bottom corner, never wider than the pane shows, its two fields on the input recipe and its five
  buttons (previous, next, Replace, Replace all, close) glyphs alone through `iconButtonStyleSheet()`,
  Return pressing a focused one and a click leaving the keyboard where it was, in the code or a field. Replace all is
  one undo step and says how many it replaced on the status bar for two seconds. It is styled when it is made and again from the editor's
  `applyEditorShellStyle()`, which runs on the window's StyleChange and PaletteChange, so it follows
  a system theme switch too; it cannot restyle on its own StyleChange, which setting its sheet sends
  it. Its words are set again on LanguageChange; guarded by `EditorFindBarTest`
- The editor's notice `dlgSystemMessageArea`, which draws itself from `noticeStyleSheet()` and
  `applyNoticeGlyph()` on every appearance change - its own frame, its own three glyphs - rather
  than being written to by the window holding it; the editor keeps only the cross that dismisses it
- About dialog `dlgAboutDialog` (`AboutLinkButton`, `AboutSupporterBanner`)
- Connection dialog `dlgConnectionProfiles` - full `uiDesign` three-tone depth (`page` window and
  inspector column, `pane` left profile column via `scmProp_paneTone`, `card` inspector panels /
  Quick Connect bar / filter chips, `field` list well and inputs) split by a resizable
  `uiDesign::GripSplitter` (`connectionSplitter`, sizes saved under `connectionDialogGeometry` /
  `connectionDialogSplitterState`). `gamesTabBar` ("My profiles (N)" / "Discover games (M)") on the
  tab recipe above `connectionListControls` (live search bar with `/` and `Ctrl+F` focus, per-tab
  natural sort selector, 3-way view density switcher for List / Compact / Visual Cards persisted per
  tab, pinned/open/server-grouping/tag quick filters, and locale-prioritized Discover catalog facets).
  `ProfileChipDelegate` paints font-metric-sized structured 2-line rows, compact single-line rows,
  or responsive 1–3 column cards using `itemRowStyleSheet()` + `paintAccentBar()`, curated 12-hue
  WCAG AA muted monogram badges, and aspect-safe center-cropped hairline-framed banner thumbnails.
  The right pane is a single-scroll inspector (`connectionInspectorScroll`) replacing the legacy
  two-tab split (kept hidden): full-width banner header with recency/pin/archive actions, clean
  `connectionNewProfileBanner` draft creation sheet with optional settings template, unified
  `connectionCardCredentials` with `connectionKeychainBadge` and zero-shift `connectionInlineError`
  captions (`retainSizeWhenHidden`, ink walked from `errorInk()` against `card`), personal tags via
  `uiDesign::ChipRow` (`connectionTagsCard`), collapsible `connectionStartupDisclosure` (`disclosureButtonStyleSheet()`),
  read-only `connectionAboutGameCard`, and separate `connectionPersonalNotesCard`. Inline Quick Connect
  footer (`connectionQuickConnectBar`) parses `host:port`, `host port`, `[ipv6]:port`, and
  `telnet://`/`telnets://`/`tls://`/`ssl://` URIs; `profileAdminArea` carries `Remove`, `Copy`, `New`,
  and a visible `Import .zip` button (`connectionImportButton`), plus dashed-accent drag-drop highlight
  and a full desktop-grade row context menu (including secret-free `.zip` export and Open profile folder).
  All containers are audited in both appearances by `ReadabilityAuditTest`, `ConnectionDialogStyleTest`,
  and `ConnectionDialogBadgesAndArtworkTest`
- Notepad `dlgNotepad` - the strip of notes on the tab recipe with its + at the far end of the
  line, the notes as fields, the find bar, and the bottom toolbar with the seam on its top,
  carrying the send strip in its three readings (reach, sending, no prefix)
- Package manager `dlgPackageManager` - the three views on the tab recipe across the list
  column, the search field with its glyph inside it, the list's rows through `PackageItemDelegate` on the shared row
  recipe, the notice under it, the buttons of both columns, the details head at the type scale
  and the package's notes as a field. The two columns hang in a `uiDesign::GripSplitter`
  (`packagesSplitter`) rather than in a fixed row, neither pane collapsible, its sizes saved in
  `closeEvent()` under `packageManagerSplitterState` and put back on the first `showEvent()` -
  not in the constructor, since cocoa drops the geometry handed to a native window made before
  it is shown - so the hairline down the list column's trailing edge is gone and the handle's
  own seam is what parts the two. At the head of the details column the version stands beside
  the name rather than on the caption line under it, as the bare number at the window's body
  font, on the name's baseline and inked
  `readableOn(page, stateColor(scmStateHue_ok, darkPage), text, scmTextMinimumRatio)` - the same
  blue a running item's dot in the editor's trees is filled in. Every row in the list says the
  same thing about the package it stands for: the version right-aligned on the name's own line,
  flush with the row's trailing padding, at the caption step and in that same blue - walked
  against the pane for a plain row and against the chosen row's accent wash for the chosen one.
  Install, Update and Remove say the bare word for one chosen row and "%n packages" for more.
  The list also carries a
  right-click menu built at the moment it is needed - `menuStyleSheet()` and
  `letPopupsTakeTheFieldsCorner()` from the code that builds it - holding the acts of the view
  being looked at and nothing else: `packagesMenuRemove` in the Installed view,
  `packagesMenuInstall` in Explore and Updates.
  The window is dragged down to what the two columns need and no further - the `.ui` file's
  900x600 pin is cleared in `buildShell()`, and no label at the head of the details column is
  left with its own words as a floor. The action row gives way at a measured breakpoint instead
  of holding the window open: below the width the row needs with every button worded -
  measured from the sizeHints of the buttons the current view and selection show, the gaps and
  the margins, taken again wherever those words change - `pushButton_website` and
  `pushButton_report` drop to their glyphs alone, keeping their words in their accessible names
  and their tooltips, and take them back one gap's worth above that same width, so a drag
  across the line settles. Each is given the floor of its own icon-only sizeHint, measured on
  every pass of the style, or the layout would never squeeze the row far enough to reach the
  breakpoint
- Package exporter `dlgPackageExporter` - the package manager's sibling, and the same shape: a
  row across the top carrying the clear button at its leading edge and the installed-package picker at its trailing one, then
  two columns in a `uiDesign::GripSplitter` (`exporterSplitter`, sizes under
  `packageExporterSplitterState`, restored on the first `showEvent()`) - the tree of things to
  export on the pane, the package's details on the page - over a foot carrying where it saves
  to, the shared notice and the buttons. The `.ui` file's vertical fold is gone:
  `pushButton_openInfos` and the two splitters it opened are hidden with their contents pulled
  out, so a package is no longer exported with no author, no summary and no version because
  nobody pressed a button. The tree's rows are `itemRowStyleSheet()` on the pane with
  `itemCheckMarkStyleSheet()` for the tick, `treeBranchStyleSheet()` for the chevron and
  `ExporterTreeDelegate` for the accent bar; the six top-level rows carry the editor's own unit
  glyphs and every folder under them the folder one, re-inked by a walk of the tree under a
  `QSignalBlocker` - `itemChanged` fires for a picture as well as for a tick, and the slot it is
  wired to hands a row's tick down to its children. A folder's box says what is ticked inside it:
  the dash while anything under it is ticked, a full tick only when the folder itself was ticked. A
  folder at the root of a unit carrying the package's own name - typed on the form or chosen in the
  picker - stands for its contents, and is never written into the file or counted, since install
  makes that folder again. The heading over the tree keeps the words
  the group box was titled with and the count moves to a chip beside it
  (`exporterSelectionCount`, `exporterCountEmpty`), while that box is still titled with the
  count, since the dialog's own test reads it there. The packages this one needs are a
  `uiDesign::ChipRow` over the hidden `comboBox_dependencies` the export actually writes into,
  and the files it ships are a drop zone - the one control on the form drawn with a dashed
  hairline rather than by the input recipe, written in that column's sheet together with its dashed focus frame.
  `fitAssetsList()` gives that zone every file plus one empty line and takes the room off the
  description above it, keeping four lines of description and letting the zone scroll once it is
  down to those, never shorter than two lines. The
  result is said in a `dlgSystemMessageArea` (`exporterNotice`) rather than in a colour baked
  into `infoLabel`, which is hidden and still written to as plain html for the two tests that
  read it. The package is named in `lineEdit_packageName`, which is the first field of the
  details column under the `exporterNameLabel` caption at the ordinary field height, so every
  field the reader fills in is in one place. Export is the one `scmProp_primaryButton` on the
  window. `exporterStartOverButton` stands before the picker on the top row, reads "Clear all
  fields and selections" and puts the form back to how the window opened - always on show and
  disabled while there is nothing on it to clear; the picker's first entry does the same act,
  and both ask first when words were typed by hand
- Module manager `dlgModuleManager` - one shell (`modulesShell`) on the page tone carrying the
  buttons with glyphs (Install and Uninstall the package manager's, Module Help the About
  dialog's docs), the table through `tableStyleSheet()` with its ticks and scroll bars, the
  explanation as `mutedText` without its sunken box, and import failures in the shared notice
  (`modulesNotice`) until dismissed. The table opens in load order, sorts by any heading without
  regard to case, and keeps Module Location in view; guarded by `ModuleManagerShellTest` and
  `ModuleManagerListingTest`
- Profile tab strip `TTabBar` (main window and detached windows) - the tab recipe's look painted by
  its own style from the shared constants, on the page the bar paints behind itself (the main
  window is see-through on macOS; none while any script's sheet is on the bar or the
  application, whose background shows instead): tabs sharing the bar's whole width in equal parts through
  `tabSizeHint()` with `expanding` off, in multi-view each as wide as its console
  (`setColumnWidths()` from `mudlet::updateProfileTabColumns()`), indicator and word centred
  between the tab's leading edge and its cross, on a hairline across the whole window, the chosen
  one `accentText` at the chosen weight on the accent underline, a
  profile with new output bold (game) or italic (local) and in `text` rather than `mutedText`,
  every tab measured bold so neither a mark nor the choice moves the strip; cross and connection
  indicator painted from the tokens, the indicator walked against the page; the cross's button a
  square as tall as the tab at its trailing end, its hover and pressed wash (`hoverWash`,
  `accentWash`, the toolbar's fills and radius) a square `scmTabCloseWashInset` clear of the line
  over the bar and of the hairline, the same rows in every state; no stylesheet of its own, so a
  profile's Lua sheet keeps the last word (Qt's `expanding`, no page, no hairline, a cross made
  before the sheet back at `scmTabCloseBoxSize`); guarded by
  `ProfileTabBarStyleTest`, `ProfileTabWidthTest` and `MainToolBarStyleTest`
- Main window toolbar, the replay bar beside it and every detached window's toolbar
  (`mudlet.cpp`, `TDetachedWindow.cpp`) - the flat bar recipe through
  `mudlet::toolBarShellStyleSheet()`, `uiDesign::ToolBarOverflow` on Qt's overflow button, the split halves on
  every button whose popup mode says it has one (`QToolButton[popupMode="1"]` - Connect,
  Sound, Packages and an addon's command button), a checked action lit in the accent's wash
  rather than sunk, and the profile's own Lua sheet appended after the design's on the same
  widget; guarded by `MainToolBarStyleTest`. While an update waits, About is `aboutUpdateButton`:
  the Lucide "!" in a circle and the word "Update", both in `scmStateHue_update` walked to
  `scmTextMinimumRatio`, with no menu arrow; guarded by `AboutMenuReleaseNoticeTest`
- Area properties `dlgAreaProperties` - opened from the mapper's Configure Areas: a form choosing
  the area's parent area, through `inputStyleSheet()` and
  `buttonStyleSheet()` scoped to `areaPropertiesShell`, OK as the primary button; built in
  code, with no `.ui` file to shell. The Configure Areas dialog it is opened from is still
  platform drawn
- Debug filter bar `TDebugFilterBar`
- The console's foot `TConsole` (main window, user windows and miniconsoles with a command
  line) - one 1px seam along its top mixed from the profile's command-line colours at
  `scmConsoleFootSeamStrength`, no frame on the input; guarded by `ConsoleFootSeamTest`. In the
  main window the search field, its buttons and the four switches stand on the input line in
  tokens mixed from the profile's two input line colours (`applyFootStyle()` in
  `TConsoleFootStyle.cpp`): the input recipe, `iconButtonStyleSheet()` with its `:checked` wash, a
  Match case switch in the field, the stop sign grey at rest and in `scmIdentity_delete` only
  while it is on. The debug console's find
  bar takes the same recipes in the application's tokens. A script's sheet naming `QToolButton`
  or `QLineEdit`, on the application or above the sheet's target, takes those controls
  (`uiDesign::scriptSheetTakes()`); `applyFootStyle()` runs again after `setAppStyleSheet()`
  and `setProfileStyleSheet()`. The search field narrows to a floor before the window's least
  width grows, its clear cross shows and takes room only while there is text and the field is
  wide enough for it beside four typed characters, and the latency
  readout keeps one width connected or not; guarded by
  `ConsoleFootDesignTest`.
  While a script has the input line placed the foot is hidden, and Find moves the search field
  and its buttons into `consoleFindBar`, a card over the text with the foot's recipes and tokens
  on a sheet of its own; guarded by `MainCommandLinePlacementTest`

Not yet adopted (platform or Fusion drawn; a new feature there still uses the recipes above
for anything it adds, and adoption is one window per pull request):

- Main window body: dock title bars
- Mapper dock `dlgMapper` and its map controls; `dlgRoomExits`, `dlgMapLabel`, and the room colour
  list `dlgRoomProperties` opens
  (whose three colours are already `uiDesign::AlphaColourWell`s, guarded by `MapLabelColourWellTest`)
- Composer `dlgComposer`, IRC `dlgIRC`
- Colour trigger picker `dlgColorTrigger`, UI tour
- User-made toolbars `TToolBar` / `TEasyButtonBar` (profile-owned look, mostly out of scope)

## Mocking it up first

Propose a window or a form as one hand-written HTML page published with the Artifact tool,
not as a multi-artboard design canvas (the `design` skill). The reader wants every variant on
one page behind its own controls - a shell switch, a light/dark toggle, a size picker - and
working interaction where the proposal is about interaction (a chip row, a key-capture
field), rather than screens laid out side by side to scroll around.

- Compute both appearances from a JavaScript transcription of `themeTokens()` run against
  the app's real palettes (`DarkTheme.cpp` and a Fusion light palette), so the tones on the
  page are the tones the app will derive; do not pick colours by eye.
- Draw glyphs from the same Lucide SVGs the app ships, at the token stroke width.
- One page per round; a later round is a new page, so decisions stay attached to what was
  looked at.

## Bringing a surface in: the checklist

1. Screenshot it first, both appearances, with the harness recipe under "Seeing the result".
2. Build the shell at runtime over the existing `.ui` (rule 9). Name every new widget with
   the window's prefix; put `markAsShellSurface()` on scaffolding a profile stylesheet must not
   paint. Moving widgets into new layouts leaves Tab in the `.ui` file's creation order, so
   chain the new layouts with `collectFocusableInLayoutOrder()` and `setTabOrder()`.
3. In one `apply<Window>ShellStyle()` compose the sheet from the recipes: page/pane surfaces,
   `cardStyleSheet` if it has cards, `inputStyleSheet` / `choiceStyleSheet` /
   `buttonStyleSheet` scoped to the content container, `scrollBarStyleSheet` per scroll area
   and `scrollBarGapStyleSheet` where a bar meets cards, glyph ledgers through
   `restyleActionGlyphs`. Set it on the shell widget, never on the dialog: `mudlet` assigns
   the profile's Lua stylesheet to dialogs on show.
4. Re-run that function on `mudlet::signal_appearanceChanged` and on font or language change.
5. Add the window's files to `scannedFiles()` in `test/DesignColourLiteralTest.cpp` and the
   window to the walk in `test/functional_tests/ReadabilityAuditTest.cpp`. A surface in
   neither list is a surface nothing checks.
6. Add a shell test to the right grouped binary (`*_GROUP_TEST_SOURCES` in
   `test/functional_tests/CMakeLists.txt`), reaching widgets by object name. Prove it fails
   without the change.
7. Document the window's names and properties in `docs/design-language.md` section 3, and its
   adoption in this file's roster.

## Seeing the result

Nothing about a stylesheet can be judged from the source. Grab the window:

- The functional tests link `mudlet_app` and `mudlet_core` statically; a **standalone** test
  binary drops the `mudlet.qrc` resources, so call `Q_INIT_RESOURCE(mudlet)` first or every SVG
  glyph comes back null and every combo box falls back to the platform's drawing. The grouped
  binaries init resources in `GroupedTestMain.cpp`.
- Build the dialog the way the app does (`ReadabilityAuditTest::initTestCase()` is the
  template: XDG dirs, `TelnetServerStub`, `TestProfile::create`, then the dialog), `show()`
  it, switch appearance through the settings dialog's `comboBox_appearance` (the path that
  restyles every open window), then `pWindow->grab().toImage().save(...)`.
- Run on the real platform, not `QT_QPA_PLATFORM=offscreen`, when the question is how a
  control looks: both appearances are drawn on Fusion on macOS and Windows (`DarkTheme` for
  dark, a plain `MudletProxyStyle` for light) but with the platform's fonts and palette, which
  offscreen lacks; Linux keeps the desktop's own style for light, and every platform keeps one
  chosen with `-style` or `QT_STYLE_OVERRIDE`.
- Sample pixels rather than trusting your eye for a contrast claim; the audit tests show how.

## Guards to keep green

`DesignColourLiteralTest`, `ReadabilityAuditTest`, `EditorChromeInkTest`, `EditorSurfaceToneTest`,
`SettingsAppearanceTest`, `SettingsShellNavigationTest`, `UnderlinedTabStripTest` for the tab
recipe, `FocusFrameContrastTest` for the focus colour and the focus frame's width and stillness,
and the shell test of whichever window you touched. When a stylesheet builder is
refactored, diff the generated sheets before and after in both appearances. The harness for that is not kept in the tree: it was a functional test that
opened the settings dialog and the editor and wrote every generated stylesheet to the file named
by `MUDLET_STYLESHEET_DUMP`, so two trees could be compared byte for byte. Rewrite it from that description, wire it in by
hand, then remove it again - see "Verifying a stylesheet extraction" in `docs/design-language.md`.
