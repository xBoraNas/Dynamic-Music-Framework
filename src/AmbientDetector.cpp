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
    }

    void AmbientDetector::ResetState() {
        _lastCellFormID = 0;
        _lastLocationFormID = 0;
        _currentCategory = "None";
        _ambientPlaying = false;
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
                std::string id = edid ? edid : "";

                // Skip combat/boss music types entirely
                if (id.find("Combat") != std::string::npos || id.find("Boss") != std::string::npos) {
                    if (DynamicBossMusic::Combat::MusicDetector::GetSingleton()->IsBossActive()) {
                        mt->DoFinish(true);
                    }
                    continue;
                }

                bool isHighPriority = (mt->priority <= 20) ||
                    (id.find("Bard") != std::string::npos) ||
                    (id.find("OStim") != std::string::npos) ||
                    (id.find("Quest") != std::string::npos) ||
                    (id.find("LevelUp") != std::string::npos);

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
        _lastCellFormID = 0;
        _lastLocationFormID = 0;
        _currentCategory = "None";
        _ambientPlaying = false;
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

        DynamicBossMusic::Combat::MusicDetector::GetSingleton()->ValidateActiveBosses();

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
            if (DynamicBossMusic::Combat::MusicDetector::GetSingleton()->IsBossActive()) {
                _ambientPlaying = false;
                _currentCategory = "None";
                _lastLocationFormID = 0;
                return;
            }
            if (_ambientPlaying) {
                StopCurrent();
            }
            _lastLocationFormID = 0;
            _lastCellFormID = 0;
            _ambientPlaying = false;
            _currentCategory = "None";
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
            Audio::AudioEngine::GetSingleton().Stop(UI::Settings.combatAmbientFadeDuration);
            _currentCategory = "None";
            _ambientPlaying = false;
            return;
        }

        auto hasEnabledTracks = [](const std::string& cat) {
            auto it = UI::CategoryTracks.find(cat);
            if (it == UI::CategoryTracks.end()) return false;
            for (const auto& t : it->second) {
                if (UI::DisabledTracks.count(cat + "|" + t) == 0) return true;
            }
            return false;
        };

        // Towns falls back to Cities for users who keep all town music in the
        // legacy Cities folder. Exploration only plays when tracks exist.
        if (category == "Towns" && !hasEnabledTracks(category) && hasEnabledTracks("Cities")) {
            category = "Cities";
        }

        if (!hasEnabledTracks(category)) {
            if (Audio::AudioEngine::GetSingleton().IsPlaying()) {
                Audio::AudioEngine::GetSingleton().Stop(UI::Settings.combatAmbientFadeDuration);
            }
            _currentCategory = "None";
            _ambientPlaying = false;
            return;
        }

        if (category == _currentCategory && _ambientPlaying && Audio::AudioEngine::GetSingleton().IsPlaying()) {
            return;
        }

        _currentCategory = category;
        _ambientPlaying = true;
        Audio::AudioEngine::GetSingleton().PlayRandomFromCategory(category, UI::Settings.combatAmbientFadeDuration);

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