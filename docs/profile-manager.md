# Profile Manager & Startup Screen Guide

Mudlet's Profile Manager (`Alt+C`) and empty main window provide faster game discovery, character/alt management, profile filtering, and one-click backups.

## Empty main window

When zero profiles are open, the main window displays a themed welcome card with:

- **Open Profile Manager** (`Alt+C`) and **Quick Connect** (opens Profile Manager focused directly on the Quick Connect strip).
- **Continue playing:** Up to 4 recently played saved profiles with monogram or custom icons and relative timestamps for one-click launch.

## Profile Manager (`My profiles` & `Featured Games`)

### Views, sorting, and tabs

- Switch tabs with **`Ctrl+1`** (`My profiles`) and **`Ctrl+2`** (`Featured Games`, showing Mudlet's shipped showcase games only).
- Choose **List**, **Compact**, or **Cards** density per tab; sort by **Last played** or natural **Name (A–Z)** (`QCollator`); pin favorites to the top; or enable **Group by server** to group multi-character alts by normalized host.

### Smart quick-filter chips & live status

- Filter saved profiles with the search box or wrapping quick-filter chips: **Has notes**, **Saved password**, **This week**, auto-surfaced **#tag** chips, and **Featured Games** language/genre/TLS/GUI facets. Press **`Esc`** to clear active filters.
- Toggle **Live status** (opt-in) to run a sequential background TCP/TLS probe queue with a 5-minute cache and display themed latency pills (`● 42ms` / `○ Offline`) across List, Compact, and Cards views.

### Single-scroll inspector, alts, notes, and backups

- **Quick Connect strip:** Paste `host:port`, `host port`, `telnet://`, or `telnets://` endpoints directly to connect or save.
- **Check server:** Run an on-demand TCP/TLS reachability and latency check right next to the port field.
- **Personal notes links:** URLs in **Personal notes** automatically surface as clickable link buttons below the notes box.
- **Add character / alt:** Available in the inspector **`More ▾`** menu (for both saved and Featured Games entries) to clone host/port/settings for a new character without copying passwords.
- **Backup snapshots & restore:** Use **`More ▾` → Save backup snapshot** (or right-click a profile) to write a timestamped `.zip` snapshot (excluding secrets) under `<mudlet>/profile-backups/`, and **Restore snapshot…** to pick a saved snapshot to restore.
- **Archive / Hide & `.zip` import:** Archive saved profiles or hide catalog games non-destructively with Undo, or drag a `.zip` archive onto Profile Manager to import.
