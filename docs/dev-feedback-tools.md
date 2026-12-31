# In-App Dev Chat, Visual Annotation Overlay, and UI MCP Tools

Mudlet includes an optional developer workflow for visually annotating UI issues, inspecting live Qt widgets, comparing before/after renders across Dark and Light themes, and collaborating with local AI tools over MCP.

## CMake build gate

Controlled by the optional module `-DWITH_DEV_FEEDBACK_TOOLS` (`USE_DEV_FEEDBACK_TOOLS`, compile macro `INCLUDE_DEV_FEEDBACK_TOOLS`), enabled by default on desktop GUI builds:

```bash
cmake --preset linux-debug-nosan -DWITH_DEV_FEEDBACK_TOOLS=OFF
```

Disabling it excludes `DevFeedbackTools.h/.cpp` and all `mudlet` / `TCommandPalette` hooks cleanly.

## Visual Annotation Overlay (`Ctrl+Shift+A`)

Launch from any window via **`Ctrl+Shift+A`**, the floating/dockable **Annotate / Dev Chat** pill (drag onto the Main Toolbar to dock), or the Command Palette:

| Shortcut | Tool | Behavior |
| --- | --- | --- |
| `1` | **Pen** | Freehand ink stroke |
| `2` | **Box** | Numbered highlight rectangle |
| `3` | **Arrow** | Numbered directional arrow |
| `4` | **Pin** | Numbered callout pin with inline text label (`Enter` saves, `Esc` keeps the pin) |
| `5` | **Select** | Click to outline a Qt widget; hover (or `Ctrl+Hover` in any tool) to view the live **Property / QSS / C++ source HUD** (`objectName`, `geom`, `sizeHint`, `styleClass`, `effectiveStyleSheet`, `src/...:line`) |
| `T` | **Label shape** | Attach or edit an inline label on the last drawn shape (or click any numbered badge) |
| `Ctrl+Z` | **Undo** | Undo last shape |
| `Enter` / **Attach to Chat** | **Capture** | Saves clean + annotated PNGs and redacted widget metadata and stages them into Dev Chat |

Password fields (`QLineEdit::Password`) are always redacted as `[redacted]` in widget dumps and HUDs.

## Dev Chat Studio (`Ctrl+Shift+D`)

- **Launcher Pill on Startup:** Controlled by `devFeedbackShowPillOnStartup` in `Mudlet.ini` (default `true`; can also be disabled for one run via `MUDLET_DISABLE_DEV_PILL=1`). Toggle it anytime from **Dev Chat → `Options ▾` → Show Annotate / Dev Chat pill on startup**, by **right-clicking the pill → Hide pill (don't show on startup)**, or via **Command Palette (`Ctrl+K`) → Hide/Show Annotate / Dev Chat Pill on Startup**. `Ctrl+Shift+A` and `Ctrl+Shift+D` stay active even when the pill is hidden.
- **Named Session Threads:** Switch, create (`+ New`), rename, or archive threads stored atomically in `chat.json` (schema v2 with automatic v1 migration).
- **Capture Actions:**
  - **Annotate Window (`Ctrl+Shift+A`):** Draw shapes, inline labels, and widget selections before staging.
  - **Snap:** One-click clean screenshot + widget dump straight into the composer (hides the Dev pill automatically).
  - **Dark+Light:** Captures the target window in both Dark and Light appearances side by side and runs an inline WCAG `4.5:1` contrast audit.
- **4-Mode Before / After Compare:** Click **Compare** on any message with a screenshot to inspect **Side-by-side**, **Toggle**, draggable **Wipe** curtain, or highlighted **Pixel diff** (with changed-pixel percentage).
- **Local Iteration Safety Loop:** When the workspace has modified files, Dev Chat surfaces **Rebuild & Relaunch**, **Test** (targeted CMake/CTest plan), **View diff**, **Commit…** (auto-adds `Assisted-by`, never fabricates `Signed-off-by`), and **Revert** — plus one-click **Apply & Verify** which chains Edit → Tests → Rebuild & Relaunch and auto-opens Before/After Compare via `MUDLET_AUTO_COMPARE_MSG`.

## Multimodal MCP Tools

When Mudlet's built-in MCP server is enabled (`TMCPServer`), `DevFeedbackController` registers 6 tools over `registerToolProvider()`:

- `dev_chat_list` — list open/all feedback items and mark them `seen` live in Dev Chat.
- `dev_annotation_get` — return JSON metadata + base64 PNG annotated (and optional clean) screenshots.
- `dev_chat_reply` — post an assistant reply directly into Dev Chat and optionally mark items resolved.
- `ui_screenshot` — capture a live PNG of any open Mudlet window.
- `ui_inspect_widgets` — inspect live Qt widgets (`rectInWindow`, `sizeHint`, `styleClass`, `effectiveStyleSheet`, redacted passwords).
- `dev_annotations_trigger` — open the annotation overlay on a target window remotely.
