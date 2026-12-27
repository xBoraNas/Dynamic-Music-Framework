#include "AmbientDetector.h"
#include "AudioEngine.h"
#include "MusicCompatibility.h"
#include "MusicDetector.h"
#include "MenuUI.h"
#include "LoadGate.h"

#include <SKSE/SKSE.h>

#include <chrono>
#include <algorithm>

namespace DynamicBossMusic::Ambient {

    static std::string ToLower(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), ::tolower);
        return s;
    }

    void AmbientDetector::Register() {
        if (_running) return;
        _running = true;
        _thread = std::thread(&AmbientDetector::PollLoop, this);
    }

    void AmbientDetector::Shutdown() {
        _running = false;
        if (_thread.joinable()) _thread.join();
    }

    void AmbientDetector::StopCurrent() {
        _currentCategory = "None";
        _pendingCategory.clear();
        _pendingCategorySince = {};
        _externalSeenSince = {};
        _externalClearSince = {};
        _lastExternalOwnerEdid.clear();
        _ambientPlaying = false;
        _lastLocationFormID = 0;
        _lastCellFormID = 0;
        _pausedByExternalMusic.store(false, std::memory_order_release);
        Audio::AudioEngine::GetSingleton().Stop(UI::Settings.combatAmbientFadeDuration);
        Audio::AudioEngine::GetSingleton().ClearAmbientResume();
    }

    void AmbientDetector::ResetState() {
        _lastCellFormID = 0;
        _lastLocationFormID = 0;
        _currentCategory = "None";
        _pendingCategory.clear();
        _pendingCategorySince = {};
        _externalSeenSince = {};
        _externalClearSince = {};
        _lastExternalOwnerEdid.clear();
        _ambientPlaying = false;
        _pausedByExternalMusic.store(false, std::memory_order_release);
    }

    void AmbientDetector::ResetForLoad() {
        _lastCellFormID = 0;
        _lastLocationFormID = 0;
        _currentCategory = "None";
        _pendingCategory.clear();
        _pendingCategorySince = {};
        _externalSeenSince = {};
        _externalClearSince = {};
        _lastExternalOwnerEdid.clear();
        _ambientPlaying = false;
        _wasEnabled = false;
        _pausedByExternalMusic.store(false, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(_externalSnapshotMutex);
            _externalSnapshot = ExternalMusicSnapshot{};
        }
        ResetOStimSceneState();
    }

    void AmbientDetector::RevalidateActivePlayback() {
        if (!UI::Settings.enabled || !UI::Settings.enableAmbient) return;

        auto& engine = Audio::AudioEngine::GetSingleton();
        if (!engine.IsPlaying() || !engine.IsCurrentAmbient()) return;

        // Drop a queued ambient crossfade that is no longer allowed (e.g. preset
        // disabled while a crossfade to a preset-supplied track was pending).
        if (engine.HasPendingAmbientTrack()) {
            const std::string pendingRef = engine.GetPendingTrackRef();
            const std::string pendingCategory = engine.GetPendingCategory();
            const bool pendingValid = !pendingRef.empty() &&
                (pendingCategory.empty() || engine.IsTrackInEnabledCategoryPool(pendingRef, pendingCategory));
            if (!pendingValid) {
                SKSE::log::info("[DMF Assignments] pending ambient track '{}' no longer assigned in '{}' -> cleared",
                    pendingRef, pendingCategory.empty() ? "<none>" : pendingCategory);
                engine.CancelPendingCrossfadeKeepCurrent();
            }
        }

        const std::string currentRef = engine.GetCurrentTrackRef();
        const std::string category = engine.GetCurrentCategory();
        if (currentRef.empty()) return;
        if (!category.empty() && engine.IsTrackInEnabledCategoryPool(currentRef, category)) return;

        const float fade = UI::Settings.combatAmbientFadeDuration;
        std::string replacementCategory = category;
        std::vector<std::string> validRefs;
        if (!category.empty()) {
            validRefs = engine.GetEnabledTrackRefsForCategory(category);
        }

        // Parent/legacy fallback when the active ambient pool became empty.
        if (validRefs.empty()) {
            std::string parent;
            const auto bossPos = category.find("::Boss");
            if (bossPos != std::string::npos) {
                parent = category.substr(0, bossPos);
            } else if (ToLower(category) == "towns") {
                parent = "Cities";
            }
            if (!parent.empty()) {
                validRefs = engine.GetEnabledTrackRefsForCategory(parent);
                if (!validRefs.empty()) replacementCategory = parent;
            }
        }

        if (validRefs.empty()) {
            SKSE::log::info("[DMF Assignments] active ambient track '{}' no longer assigned in '{}' and pool is empty -> stop",
                currentRef, category.empty() ? "<none>" : category);
            engine.Stop(fade);
            _currentCategory = "None";
            _ambientPlaying = false;
            _lastLocationFormID = 0;
            _lastCellFormID = 0;
            return;
        }

        if (engine.IsScenePaused()) {
            engine.Stop(fade);
            _currentCategory = "None";
            _ambientPlaying = false;
            _lastLocationFormID = 0;
            _lastCellFormID = 0;
            return;
        }

        SKSE::log::info("[DMF Assignments] active ambient track '{}' no longer assigned in '{}' -> play replacement from '{}' ({} track(s))",
            currentRef, category.empty() ? "<none>" : category, replacementCategory, validRefs.size());
        _currentCategory = replacementCategory;
        _ambientPlaying = true;
        engine.PlayRandomFromCategory(replacementCategory, fade, true);
    }

    namespace {
        bool IsHighPriorityVanillaMusic(const std::string& edid, std::uint8_t priority) {
            if (priority <= 20) return true;
            const std::string id = ToLower(edid);
            return id.find("bard") != std::string::npos ||
                   id.find("ostim") != std::string::npos ||
                   id.find("quest") != std::string::npos ||
                   id.find("levelup") != std::string::npos;
        }

        bool ShouldYieldToSnapshot(const ExternalMusicSnapshot& snapshot) {
            if (snapshot.customOrMtdPlaying) return true;
            if (!snapshot.vanillaPlaying) return false;
            return IsHighPriorityVanillaMusic(snapshot.ownerEdid, snapshot.priority);
        }
    }

    ExternalMusicSnapshot AmbientDetector::GetExternalMusicSnapshot() const {
        std::lock_guard<std::mutex> lock(_externalSnapshotMutex);
        return _externalSnapshot;
    }

    bool AmbientDetector::ShouldYieldToExternalMusic() const {
        if (!UI::Settings.enabled || !UI::Settings.respectExternalMusic) return false;
        return ShouldYieldToSnapshot(GetExternalMusicSnapshot());
    }

    bool AmbientDetector::ShouldDeferCombatMusicForExternal() const {
        if (!UI::Settings.respectExternalMusic) return false;
        return GetExternalMusicSnapshot().customOrMtdPlaying;
    }

    bool AmbientDetector::IsGameMenuPauseOpen() const {
        auto* ui = RE::UI::GetSingleton();
        if (!ui) return false;
        return ui->IsMenuOpen(RE::JournalMenu::MENU_NAME) ||
               ui->IsMenuOpen(RE::InventoryMenu::MENU_NAME) ||
               ui->IsMenuOpen(RE::MagicMenu::MENU_NAME) ||
               ui->IsMenuOpen(RE::MapMenu::MENU_NAME) ||
               ui->IsMenuOpen(RE::SleepWaitMenu::MENU_NAME);
    }

    bool AmbientDetector::IsSpecialSceneMenuOpen() const {
        auto* ui = RE::UI::GetSingleton();
        if (!ui) return false;
        const bool ostimMenu = ui->IsMenuOpen("OStim") || ui->IsMenuOpen("OStimSceneMenu") || ui->IsMenuOpen("OStimAlignMenu");
        return (ostimMenu && !(_ostimInstalled && UI::Settings.autoPauseOStim)) ||
               ui->IsMenuOpen("Crafting") || ui->IsMenuOpen("Lockpicking") || ui->IsMenuOpen("Map Menu");
    }

    void AmbientDetector::HandleExternalMusicCompatibility() {
        if (LoadGate::IsGameLoadingOrSettling()) {
            return;
        }
        ExternalMusicSnapshot snapshot;
        if (auto* dh = RE::TESDataHandler::GetSingleton()) {
            bool haveOwner = false;
            bool bestOfficial = true;

            for (auto* mt : dh->GetFormArray<RE::BGSMusicType>()) {
                if (!mt) continue;
                if (!MusicCompatibility::HasPlayingTrack(mt)) continue;

                // Genuine vanilla combat/boss music is owned by MusicDetector
                // (suppressed only while DMF owns combat playback). Never treat
                // it as external ambient music or pause DMF ambient for it.
                if (MusicCompatibility::IsVanillaCombatMusicType(mt)) {
                    continue;
                }
                const bool official = MusicCompatibility::IsOfficialVanillaMusicType(mt);
                if (official) {
                    snapshot.vanillaPlaying = true;
                } else {
                    snapshot.customOrMtdPlaying = true;
                }

                const char* edid = mt->GetFormEditorID();
                const std::string id = edid ? edid : "";
                const std::string plugin = MusicCompatibility::GetEffectivePluginName(mt);
                const std::uint8_t prio = mt->priority;

                // Preserve legacy behavior for genuine vanilla low-priority
                // music while DMF ambient owns playback: finish only the
                // vanilla type. Custom/MTD types are never mutated.
                if (official && !IsHighPriorityVanillaMusic(id, prio) &&
                    UI::Settings.enabled && UI::Settings.respectExternalMusic &&
                    _ambientPlaying &&
                    Audio::AudioEngine::GetSingleton().IsPlaying() &&
                    Audio::AudioEngine::GetSingleton().IsCurrentAmbient()) {
                    mt->DoFinish(true);
                }

                const bool takeOwner = !haveOwner ||
                    prio < snapshot.priority ||
                    (prio == snapshot.priority && !official && bestOfficial);
                if (takeOwner) {
                    haveOwner = true;
                    bestOfficial = official;
                    snapshot.priority = prio;
                    snapshot.ownerEdid = id;
                    snapshot.pluginName = plugin;
                }
            }
            snapshot.anyPlaying = haveOwner;
        }

        {
            std::lock_guard<std::mutex> lock(_externalSnapshotMutex);
            _externalSnapshot = snapshot;
        }

        auto& engine = Audio::AudioEngine::GetSingleton();
        const bool shouldYield = UI::Settings.enabled &&
            UI::Settings.respectExternalMusic &&
            ShouldYieldToSnapshot(snapshot);
        const auto now = std::chrono::steady_clock::now();
        constexpr auto kExternalSeenDelay = std::chrono::milliseconds(500);
        constexpr auto kExternalClearDelay = std::chrono::milliseconds(2000);

        if (shouldYield) {
            _externalClearSince = {};
            if (_externalSeenSince.time_since_epoch().count() == 0) {
                _externalSeenSince = now;
            }
            const bool persisted = (now - _externalSeenSince) >= kExternalSeenDelay;
            const PlaybackSnapshot playback = engine.GetPlaybackState();
            const bool canPause = playback.isPlaying && playback.isAmbient && !playback.isScenePaused && !playback.isStopping;

            if (persisted && canPause && !_pausedByExternalMusic.load(std::memory_order_acquire)) {
                engine.SetPaused(true, 0.2f);
                _pausedByExternalMusic.store(true, std::memory_order_release);
                _lastExternalOwnerEdid = snapshot.ownerEdid;
                SKSE::log::info("[DMF Ambient] pause: external music detected (edid='{}', plugin='{}', customOrMtd={}, vanilla={})",
                    snapshot.ownerEdid.empty() ? "<none>" : snapshot.ownerEdid,
                    snapshot.pluginName.empty() ? "<none>" : snapshot.pluginName,
                    snapshot.customOrMtdPlaying,
                    snapshot.vanillaPlaying);
            } else if (_pausedByExternalMusic.load(std::memory_order_acquire) &&
                       snapshot.ownerEdid != _lastExternalOwnerEdid && !snapshot.ownerEdid.empty()) {
                _lastExternalOwnerEdid = snapshot.ownerEdid;
                SKSE::log::info("[DMF Ambient] pause: external music owner changed (edid='{}', plugin='{}')",
                    snapshot.ownerEdid, snapshot.pluginName.empty() ? "<none>" : snapshot.pluginName);
            }
            return;
        }

        _externalSeenSince = {};
        if (_pausedByExternalMusic.load(std::memory_order_acquire)) {
            if (_externalClearSince.time_since_epoch().count() == 0) {
                _externalClearSince = now;
                SKSE::log::info("[DMF Ambient] external music cleared; waiting to resume");
            }
            if ((now - _externalClearSince) < kExternalClearDelay) {
                return;
            }

            const PlaybackSnapshot playback = engine.GetPlaybackState();
            if (!playback.isPlaying || playback.isStopping) {
                _pausedByExternalMusic.store(false, std::memory_order_release);
                _externalClearSince = {};
                _lastExternalOwnerEdid.clear();
                SKSE::log::info("[DMF Ambient] resume: skipped (no DMF playback to resume)");
            } else if (playback.isScenePaused || IsGameMenuPauseOpen()) {
                return;
            } else if (playback.isPaused) {
                engine.SetPaused(false, 0.5f);
                _pausedByExternalMusic.store(false, std::memory_order_release);
                _externalClearSince = {};
                _lastExternalOwnerEdid.clear();
                SKSE::log::info("[DMF Ambient] resume: external music ended");
            } else {
                _pausedByExternalMusic.store(false, std::memory_order_release);
                _externalClearSince = {};
                _lastExternalOwnerEdid.clear();
            }
        } else {
            _externalClearSince = {};
            _lastExternalOwnerEdid.clear();
        }
    }

    void AmbientDetector::OnBossStart() {
        // Snapshot ambient track/cursor before combat/boss music takes over.
        // Snapshot whatever ambient context the engine is actually playing so a
        // pending category change cannot lose the cursor.
        auto& engine = Audio::AudioEngine::GetSingleton();
        if (engine.IsCurrentAmbient()) {
            engine.SnapshotAmbientResume("");
        } else if (_ambientPlaying && !_currentCategory.empty() && _currentCategory != "None") {
            engine.SnapshotAmbientResume(_currentCategory);
        }
        _lastCellFormID = 0;
        _lastLocationFormID = 0;
        _currentCategory = "None";
        _pendingCategory.clear();
        _pendingCategorySince = {};
        _ambientPlaying = false;
    }

    void AmbientDetector::OnCombatEndTryResume() {
        // Called after boss/combat music ends. Resume interrupted ambient if still in same category.
        if (!UI::Settings.enabled || !UI::Settings.enableAmbient) {
            Audio::AudioEngine::GetSingleton().ClearAmbientResume();
            return;
        }

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) { Audio::AudioEngine::GetSingleton().ClearAmbientResume(); return; }

        // If the player is still in combat, keep the resume snapshot and let
        // the normal ambient tick resume once combat fully ends.
        if (player->IsInCombat()) {
            _lastCellFormID = 0;
            _lastLocationFormID = 0;
            return;
        }
        if (Audio::AudioEngine::GetSingleton().IsScenePaused()) {
            return;
        }

        if (auto* ui = RE::UI::GetSingleton()) {
            if (ui->IsMenuOpen("Loading Menu") || ui->IsMenuOpen("Main Menu")) {
                // Don't clear resume; next check can try again.
                return;
            }
        }
        if (ShouldYieldToExternalMusic()) {
            _lastCellFormID = 0;
            _lastLocationFormID = 0;
            return;
        }

        std::string category = ResolveCategory();
        if (category.empty()) {
            Audio::AudioEngine::GetSingleton().ClearAmbientResume();
            ResetState();
            return;
        }

        auto hasEnabledTracks = [](const std::string& cat) {
            return Audio::AudioEngine::GetSingleton().HasEnabledTracksForCategory(cat);
        };
        if (category == "Towns" && !hasEnabledTracks(category) && hasEnabledTracks("Cities")) {
            category = "Cities";
        }
        if (!hasEnabledTracks(category)) {
            Audio::AudioEngine::GetSingleton().ClearAmbientResume();
            ResetState();
            return;
        }

        if (Audio::AudioEngine::GetSingleton().TryResumeAmbient(category, UI::Settings.combatAmbientFadeDuration)) {
            _currentCategory = category;
            _ambientPlaying = true;
            if (auto* cell = player->GetParentCell()) {
                auto* loc = player->GetCurrentLocation();
                _lastLocationFormID = loc ? loc->GetFormID() : cell->GetFormID();
                _lastCellFormID = cell->GetFormID();
            }
            return;
        }

        // No valid resume (different zone/category or missing file) -> start fresh.
        Audio::AudioEngine::GetSingleton().ClearAmbientResume();
        _currentCategory = category;
        _ambientPlaying = true;
        Audio::AudioEngine::GetSingleton().PlayRandomFromCategory(category, UI::Settings.combatAmbientFadeDuration, true);
        if (auto* cell = player->GetParentCell()) {
            auto* loc = player->GetCurrentLocation();
            _lastLocationFormID = loc ? loc->GetFormID() : cell->GetFormID();
            _lastCellFormID = cell->GetFormID();
        }
    }

    bool AmbientDetector::IsPlayerInOStimScene() const {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return false;

        // Primary detection: OStim adds its scene/excitement factions to actors
        // participating in a scene. OStimExcitementFaction is the faction other
        // mods use to test for "in scene".
        for (auto* faction : _ostimSceneFactions) {
            if (faction && player->IsInFaction(faction)) {
                return true;
            }
        }

        // Keyword fallback used across OStim/OSex builds.
        for (const char* keyword : {
                 "OStimScene", "OStimSceneKeyword", "OStimActive",
                 "OStimExcitement", "OSexScene" }) {
            if (player->HasKeywordString(keyword)) {
                return true;
            }
        }

        // Menu fallback: scene-specific menus only exist while a scene is active.
        if (auto* ui = RE::UI::GetSingleton()) {
            if (ui->IsMenuOpen("OStimSceneMenu") || ui->IsMenuOpen("OStimAlignMenu")) {
                return true;
            }
            if (_ostimSceneFactions.empty() && ui->IsMenuOpen("OStim")) {
                return true;
            }
        }

        return false;
    }

    void AmbientDetector::HandleOStimSceneState() {
        if (!_ostimInstalled) {
            if (_ostimSceneActive || _isPausedByExternalScene) {
                _ostimSceneActive = false;
                _isPausedByExternalScene = false;
                if (Audio::AudioEngine::GetSingleton().IsScenePaused()) {
                    Audio::AudioEngine::GetSingleton().SetScenePaused(false, 0.8f);
                    SKSE::log::info("OStim scene pause cleared (OStim no longer detected).");
                }
            }
            return;
        }

        // Lazy one-time faction scan on game thread.
        if (!_ostimSceneFactionScanned) {
            _ostimSceneFactionScanned = true;
            auto* dh = RE::TESDataHandler::GetSingleton();
            if (dh) {
                auto& factions = dh->GetFormArray<RE::TESFaction>();
                for (auto* faction : factions) {
                    if (!faction) continue;
                    auto* file = faction->GetFile(0);
                    if (!file) continue;
                    std::string fileName = file->fileName;
                    std::transform(fileName.begin(), fileName.end(), fileName.begin(), ::tolower);
                    if (fileName != "ostim.esp") continue;

                    const char* edidRaw = faction->GetFormEditorID();
                    std::string lower = ToLower(edidRaw ? edidRaw : "");
                    // Scene-specific factions only. Generic actor factions can be
                    // persistent and would otherwise pause music permanently.
                    if (lower.find("scene") != std::string::npos ||
                        lower.find("thread") != std::string::npos ||
                        lower.find("excitement") != std::string::npos ||
                        lower.find("acting") != std::string::npos ||
                        lower == "ostimactorcountfaction" ||
                        lower == "osexactorfaction") {
                        _ostimSceneFactions.push_back(faction);
                    }
                }
            }

            // Direct lookups also cover records injected by other plugins where
            // GetFile(0) is not OStim.esp.
            for (const char* edid : {
                     "OStimExcitementFaction", "OStimSceneFaction",
                     "OStimActorCountFaction", "OStimSceneActorFaction",
                     "OSexActorFaction", "OStimThreadFaction" }) {
                if (auto* faction = RE::TESForm::LookupByEditorID<RE::TESFaction>(edid)) {
                    if (std::find(_ostimSceneFactions.begin(), _ostimSceneFactions.end(), faction) == _ostimSceneFactions.end()) {
                        _ostimSceneFactions.push_back(faction);
                    }
                }
            }

            SKSE::log::info("OStim scene detection: cached {} scene faction(s).", _ostimSceneFactions.size());
        }

        const bool settingEnabled = UI::Settings.enabled && UI::Settings.autoPauseOStim;

        // If the user disabled the plugin/auto-pause mid-scene, resume immediately.
        if (!settingEnabled) {
            if (_ostimSceneActive || _isPausedByExternalScene) {
                _ostimSceneActive = false;
                _isPausedByExternalScene = false;
                if (Audio::AudioEngine::GetSingleton().IsScenePaused()) {
                    Audio::AudioEngine::GetSingleton().SetScenePaused(false, 0.8f);
                    SKSE::log::info("OStim scene pause disabled: resuming custom music.");
                }
                _lastLocationFormID = 0;
                _lastCellFormID = 0;
            }
            return;
        }

        const bool inScene = IsPlayerInOStimScene();
        if (inScene && !_ostimSceneActive) {
            _ostimSceneActive = true;
            _isPausedByExternalScene = true;
            SKSE::log::info("OStim scene start detected: fading out and pausing dynamic music.");
            Audio::AudioEngine::GetSingleton().SetScenePaused(true, 0.8f);
        } else if (!inScene && _ostimSceneActive) {
            _ostimSceneActive = false;
            _isPausedByExternalScene = false;

            // Resume the track that was playing before the scene. Combat/town
            // transitions are re-evaluated by the normal logic immediately after.
            if (Audio::AudioEngine::GetSingleton().IsScenePaused()) {
                Audio::AudioEngine::GetSingleton().SetScenePaused(false, 0.8f);
                SKSE::log::info("OStim scene end detected: resuming dynamic music.");
            }

            // Force a location re-check, but keep _ambientPlaying/_currentCategory
            // so the same paused town/world track is kept if context is unchanged.
            _lastLocationFormID = 0;
            _lastCellFormID = 0;
        }
    }

    std::string AmbientDetector::ResolveCategory() const {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return "";

        auto* cell = player->GetParentCell();
        if (!cell) return "";

        if (auto* loc = player->GetCurrentLocation()) {
            bool interior = cell->IsInteriorCell();

            if (loc->HasKeywordString("LocTypeInn") || loc->HasKeywordString("LocTypeTavern")) return "Inns";
            if (loc->HasKeywordString("LocTypeShop") || loc->HasKeywordString("LocTypeMerchant")) return "Shops";
            if (loc->HasKeywordString("LocTypeDungeon")) return "Dungeons";
            if (loc->HasKeywordString("LocTypeCity")) {
                if (!interior) {
                    auto* ws = cell->GetRuntimeData().worldSpace;
                    if (ws) {
                        const char* edid = ws->GetFormEditorID();
                        std::string wsName = edid ? edid : "";
                        if (wsName == "Tamriel") {
                            // Outside the city walls: wilderness/exploration.
                            return "Exploration";
                        }
                    }
                    return "Cities";
                }
                return "";
            }
            if (loc->HasKeywordString("LocTypeTown")) {
                if (!interior) return "Towns";
                return "";
            }
            if (!interior) return "Exploration";
            return "";
        }

        if (!cell->IsInteriorCell()) return "Exploration";

        const char* cellName = cell->GetName();
        std::string name = cellName ? cellName : "";
        std::string lower = ToLower(name);
        if (lower.find("inn") != std::string::npos || lower.find("tavern") != std::string::npos || lower.find("mare") != std::string::npos) return "Inns";
        if (lower.find("shop") != std::string::npos || lower.find("store") != std::string::npos) return "Shops";

        return "";
    }

    void AmbientDetector::CheckNow() {
        if (LoadGate::IsGameLoadingOrSettling()) {
            return;
        }

        // External scene pause (OStim) must be handled before any combat, boss,
        // town, inn or exploration logic. While a scene is active we return early
        // so world music cannot restart or override the paused track.
        HandleOStimSceneState();

        // Periodic external/MTD music scan (independent of DMF start/resume).
        HandleExternalMusicCompatibility();

        if (!UI::Settings.enabled) return;
        if (Audio::AudioEngine::GetSingleton().IsScenePaused()) {
            return;
        }

        const bool focusRegained = Audio::AudioEngine::GetSingleton().ConsumeFocusRegainedEvent();
        auto* combatDetector = DynamicBossMusic::Combat::MusicDetector::GetSingleton();
        combatDetector->ValidateActiveBosses();
        if (focusRegained && UI::Settings.enableCombatMusic) {
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (player && player->IsInCombat()) {
                combatDetector->SuppressVanillaCombatMusic();
            }
        }

        if (LoadGate::ConsumePostLoadResync()) {
            HandleExternalMusicCompatibility();
            if (UI::Settings.enabled && UI::Settings.enableCombatMusic &&
                !ShouldDeferCombatMusicForExternal()) {
                combatDetector->RescanAndSyncCombatNow();
            } else {
                combatDetector->ValidateActiveBosses();
            }
            // Continue into normal ambient sync below.
        }

        if (UI::Settings.enableAmbient != _wasEnabled) {
            _wasEnabled = UI::Settings.enableAmbient;
            _lastLocationFormID = 0;
            _lastCellFormID = 0;
            if (!UI::Settings.enableAmbient) {
                StopCurrent();
                return;
            }
        }
        if (!UI::Settings.enableAmbient) return;

        if (DynamicBossMusic::Combat::MusicDetector::GetSingleton()->IsEncounterActive()) {
            _ambientPlaying = false;
            _currentCategory = "None";
            _pendingCategory.clear();
            _pendingCategorySince = {};
            _lastLocationFormID = 0;
            return;
        }

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return;

        if (auto* ui = RE::UI::GetSingleton()) {
            if (ui->IsMenuOpen("Loading Menu") || ui->IsMenuOpen("Main Menu")) {
                _lastLocationFormID = 0;
                return;
            }
        }

        if (player->IsInCombat()) {
            // Snapshot ambient once before combat interruption (boss or regular
            // combat). Do not overwrite the saved cursor during the fade-out.
            auto& engine = Audio::AudioEngine::GetSingleton();
            if (_ambientPlaying) {
                engine.SnapshotAmbientResume("");
            }

            if (DynamicBossMusic::Combat::MusicDetector::GetSingleton()->IsEncounterActive()) {
                _ambientPlaying = false;
                _currentCategory = "None";
                _lastLocationFormID = 0;
                return;
            }
            if (_ambientPlaying) {
                // Stop ambient playback but keep resume snapshot.
                Audio::AudioEngine::GetSingleton().Stop(UI::Settings.combatAmbientFadeDuration);
                _ambientPlaying = false;
                _currentCategory = "None";
                _pendingCategory.clear();
                _pendingCategorySince = {};
            }
            _lastLocationFormID = 0;
            _lastCellFormID = 0;
            return;
        }

        if (ShouldYieldToExternalMusic()) {
            _lastLocationFormID = 0;
            _lastCellFormID = 0;
            _pendingCategory.clear();
            _pendingCategorySince = {};
            return;
        }

        if (IsSpecialSceneMenuOpen()) {
            if (_ambientPlaying) StopCurrent();
            return;
        }

        auto* cell = player->GetParentCell();
        if (!cell) return;

        auto* loc = player->GetCurrentLocation();
        RE::FormID locId = loc ? loc->GetFormID() : cell->GetFormID();
        if (locId == _lastLocationFormID && cell->GetFormID() == _lastCellFormID && _ambientPlaying && Audio::AudioEngine::GetSingleton().IsPlaying()) {
            return;
        }
        _lastLocationFormID = locId;
        _lastCellFormID = cell->GetFormID();

        std::string category = ResolveCategory();
        if (category.empty()) {
            if (_ambientPlaying || _currentCategory != "None") {
                SKSE::log::info("[DMF Ambient] switch: {} -> None (no category)", _currentCategory);
            }
            Audio::AudioEngine::GetSingleton().OnAmbientCategoryChanged("");
            Audio::AudioEngine::GetSingleton().Stop(UI::Settings.combatAmbientFadeDuration);
            _currentCategory = "None";
            _pendingCategory.clear();
            _pendingCategorySince = {};
            _ambientPlaying = false;
            return;
        }

        auto hasEnabledTracks = [](const std::string& cat) {
            return Audio::AudioEngine::GetSingleton().HasEnabledTracksForCategory(cat);
        };

        // Towns falls back to Cities for users who keep all town music in the
        // legacy Cities folder. Exploration only plays when tracks exist.
        if (category == "Towns" && !hasEnabledTracks(category) && hasEnabledTracks("Cities")) {
            category = "Cities";
        }

        if (!hasEnabledTracks(category)) {
            if (_ambientPlaying || _currentCategory != "None") {
                SKSE::log::info("[DMF Ambient] switch: {} -> None (no enabled tracks for {})", _currentCategory, category);
            }
            Audio::AudioEngine::GetSingleton().OnAmbientCategoryChanged("");
            if (Audio::AudioEngine::GetSingleton().IsPlaying()) {
                Audio::AudioEngine::GetSingleton().Stop(UI::Settings.combatAmbientFadeDuration);
            }
            _currentCategory = "None";
            _pendingCategory.clear();
            _pendingCategorySince = {};
            _ambientPlaying = false;
            return;
        }

        // All enabled tracks in this category recently failed and are cooling
        // down. Do not retry every 500 ms tick; wait for a cooldown to expire or
        // for the category/pool to change.
        if (!Audio::AudioEngine::GetSingleton().HasPlayableTracksForCategory(category)) {
            const bool categoryChanged = (_currentCategory != category);
            if (categoryChanged) {
                SKSE::log::info("[DMF Ambient] switch: {} -> {} (no playable tracks; waiting)", _currentCategory, category);
            }
            _currentCategory = category;
            _pendingCategory.clear();
            _pendingCategorySince = {};
            _ambientPlaying = false;
            if (categoryChanged && Audio::AudioEngine::GetSingleton().IsPlaying()) {
                Audio::AudioEngine::GetSingleton().Stop(UI::Settings.combatAmbientFadeDuration);
            }
            return;
        }

        // Bugfix: do not retrigger/restart when the same ambient category is
        // already playing (including on cell changes within the same zone).
        if (category == _currentCategory && Audio::AudioEngine::GetSingleton().IsPlaying() &&
            Audio::AudioEngine::GetSingleton().IsCurrentAmbient()) {
            _ambientPlaying = true;
            _pendingCategory.clear();
            _pendingCategorySince = {};
            return;
        }

        // If we have a saved ambient resume for this same category (e.g. after regular combat),
        // resume instead of starting a new random track.
        if (Audio::AudioEngine::GetSingleton().TryResumeAmbient(category, UI::Settings.combatAmbientFadeDuration)) {
            if (_currentCategory != category) {
                SKSE::log::info("[DMF Ambient] switch: {} -> {} (resume)", _currentCategory, category);
            }
            _currentCategory = category;
            _ambientPlaying = true;
            _pendingCategory.clear();
            _pendingCategorySince = {};
            return;
        }

        // Category changed (e.g. city -> dungeon): debounce border thrash before switching.
        const bool categoryChanged = (category != _currentCategory);
        const bool currentlyPlayingAmbient = Audio::AudioEngine::GetSingleton().IsPlaying() &&
            Audio::AudioEngine::GetSingleton().IsCurrentAmbient();
        if (categoryChanged && currentlyPlayingAmbient && !_currentCategory.empty() && _currentCategory != "None") {
            const auto now = std::chrono::steady_clock::now();
            constexpr auto kCategorySwitchDelay = std::chrono::milliseconds(2000);
            if (_pendingCategory != category) {
                _pendingCategory = category;
                _pendingCategorySince = now;
                SKSE::log::info("[DMF Ambient] category candidate: {} -> {} (waiting {:.1f}s)", _currentCategory, category, 2.0f);
                return;
            }
            if (_pendingCategorySince.time_since_epoch().count() == 0 || (now - _pendingCategorySince) < kCategorySwitchDelay) {
                return;
            }
        }

        if (categoryChanged) {
            Audio::AudioEngine::GetSingleton().OnAmbientCategoryChanged(category);
            SKSE::log::info("[DMF Ambient] switch: {} -> {}", _currentCategory.empty() ? "None" : _currentCategory, category);
        }

        _pendingCategory.clear();
        _pendingCategorySince = {};
        _currentCategory = category;
        _ambientPlaying = true;
        Audio::AudioEngine::GetSingleton().PlayRandomFromCategory(category, UI::Settings.combatAmbientFadeDuration, true);
    }

    void AmbientDetector::PollLoop() {
        while (_running) {
            // Poll frequently so OStim scene start/end is reflected quickly.
            std::this_thread::sleep_for(std::chrono::milliseconds(500));

            auto* task = SKSE::GetTaskInterface();
            if (!task) continue;
            task->AddTask([this]() { CheckNow(); });
        }
    }

    void AmbientDetector::NotifySettingChanged() {
        _wasEnabled = UI::Settings.enableAmbient;
        _lastCellFormID = 0;
        _lastLocationFormID = 0;
        _currentCategory = "None";
        _pendingCategory.clear();
        _pendingCategorySince = {};
        if (!UI::Settings.enableAmbient) {
            StopCurrent();
        } else {
            auto* task = SKSE::GetTaskInterface();
            if (task) task->AddTask([this]() { CheckNow(); });
        }
    }

    void AmbientDetector::ResetOStimSceneState() {
        _ostimSceneActive = false;
        _isPausedByExternalScene = false;
        _ostimSceneFactionScanned = false;
        _ostimSceneFactions.clear();
    }

}