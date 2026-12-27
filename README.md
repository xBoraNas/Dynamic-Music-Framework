# Dynamic Music Framework

SKSE plugin for Skyrim Special Edition / Anniversary Edition that plays custom music during boss fights and ambient zones, with a real-time in-game menu powered by SKSE Menu Framework.

## Features
- **Boss Combat Music:** Per-boss or per-category custom tracks, configurable HP-threshold Phase 2 transitions, smooth crossfades, and optional per-category `Combat/<Category>/Boss/` pools that fall back to `Combat/<Category>/`.
- **Ambient / Zone Music:** Optional background music for **Inns**, **Cities** (automatically distinguishes city walls from exterior outskirts), **Shops**, **Dungeons**, **Towns**, and wilderness **Exploration**. Multi-track ambient playlists play each track to its full length and advance using a no-immediate-repeat shuffle bag (single tracks loop normally).
- **Combat Cursor Resume:** Ambient playback position is snapshotted when combat/boss music starts, then the same track and position resume with a fade when combat ends, instead of starting a new random track.
- **Expanded Combat Categories:** Dedicated folders for `Bosses`, `LegendaryDragons`, `Undead`, `Vampires`, `Daedra`, `Dwarven`, `Falmer`, `Ghosts`, `Spriggans`, `Creatures`, `Animals`, `Giants`, `Trolls`, `Werewolves` (including player werewolf/werebear form), `CivilWar`, `CivilWarFinale` (Ulfric, Galmar, General Tullius, Legate Rikke), and `NPCs`, all with a smart fallback chain. Giants/Trolls are split by race, and Civil War soldiers are detected via `CWImperialFaction`/`CWSonsFaction` triggers.
- **Independent Volume & Fade Controls:** Master Volume plus separate **Combat Music Volume** and **Ambient Music Volume** sliders, and separate fade duration sliders for general transitions and **Combat ↔ Ambient** switches.
- **Multi-Boss & Follower Support:** Tracks concurrent bosses and triggers music even when a follower initiates combat.
- **Smart Mod Compatibility:** Automatically pauses for map music mods (`MapMenu`), dialogue, and high-priority scene/bard audio while preventing vanilla or music overhaul tracks from overlapping. Vanilla combat/boss/battle/dragon music is re-suppressed whenever DMF combat music is active, including after closing menus or the main menu/loading screens.
- **Optional OStim Integration (Soft):** If `OStim.esp` is installed, custom music can automatically fade out/pause during OStim scenes and resume afterward (no hard dependency; toggle shown only when OStim is detected).
- **Modular JSON Presets:** Drop schema v1 preset files into `Data/SKSE/Plugins/DynamicMusicFramework/Presets/*.json` to add plugin rules, NPC overrides, and category track additions. Enable/disable each preset in the **Presets & Rules** tab (new presets default enabled); enabled presets resolve in ascending `priority` order with higher priority winning conflicts, while your own main-config overrides always win. Missing tracks are logged and skipped, malformed presets log an error and are skipped, and **Refresh Presets** rescans the folder without restarting. See `examples/presets/example_preset.json`.
- **Plugin-Wide Rules:** Assign Combat, Boss, and optional Phase 2 tracks to every enemy whose base `TESNPC` comes from a chosen plugin (with a **Boss Only** option). Rules beat category/General pools but defer to direct NPC and group overrides; the editor saves and revalidates playback immediately and flags saved rules whose plugin is not loaded without deleting them.
- **Export & Import:** Export your overrides, plugin rules, category assignments, and optionally volume/general settings to `Data/SKSE/Plugins/DynamicMusicFramework/Exports/<name>.json` (blank name uses a timestamped `dmf_backup_YYYYMMDD_HHMMSS.json`). Import in **Merge** mode (default, **Overwrite Conflicts** off) or **Replace All**, which first backs up the current config to `DynamicBossMusic.json.bak`. Imports validate JSON and `schemaVersion`, report missing audio files and unloaded plugins, and revalidate active music immediately.
- **Shared Library:** Put a track once in `Library/` and send it to any number of zones/categories (Inns, Cities, Dragons, etc.) from the **Shared Library** tab - no file duplication. Per-track **All Combat**, **All Ambient**, and **All Bosses** buttons bulk-assign to whole category sets (skipping existing assignments), while **Assign To...** opens a checklist popup with **Select All Combat**, **Select All Ambient**, **Select All**, **Clear**, and **Apply**. All changes save immediately and refresh the active pool counts.
- **Full Load-Order NPC Browser:** The **Boss & NPC Assignments** tab scans every named `TESNPC` record from the load order, excludes empty/internal Test/Dummy/FX/Template records, groups variants by the same name + race (for example `Alduin (6 variants)`), and lets you assign Phase 1/Phase 2 tracks to all variants in one click. It uses a virtualized list (`ImGuiListClipper`), search by name/EditorID/FormID (optional `0x`, leading zeros and case are normalized), relevance sorting (exact name > prefix > substring > alphabetical), `Unique NPCs Only`, `Assigned Only`, and `Plugin` filters, plus **Assign Track to All Matching (N)** batch assignment.
- **Live In-Game UI:** Two-column layout with wrapped auto-sized tooltips, per-track enable/disable checkboxes, audio preview player, shuffle toggle, and 1-click crosshair target boss overrides.
- **Alt-Tab & Menu Handling:** Automatically pauses when unfocused or inside pause menus, with volume ducking during dialogue.
- **Zero Dependencies & Native Streaming:** Powered by `miniaudio` (`.mp3`, `.wav`, `.ogg`, `.flac`) in a single standalone DLL with no extra runtime dependencies.
- **Robust scanning:** Case-insensitive extension matching and Unicode-safe path handling for track names/paths.

## Requirements
- Skyrim Special Edition (1.5.97) or Anniversary Edition (1.6.x / 1.7.x, including 1.7.104)
- [SKSE64](https://skse.silverlock.org/)
- [Address Library for SKSE Plugins](https://www.nexusmods.com/skyrimspecialedition/mods/32444)
- [SKSE Menu Framework](https://www.nexusmods.com/skyrimspecialedition/mods/120352)

## Installation
1. Install via **Mod Organizer 2** or **Vortex** (or extract the archive contents directly into your `Skyrim Special Edition\Data\` folder).
2. Place your audio files (`.mp3`, `.wav`, `.ogg`, `.flac`) into `Data/Music/DynamicMusic/`:
   - Combat: `Combat/<Category>/` (for example `Combat/General/`, `Combat/Dragons/`, `Combat/Phase2/`)
   - Optional per-category boss pool: `Combat/<Category>/Boss/` (used before `Combat/<Category>/` and falls back to it)
   - Ambient: `World/<Category>/` or the legacy `Ambient/<Category>/`
   - Shared library: `Library/` (assign tracks to zones/categories from the **Shared Library** tab; no file duplication)
   - Unique bosses: `UniqueBosses/<BossName>/` (Phase 1) and `UniqueBosses/<BossName>/Phase2/`
3. Launch Skyrim via SKSE.

> The plugin scans folders under `Data/Music/DynamicMusic` relative to the Skyrim install (MO2 VFS-safe, no canonical paths). Supported extensions are case-insensitive (`.mp3/.MP3/.wav/.WAV/.ogg/.OGG/.flac/.FLAC`). Default folders are only created when the music root itself is missing, so MO2 users do not get an empty `Overwrite` folder on every launch.

**Categories:**
- **Combat:** `General` (`GeneralBoss` alias), `Phase2`, `Bosses`, `Dragons`, `LegendaryDragons`, `Undead`, `Vampires`, `Daedra`, `Dwarven`, `Falmer`, `Ghosts`, `Spriggans`, `Creatures`, `Animals`, `Giants`, `Trolls`, `Werewolves`, `CivilWar`, `CivilWarFinale`, `NPCs` — each also supports an optional `Boss/` subfolder
- **Ambient:** `Inns`, `Cities`, `Shops`, `Dungeons`, `Towns`, `Exploration`
- **Advanced:** `Library`, `UniqueBosses/<BossName>`

## Usage
- Open the **SKSE Menu Framework** overlay → **Dynamic Music Framework** → **Settings & Audio**.
- Adjust **Master Volume**, **Combat Music Volume**, and **Ambient Music Volume**, fade durations, and Combat/Ambient toggles. Effective volume is `Master × category volume`.
- Use the **Boss & NPC Assignments** tab to search the full load-order TESNPC browser by name, EditorID, or FormID, filter by Unique/Assigned/Plugin, assign Phase 1 / Phase 2 tracks to grouped variants, use **Assign Track to All Matching (N)** to batch-assign every currently matching group, or assign the current crosshair target.
- Use the **Categories & Tracks** tab (separate Combat and Ambient tabs) to preview and enable/disable individual tracks.
- Use the **Shared Library** tab to preview `Library/` tracks, show each track's active pool count, and assign with **Send to...** (single-category toggles), **All Combat / All Ambient / All Bosses** (one-click bulk assignment that skips existing entries), or **Assign To...** (checkbox popup for a custom selection with **Select All Combat / Select All Ambient / Select All / Clear / Apply**). Assignments persist immediately and shared tracks are rotated together with that category's own files.
- Use the **Presets & Rules** tab to toggle modular presets, refresh the Presets folder, edit plugin-wide rules (Combat/Boss/Phase 2 tracks and **Boss Only**), and export/import your configuration.
- Boss/NPC assignments and track refs are stored in `Data/SKSE/Plugins/DynamicMusicFramework/boss_overrides.json`; plugin rules, preset toggle states, and settings stay in `Data/SKSE/Plugins/DynamicBossMusic.json`.

## Build
- Visual Studio 2022/2026 + CMake 3.21+
- vcpkg with colorglass registry (CommonLibSSE-NG via FetchContent)
- Configure & Build:
  ```bash
  cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=".../vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows-static-md
  cmake --build build --config Release
  ```

## License
This project is licensed under the [GNU General Public License v3.0 (GPL-3.0)](LICENSE).

### Third-Party Libraries
- [CommonLibSSE-NG](https://github.com/CharmedBaryon/CommonLibSSE-NG) (GPL-3.0)
- [miniaudio](https://github.com/mackron/miniaudio) (Public Domain / MIT-0)
- [nlohmann/json](https://github.com/nlohmann/json) (MIT License)

