# Dynamic Music Framework

SKSE plugin for Skyrim Special Edition / Anniversary Edition that plays custom music during boss fights and ambient zones, with a real-time in-game menu powered by SKSE Menu Framework.

## Features
- **Boss Combat Music:** Per-boss or per-category custom tracks, configurable HP-threshold Phase 2 transitions, and smooth crossfades.
- **Ambient / Zone Music:** Optional background music for **Inns**, **Cities** (automatically distinguishes city walls from exterior outskirts), **Shops**, **Dungeons**, **Towns**, and wilderness **Exploration**.
- **Expanded Combat Categories:** Dedicated folders for `Bosses`, `LegendaryDragons`, `Undead`, `Daedra`, `Dwarven`, `Falmer`, `Ghosts`, `Spriggans`, `Creatures`, `Animals`, `GiantsTrolls`, `CivilWar`, and `NPCs`, all with a smart fallback chain.
- **Independent Fade Controls:** Separate fade duration sliders for general transitions and **Combat ↔ Ambient** switches.
- **Multi-Boss & Follower Support:** Tracks concurrent bosses and triggers music even when a follower initiates combat.
- **Smart Mod Compatibility:** Automatically pauses for map music mods (`MapMenu`), dialogue, and high-priority scene/bard audio while preventing vanilla or music overhaul tracks from overlapping.
- **Optional OStim Integration (Soft):** If `OStim.esp` is installed, custom music can automatically fade out/pause during OStim scenes and resume afterward (no hard dependency; toggle shown only when OStim is detected).
- **Shared Library:** Put a track once in `Library/` and send it to any number of zones/categories (Inns, Cities, Dragons, etc.) from the new **Shared Library** tab — no file duplication.
- **Live In-Game UI:** Per-track enable/disable checkboxes, audio preview player, shuffle toggle, and 1-click crosshair target boss overrides.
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
   - Ambient: `World/<Category>/` or the legacy `Ambient/<Category>/`
   - Shared library: `Library/` (assign tracks to zones/categories from the **Shared Library** tab; no file duplication)
   - Unique bosses: `UniqueBosses/<BossName>/` (Phase 1) and `UniqueBosses/<BossName>/Phase2/`
3. Launch Skyrim via SKSE.

> The plugin scans folders under `Data/Music/DynamicMusic` relative to the Skyrim install (MO2 VFS-safe, no canonical paths). Supported extensions are case-insensitive (`.mp3/.MP3/.wav/.WAV/.ogg/.OGG/.flac/.FLAC`). Default folders are only created when the music root itself is missing, so MO2 users do not get an empty `Overwrite` folder on every launch.

**Categories:**
- **Combat:** `General` (`GeneralBoss` alias), `Phase2`, `Bosses`, `Dragons`, `LegendaryDragons`, `Undead`, `Vampires`, `Daedra`, `Dwarven`, `Falmer`, `Ghosts`, `Spriggans`, `Creatures`, `Animals`, `GiantsTrolls`, `CivilWar`, `NPCs`
- **Ambient:** `Inns`, `Cities`, `Shops`, `Dungeons`, `Towns`, `Exploration`
- **Advanced:** `Library`, `UniqueBosses/<BossName>`

## Usage
- Open the **SKSE Menu Framework** overlay → **Dynamic Music Framework** → **Settings & Audio**.
- Adjust master volume, fade durations, and Combat/Ambient toggles.
- Use the **Boss & NPC Assignments** tab to search for NPCs/bosses, assign categories or specific tracks, or assign the current crosshair target.
- Use the **Categories & Tracks** tab (Combat / Ambient) to preview and enable/disable individual tracks.
- Use the **Shared Library** tab to preview `Library/` tracks and click **Send to...** to add a track to any number of zones/categories. Click an assigned category again to remove it. Shared tracks are rotated together with that category's own files.
- Boss/NPC assignments and track refs are stored in `Data/SKSE/Plugins/DynamicMusicFramework/boss_overrides.json`; settings stay in `Data/SKSE/Plugins/DynamicBossMusic.json`.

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

