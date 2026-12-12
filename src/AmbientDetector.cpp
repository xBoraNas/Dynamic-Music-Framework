#include "AmbientDetector.h"
#include "AudioEngine.h"
#include "MusicDetector.h"
#include "MenuUI.h"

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

        for (auto* faction : _ostimSceneFactions) {
            if (faction && player->IsInFaction(faction)) {
                return true;
            }
        }

        // Fallback: if we couldn't identify a faction, detect common OStim scene menus.
        if (_ostimSceneFactions.empty()) {
            if (auto* ui = RE::UI::GetSingleton()) {
                return ui->IsMenuOpen("OStimSceneMenu") || ui->IsMenuOpen("OStimAlignMenu");
            }
        }

        return false;
    }

    void AmbientDetector::HandleOStimSceneState() {
        if (!_ostimInstalled) return;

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
                    std::string edid = edidRaw ? edidRaw : "";
                    std::string lower = ToLower(edid);
                    // Common OStim scene factions (e.g. OStimActorCountFaction). Keep heuristic narrow.
                    if (lower.find("ostim") != std::string::npos &&
                        (lower.find("actor") != std::string::npos || lower.find("scene") != std::string::npos || lower.find("acting") != std::string::npos)) {
                        _ostimSceneFactions.push_back(faction);
                    }
                }
            }
            // As a fallback, try known editor IDs directly.
            if (_ostimSceneFactions.empty()) {
                if (auto* f = RE::TESForm::LookupByEditorID<RE::TESFaction>("OStimActorCountFaction")) {
                    _ostimSceneFactions.push_back(f);
                }
            }
        }

        const bool settingEnabled = UI::Settings.autoPauseOStim;

        // If user disabled mid-scene while paused, resume immediately.
        if (!settingEnabled) {
            if (_ostimSceneActive) {
                _ostimSceneActive = false;
                if (Audio::AudioEngine::GetSingleton().IsScenePaused()) {
                    Audio::AudioEngine::GetSingleton().SetScenePaused(false, 0.8f);
                    // Re-evaluate context now that scene pause is cleared.
                    _lastLocationFormID = 0;
                    _lastCellFormID = 0;
                }
            }
            return;
        }

        const bool inScene = IsPlayerInOStimScene();
        if (inScene && !_ostimSceneActive) {
            _ostimSceneActive = true;
            Audio::AudioEngine::GetSingleton().SetScenePaused(true, 0.8f);
        } else if (!inScene && _ostimSceneActive) {
            _ostimSceneActive = false;

            bool combatOrBoss = false;
            if (auto* player = RE::PlayerCharacter::GetSingleton()) {
                combatOrBoss = player->IsInCombat() || DynamicBossMusic::Combat::MusicDetector::GetSingleton()->IsBossActive();
            }

            if (Audio::AudioEngine::GetSingleton().IsScenePaused()) {
                if (combatOrBoss) {
                    // Context changed to combat/boss during scene: drop paused ambient track.
                    Audio::AudioEngine::GetSingleton().ResetScenePause();
                    Audio::AudioEngine::GetSingleton().Stop(UI::Settings.combatAmbientFadeDuration);
                } else {
                    Audio::AudioEngine::GetSingleton().SetScenePaused(false, 0.8f);
                }
            }

            // Force ambient/combat context re-evaluation on next checks.
            _lastLocationFormID = 0;
            _lastCellFormID = 0;
            _ambientPlaying = false;
            _currentCategory = "None";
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
                            // Sur disi kirsal alan: sehirl muzigini sonlandir
                            return "";
                        }
                    }
                    return "Cities";
                }
                return "";
            }
            if (loc->HasKeywordString("LocTypeTown")) {
                if (!interior) return "Cities";
                return "";
            }
            return "";
        }

        if (!cell->IsInteriorCell()) return "";

        const char* cellName = cell->GetName();
        std::string name = cellName ? cellName : "";
        std::string lower = ToLower(name);
        if (lower.find("inn") != std::string::npos || lower.find("tavern") != std::string::npos || lower.find("mare") != std::string::npos) return "Inns";
        if (lower.find("shop") != std::string::npos || lower.find("store") != std::string::npos) return "Shops";

        return "";
    }

    void AmbientDetector::CheckNow() {
        DynamicBossMusic::Combat::MusicDetector::GetSingleton()->ValidateActiveBosses();

        if (!UI::Settings.enabled) return;

        HandleOStimSceneState();
        if (Audio::AudioEngine::GetSingleton().IsScenePaused()) {
            return;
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

        bool hasEnabled = false;
        if (UI::CategoryTracks.count(category) > 0) {
            for (const auto& t : UI::CategoryTracks[category]) {
                std::string key = category + "|" + t;
                if (UI::DisabledTracks.count(key) == 0) { hasEnabled = true; break; }
            }
        }
        if (!hasEnabled) {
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
            std::this_thread::sleep_for(std::chrono::seconds(2));
            if (!UI::Settings.enabled) continue;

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
        _ostimSceneFactionScanned = false;
        _ostimSceneFactions.clear();
    }

}