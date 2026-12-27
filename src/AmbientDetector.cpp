#include "AmbientDetector.h"
#include "AudioEngine.h"
#include "MusicDetector.h"
#include "MenuUI.h"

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
        _ambientPlaying = false;
        _lastLocationFormID = 0;
        _lastCellFormID = 0;
        Audio::AudioEngine::GetSingleton().Stop(UI::Settings.combatAmbientFadeDuration);
        Audio::AudioEngine::GetSingleton().ClearAmbientResume();
    }

    void AmbientDetector::ResetState() {
        _lastCellFormID = 0;
        _lastLocationFormID = 0;
        _currentCategory = "None";
        _ambientPlaying = false;
    }

    void AmbientDetector::RevalidateActivePlayback() {
        if (!UI::Settings.enabled || !UI::Settings.enableAmbient) return;
        if (DynamicBossMusic::Combat::MusicDetector::GetSingleton()->IsBossActive()) return;

        auto& engine = Audio::AudioEngine::GetSingleton();
        if (!engine.IsPlaying() || !engine.IsCurrentAmbient()) return;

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

    void AmbientDetector::HandleExternalMusicCompatibility() {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return;

        // During combat/boss, don't interfere
        if (DynamicBossMusic::Combat::MusicDetector::GetSingleton()->IsBossActive()) return;
        if (player->IsInCombat()) return;

        // Special scene menus (OStim handled by dedicated scene-pause integration when installed)
        bool specialMenuOpen = false;
        if (auto* ui = RE::UI::GetSingleton()) {
            const bool ostimMenu = ui->IsMenuOpen("OStim") || ui->IsMenuOpen("OStimSceneMenu") || ui->IsMenuOpen("OStimAlignMenu");
            specialMenuOpen = (ostimMenu && !(_ostimInstalled && UI::Settings.autoPauseOStim))
                || ui->IsMenuOpen("Crafting") || ui->IsMenuOpen("Lockpicking") || ui->IsMenuOpen("Map Menu");
        }
        if (specialMenuOpen) {
            if (_ambientPlaying) StopCurrent();
            return;
        }

        bool highPriorityExternal = false;
        if (auto* dh = RE::TESDataHandler::GetSingleton()) {
            for (auto* mt : dh->GetFormArray<RE::BGSMusicType>()) {
                if (!mt) continue;
                if (mt->typeStatus != RE::BSIMusicType::MUSIC_STATUS::kPlaying) continue;

                const char* edid = mt->GetFormEditorID();
                std::string id = ToLower(edid ? edid : "");

                // Skip combat/boss music types entirely
                if (id.find("combat") != std::string::npos || id.find("boss") != std::string::npos) {
                    if (DynamicBossMusic::Combat::MusicDetector::GetSingleton()->IsBossActive()) {
                        mt->DoFinish(true);
                    }
                    continue;
                }

                bool isHighPriority = (mt->priority <= 20) ||
                    (id.find("bard") != std::string::npos) ||
                    (id.find("ostim") != std::string::npos) ||
                    (id.find("quest") != std::string::npos) ||
                    (id.find("levelup") != std::string::npos);

                if (isHighPriority) {
                    highPriorityExternal = true;
                    if (_ambientPlaying) {
                        Audio::AudioEngine::GetSingleton().SetPaused(true, 0.2f);
                    }
                } else {
                    // Low-priority vanilla/overhaul ambient music: suppress if our ambient is playing
                    if (_ambientPlaying && Audio::AudioEngine::GetSingleton().IsPlaying()) {
                        mt->DoFinish(true);
                    }
                }
            }
        }

        // If no high-priority external music, resume our ambient if paused
        if (!highPriorityExternal && _ambientPlaying && !Audio::AudioEngine::GetSingleton().IsPlaying()) {
            Audio::AudioEngine::GetSingleton().SetPaused(false, 0.5f);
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
        // External scene pause (OStim) must be handled before any combat, boss,
        // town, inn or exploration logic. While a scene is active we return early
        // so world music cannot restart or override the paused track.
        HandleOStimSceneState();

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

        if (DynamicBossMusic::Combat::MusicDetector::GetSingleton()->IsBossActive()) {
            _ambientPlaying = false;
            _currentCategory = "None";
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

            if (DynamicBossMusic::Combat::MusicDetector::GetSingleton()->IsBossActive()) {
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
            }
            _lastLocationFormID = 0;
            _lastCellFormID = 0;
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
            Audio::AudioEngine::GetSingleton().OnAmbientCategoryChanged("");
            Audio::AudioEngine::GetSingleton().Stop(UI::Settings.combatAmbientFadeDuration);
            _currentCategory = "None";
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
            Audio::AudioEngine::GetSingleton().OnAmbientCategoryChanged("");
            if (Audio::AudioEngine::GetSingleton().IsPlaying()) {
                Audio::AudioEngine::GetSingleton().Stop(UI::Settings.combatAmbientFadeDuration);
            }
            _currentCategory = "None";
            _ambientPlaying = false;
            return;
        }

        // All enabled tracks in this category recently failed and are cooling
        // down. Do not retry every 500 ms tick; wait for a cooldown to expire or
        // for the category/pool to change.
        if (!Audio::AudioEngine::GetSingleton().HasPlayableTracksForCategory(category)) {
            const bool categoryChanged = (_currentCategory != category);
            _currentCategory = category;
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
            return;
        }

        // If we have a saved ambient resume for this same category (e.g. after regular combat),
        // resume instead of starting a new random track.
        if (Audio::AudioEngine::GetSingleton().TryResumeAmbient(category, UI::Settings.combatAmbientFadeDuration)) {
            _currentCategory = category;
            _ambientPlaying = true;
            return;
        }

        // Category changed (e.g. city -> dungeon): clear any stale resume for old category.
        if (category != _currentCategory) {
            Audio::AudioEngine::GetSingleton().OnAmbientCategoryChanged(category);
        }

        _currentCategory = category;
        _ambientPlaying = true;
        Audio::AudioEngine::GetSingleton().PlayRandomFromCategory(category, UI::Settings.combatAmbientFadeDuration, true);

        HandleExternalMusicCompatibility();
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