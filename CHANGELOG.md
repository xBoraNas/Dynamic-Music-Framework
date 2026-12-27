# Changelog

## 1.3.5 (2026-12-27)
- **Global Presets master toggle:** Added `Enable Presets` (`presetsEnabled`, default on, saved/exported/imported) in `Presets & Rules -> Presets`. When off, preset rules/category additions are excluded from effective resolution without overwriting individual preset toggle states; turning it back on restores saved preset states. Toggling rebuilds rules and immediately revalidates active ambient/combat playback + Now Playing HUD.
- **Preset-disable live playback fix:** Revalidates active ambient playback even during deferred combat encounters (external/MTD-owned window) and clears invalid queued ambient/combat crossfade targets when a preset/category assignment is disabled, preventing a disabled preset track from continuing or starting after fade.
- **Disabled-track rule bypass fix:** Plugin-rule track resolution now checks disabled state for both the resolved context and `Library` keys (including legacy filename keys); `PlayRandomFromRefs` applies the same context+Library disabled filter so disabled Shared Library/plugin-rule `.ogg` tracks cannot win or play.
- **Shared Library assignment cleanup:** `All Combat` now targets regular combat categories only (excludes `Bosses`, `Phase2`, `GeneralBoss`, and `::Boss` subpools). `All Bosses` targets boss/phase pools only (`Bosses`, `Phase2`, `GeneralBoss`, and per-category `::Boss` subpools). `Assign To...` adds `Clear All` (manual Library assignments only; clears all combat/boss/phase/ambient pools and legacy/duplicate keys, then saves/rebuilds/revalidates) and clarifies manual vs read-only preset/rule sources.
- **Combat transition fade:** Added `Combat Transition Fade (s)` (`combatTransitionFadeSeconds`, default `2.0`, clamped `0.2–10.0`, saved/exported/imported) for combat->combat crossfades (regular/boss/Phase 2) without changing manual stop/preview or toggle-off safety fades.
- **Killmove-safe combat end:** While the player is in a killmove, DMF defers ending/fading active combat music caused by dead-target cleanup; cleanup resumes once the killmove ends (one-time debug/info log, no per-tick spam).
- **Rescan & Sync hotkey:** Added configurable `rescanHotkey` (DX scan code, default unbound, saved/exported/imported) with bind/clear UI. Hotkey ignores paused/menu/console/text-input/blocking UI contexts, debounces (1s), refreshes external/MTD state, clears stuck combat state when no valid hostile combat targets remain, or syncs highest-priority combat/ambient state on the game thread and logs one `[DMF Hotkey]` line.
- **Ambient roaming anti-flap:** External/MTD yield uses persistence + clear cooldown (no pause/resume thrash, no redundant pause/unpause), and category changes use a short stability delay while same-category playback stays untouched; transition logs emitted once per state change.
- **Save-load / post-load safety:** Split `kPreLoadGame` vs `kPostLoadGame`/`kNewGame` handling. Pre-load sets a load gate, cancels hotkey bind capture, and hard-resets MusicDetector/AmbientDetector/AudioEngine state immediately. Post-load/new game defensively resets again, then applies a 2000ms settle window (re-armed while `Loading Menu`/`Main Menu`/`Fader Menu` is open) before one clean resync pass (external music compat -> combat rescan/sync -> ambient sync). MusicDetector event/state paths are mutex-guarded and load/settle-gated to avoid stale encounter state and load-transition races.
- **General & Audio UI redesign:** Removed duplicate top-level enable checkboxes; moved controls into centered/divided sections. Top row: `Core Audio & Behavior Controls` (2-column checkbox grid) + `Live Preview Player`. Bottom row: `Volume & Fade Sliders` + `Phase 2 & Audio Tools` (Phase 2, Rescan & Sync hotkey, Now Playing HUD Overlay). Slider widths narrowed (`ResponsiveLabeledFieldWidth(0.55f, 6.0f, 10.0f)`) so labels/values/`(?)` help markers remain visible.

## 1.3.0 (2026-12-25)
- **Modular JSON Presets:** Added `Data/SKSE/Plugins/DynamicMusicFramework/Presets/*.json` (schema version 1) scanned at game load and via **Refresh Presets**. Presets can carry `pluginRules`, `npcOverrides`, and `categoryAdditions`; malformed or unreadable JSON logs a detailed SKSE error and is skipped, and missing audio tracks are logged and skipped. Each preset's enabled state is persisted by filename in `DynamicBossMusic.json` (new presets default enabled). **Refresh Presets** clears cached definitions, rescans the folder on disk, re-applies persisted toggle states, rebuilds merged user/preset rules, clears failed-track cooldowns, revalidates active combat/ambient playback, and logs `[DMF Presets] Refresh discovered N preset(s)` to `DynamicMusicFramework.log`. Enabled presets resolve in ascending `priority` order (higher priority wins conflicts); your main-config overrides always take precedence. A new **Presets & Rules** tab lists presets with toggles, name/author/version/priority, rule counts, tooltips, and **Copy to Config**.
- **Plugin-Wide Rules:** Added `pluginRules` to the main config and preset schema. Rules target enemies by their base `TESNPC` defining plugin (case-insensitive filename) and supply Combat Tracks, Boss Tracks, optional Phase 2 Tracks, and a **Boss Only** flag. Resolution priority is direct FormID/NPC override -> group override -> plugin rule -> category/`Combat\<Category>\Boss\` pool -> `Combat\General\`. The new editor lists loaded TESNPC plugins, supports add/edit/remove with track pickers, saves and revalidates live playback immediately, and keeps saved rules for unloaded plugins marked with a **Not loaded** badge.
- **Export & Import:** Added atomic `.tmp` + replace exports to `Data/SKSE/Plugins/DynamicMusicFramework/Exports/<name>.json` (default `dmf_backup_YYYYMMDD_HHMMSS.json`) with `schemaVersion`, `npcOverrides`, `pluginRules`, `categoryAssignments`, and optional volume/general `settings`. Import lists `.json` files in `Exports/` with **Refresh**, defaults to **Merge (Recommended)** with **Overwrite Conflicts** off, and offers **Replace All** which automatically backs up the current config to `DynamicBossMusic.json.bak` (and `boss_overrides.json.bak` when present). Import validates JSON syntax and `schemaVersion`, reports missing audio files and unloaded plugins, saves, rebuilds effective rules, and revalidates active playback.
- **Library path alias:** Preset track refs using `SharedLibrary/` are normalized to the runtime `Library/` folder. Existing v1.2.5 tooltip, table-safety, and playback-revalidation fixes are preserved.

## 1.2.5 (2026-12-18)
- **Tooltip sizing fixed:** Removed leaked `SetNextWindowSize` / `SetNextWindowSizeConstraints` calls from `RenderMainMenu` that were being consumed by the next ImGui window, causing `(?)` help tooltips and NPC variant tooltips to render with extra empty space below the text. Tooltips are now compact and auto-sized again.
- **Assignment save playback revalidation:** Saving track/assignment changes now re-checks the active track against the updated category pool or active NPC/boss override. If the playing track is no longer assigned (for example removing a shared Library track from `Cities`), it fades out and is replaced by a valid track from the remaining pool (with parent/legacy fallback), or playback stops when no tracks remain. Invalid saved ambient resume snapshots are cleared so post-combat resume starts from the updated assignment set.
- **Menu stability fixes:** Removed unsafe UI mutation paths in the Boss & NPC Assignments tab. Override state is copied to locals before tables and applied only after `EndTable()`/child panes finish, and `PhaseAssignTable` is closed safely before any selection/assignment update.
- **UI polish & resizing:** The boss/NPC browser and assignment panel use a two-column layout, and fixed-size tooltips were replaced with wrapped `BeginTooltip`/`PushTextWrapPos` help markers throughout.
- **Full load-order NPC browser:** Scans all `TESNPC` records at `kDataLoaded`, excludes empty names and EditorID/name entries starting with `Test`, `Dummy`, `FX`, or `Template`, and replaces the 400-item cap with `ImGuiListClipper`. Variants sharing the same name and race are grouped (for example `Alduin (6 variants)`), and selecting a group assigns all its FormIDs.
- **NPC search & filters:** Search supports name, EditorID, and normalized FormID queries (optional `0x`, leading zeros and case ignored), sorts by relevance (exact name > prefix > substring > alphabetical), and adds `Unique NPCs Only`, `Assigned Only`, and `Plugin` filters. When 2+ grouped entries match an active search/filter, **Assign Track to All Matching (N)** batch-assigns the chosen Phase 1 track to every matching group.
- **Separate volume controls:** Added independent **Combat Music Volume** and **Ambient Music Volume** sliders alongside Master Volume (`combatVolume`/`ambientVolume` in config, backward compatible with older configs). Effective volume is `Master × category volume`.
- **Category separation & new triggers:** Split Giants (`GiantRace`) and Trolls (`TrollRace`/`FrostTrollRace`), added Werewolves/Werebears (`WerewolfBeastRace`, `DLC2WerebearBeastRace`) including player werewolf/werebear race detection, wired `CWImperialFaction`/`CWSonsFaction` Civil War triggers, and added `CivilWarFinale` for Ulfric, Galmar, General Tullius, and Legate Rikke. `Combat/<Category>/Boss/` pools are supported and take priority with fallback to `Combat/<Category>/`.
- **Ambient playback fixes:** Prevented unintended retriggering/restarting on cell changes when the same ambient category is already playing. Multi-track ambient playlists play each track to its full length instead of looping the first track, then advance using a no-immediate-repeat shuffle bag. The current ambient track and playback cursor are snapshotted when combat starts and resume with a fade after combat.
- **Shared Library bulk assignment:** Each Library track now has compact **All Combat**, **All Ambient**, and **All Bosses** bulk buttons (skipping categories that already contain the track), plus an **Assign To...** popup with per-category checkboxes for every combat, ambient, and per-category Boss pool, shortcuts (**Select All Combat**, **Select All Ambient**, **Select All**, **Clear**), and **Apply**. Changes persist immediately through `Config::Save()` and active pool counts refresh in the UI.
- **Regular enemy combat music fixed:** Non-boss enemies now start combat music through the same encounter path as bosses instead of only stopping ambient music. Regular enemies resolve their category with fallback to `Combat/General/` (case-insensitive folder lookup), never use boss-only pools, respect **Enable Combat Music** / combat volume gating, and log combat evaluation details (enemy name/FormID, category, boss flag, resolved folder, track count, play/skip reason). Bosses still take priority over an active regular encounter and resume regular music if a boss leaves while regular enemies remain.
- **Vanilla combat suppression:** Re-suppresses vanilla combat/boss/battle/dragon music whenever DMF combat music is active, including after closing menus, the Journal/Main Menu, or loading screens, and periodically while a combat encounter is active.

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

