# Changelog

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

