# Changelog

## 1.2.0 (2026-12-13)
- **Shared Library tab:** `Library/` tracks now have their own top-level tab instead of being buried in Categories & Tracks. Each track has a **Send to...** menu where it can be assigned to any number of world zones (`Inns`, `Cities`, `Shops`, `Dungeons`, `Towns`, `Exploration`) or combat categories. Assigned tracks join that category's rotation without copying the file.
- **Library assignments are persistent:** Destinations are saved under `libraryAssignments` in `DynamicBossMusic.json` using relative track refs.
- **Library-aware playback:** Category playback, boss fallback resolution, and ambient `Towns`/`Cities` fallback now account for assigned Library tracks and their enabled/disabled state.
- **Show All NPCs fixed:** Toggling **Show All NPCs** now rebuilds the cached NPC list immediately. Named NPCs are always listed; the option only adds records that have neither a name nor an EditorID.

## 1.1.1 (2026-12-13)
- **Fixed duplicate `Data/Data` path resolution:** Replaced `std::filesystem::relative()` (which uses `weakly_canonical()` internally) with lexical, MO2-safe prefix stripping. Stored track refs that already contain `Data/Music/DynamicMusic/` (or the legacy `DynamicBoss` root) are normalized back to a relative ref before resolving, so resolution can never produce `Data/Music/DynamicMusic/Data/...`.
- **Fixed OStim auto-pause not stopping town/world music:** The scene-pause fade-out is now processed while the scene is active instead of being skipped, so the current miniaudio track actually fades out and stops. `Stop()` no longer clears the scene-pause flag, and pending crossfades cannot start during a scene.
- **Improved OStim scene detection:** Checks `OStimExcitementFaction`/`OStimSceneFaction` and other scene factions from `OStim.esp`, plus scene keywords and menus. Pause/resume events are logged with `SKSE::log::info`.
- **Clean scene-end resume:** The paused track resumes with a fade-in instead of immediately crossfading to a different random world track. The OStim check now runs at the top of the ambient/combat update so world music cannot restart or override the paused track.
- **Assignment safety:** Merely selecting an NPC in the Boss & NPC Assignments tab no longer makes them a boss; only overrides with actual track/category assignments affect gameplay.
- **World ambient categories wired up:** `Towns` now plays in small-town exteriors (falling back to `Cities` when empty), and `Exploration` plays in the wilderness when tracks are provided. City interiors and walls keep using `Cities`.
- **Pause/crossfade interaction:** A pending track change requested while playback is paused (dialogue or scene) now starts correctly when playback resumes instead of being dropped.

## 1.1.0 (2026-12-13)
- **MO2 VFS-safe scanning:** Removed canonical-path dependence and switched to wide/relative scanning under `Data/Music/DynamicMusic` with `skip_permission_denied`, so tracks in separate MO2 mod folders are discovered without moving files to `Overwrite`.
- **Default folder creation behavior:** Default music folders are created only when the root `Data/Music/DynamicMusic` folder is missing (reduces Overwrite pollution in MO2).
- **Expanded combat categories:** Added support for `Combat/General`, `Bosses`, `LegendaryDragons`, `Undead`, `Daedra`, `Dwarven`, `Falmer`, `Ghosts`, `Spriggans`, `Creatures`, `Animals`, `GiantsTrolls`, `CivilWar`, `NPCs`, plus `Library/` and `World/` scanning (with legacy path compatibility).
- **Smart combat fallback chain:** Boss/category resolution now falls back cleanly (e.g. `LegendaryDragons -> Dragons -> Bosses -> General/GeneralBoss`; other categories -> `Bosses`/`General` as appropriate).
- **Zero-copy boss overrides (JSON):** Added `Data/SKSE/Plugins/DynamicMusicFramework/boss_overrides.json` (FormID-keyed) for Phase 1/Phase 2 track assignments using relative track refs (no file duplication). Missing refs are skipped safely.
- **New SKSE Menu tab:** Added searchable Boss/NPC assignment UI (name/editorID/formID), crosshair/nearby-target selection, and multi-select Phase 1 / Phase 2 track assignment with preview.
- **OStim compatibility preserved:** Existing OStim auto-pause soft integration remains intact; new track selection/Phase 2 transitions respect scene-paused state.

## 1.0.3 (2026-12-12)
- **OStim soft integration (optional, zero dependency):** If `OStim.esp` is detected at `kDataLoaded`, custom music can auto-pause during OStim scenes and resume afterward (no OStim master/hard dependency).
- **Scene pause behavior:** Music fades out smoothly, the miniaudio playback cursor is preserved (pause/resume without restarting the track), and new combat/ambient tracks are blocked while scene pause is active.
- **Context resume:** On scene end, playback resumes with fade-in; if combat/boss context took over during the scene, paused ambient is cleared and context is re-evaluated cleanly.
- **Menu/config:** Added `Auto-Pause During OStim Scenes` checkbox (shown only when OStim is installed) and saved `autoPauseOStim` setting (default: enabled). Disabling it mid-scene resumes playback.
- **Safety/reset:** OStim scene-pause state is reset on preload/post-load/new game to prevent stuck paused audio.

## 1.0.2 (2026-12-12)
- **Music path fix (unified):** Folder creation and track scanning now use a single shared base path constant: `Data/Music/DynamicMusic` (relative to Skyrim root). This prevents duplicate-prefix path issues and keeps creation/scanning consistent.
- **Legacy path removed:** Removed legacy `Data/Music/DynamicBoss` scanning/creation support (mod now uses only `Data/Music/DynamicMusic`).
- **Case-insensitive extensions:** Audio scanner now accepts mixed-case extensions (`.mp3/.MP3/.wav/.WAV/.ogg/.flac`).
- **Unicode-safe paths:** Track paths/filenames are handled as UTF-8 and miniaudio loads files via wide paths on Windows, improving non-ASCII filename/path compatibility.
- **Combat/ambient transition fixes:**
  - Boss validation runs even when ambient music is disabled, so combat music stops correctly when the boss dies/combat ends.
  - Hit handling ends the encounter immediately when boss HP reaches 0 / dead.
  - `EndBossEncounter()` no longer exits early when the active-boss list was already cleared, ensuring music stop/reset always runs.
  - Added separate `Combat <-> Ambient Fade (sec)` slider and config value (`combatAmbientFadeDuration`).
- **Ambient/city fixes:**
  - City music no longer continues outside walled city exteriors in Tamriel worldspace.
  - Ambient re-check now considers both location and cell changes.
  - When no ambient category applies, audio is stopped (including paused remnants) and ambient state is reset.

## 1.0.1 (2026-11-24) - Bugfixes
- Ambient: city music no longer continues in inns/open world; location change and interior checks fixed.
- Ambient: disabled tracks no longer fall back to combat music; empty categories stop music instead.
- Unchecking a currently playing track now stops it; all-disabled stops current music.
- Ambient toggle re-enables music immediately without waiting for zone change.
- Boss combat end restores ambient music via ResetState.
- Focus/alt-tab pause now uses process ID (fixes false pause).
- Game-thread safety: AmbientDetector and AudioEngine dialogue checks moved to SKSE task interface.
- Dialogue ducking now fades instead of instant volume cut.
- Wait/Sleep menu now fades music instead of hard pause.
- Multiple concurrent bosses supported.
- Track Play buttons use real resolved file paths.
- Thread-safe folder scanning with minimal lock time.
- Menu categories split into Combat / Ambient tabs.

## 1.0.0 (2026-11-24)
- Initial release of Dynamic Music Framework (SKSE + SKSEMenuFramework).
- Boss combat music: per-boss/per-category tracks, Phase 2 transition on HP threshold, fade in/out.
- Ambient/zone music: Inns, Cities, Shops, Dungeons, triggered on location change.
- Multi-boss support (concurrent bosses).
- Per-track enable/disable checkboxes and Combat/Ambient master toggles.
- Vanilla combat music suppression.
- Alt-tab pause, loading screen delay, dialogue volume ducking.
- Wait/Sleep menu fade pause.
- Thread-safe folder scanning and audio engine.
- Folder structure: `Data/Music/DynamicMusic/{Combat,Ambient}/<Category>/`
- Single DLL (static spdlog/fmt), no extra dependencies.

