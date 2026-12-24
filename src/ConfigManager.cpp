#include "ConfigManager.h"
#include "MenuUI.h"
#include "AudioEngine.h"
#include "MusicDetector.h"
#include "AmbientDetector.h"

#include <nlohmann/json.hpp>
#include <fstream>
#include <filesystem>
#include <algorithm>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace DynamicBossMusic::Config {

    static const fs::path kConfigPath = fs::path("Data") / "SKSE" / "Plugins" / "DynamicBossMusic.json";
    static const fs::path kOverridesPath = fs::path("Data") / "SKSE" / "Plugins" / "DynamicMusicFramework" / "boss_overrides.json";

    static void LoadOverridesJson() {
        UI::Overrides.clear();
        std::error_code ec;
        if (!fs::exists(kOverridesPath, ec)) return;
        try {
            std::ifstream f(kOverridesPath);
            if (!f.is_open()) return;
            json j; f >> j;
            if (!j.contains("overrides") || !j["overrides"].is_object()) return;
            for (auto it = j["overrides"].begin(); it != j["overrides"].end(); ++it) {
                UI::BossMusicOverride ov;
                ov.formKey = it.key();
                const auto& v = it.value();
                if (v.is_object()) {
                    ov.name = v.value("name", "");
                    ov.editorId = v.value("editorId", "");
                    if (v.contains("phase1") && v["phase1"].is_array()) {
                        for (const auto& t : v["phase1"]) if (t.is_string()) ov.phase1.push_back(Audio::AudioEngine::NormalizeTrackRef(t.get<std::string>()));
                    }
                    if (v.contains("phase2") && v["phase2"].is_array()) {
                        for (const auto& t : v["phase2"]) if (t.is_string()) ov.phase2.push_back(Audio::AudioEngine::NormalizeTrackRef(t.get<std::string>()));
                    }
                    ov.assignedCategory = v.value("assignedCategory", "");
                    ov.assignedTrack = Audio::AudioEngine::NormalizeTrackRef(v.value("assignedTrack", ""));
                }
                if (!ov.formKey.empty()) UI::Overrides.push_back(std::move(ov));
            }
        } catch (...) {}
    }

    static void SaveOverridesJson() {
        try {
            std::error_code ec;
            fs::create_directories(kOverridesPath.parent_path(), ec);
            json root;
            root["version"] = 1;
            json ovs = json::object();
            for (const auto& ov : UI::Overrides) {
                if (ov.formKey.empty()) continue;
                if (ov.phase1.empty() && ov.phase2.empty() && ov.assignedCategory.empty() && ov.assignedTrack.empty()) continue;
                json o;
                o["name"] = ov.name;
                o["editorId"] = ov.editorId;
                o["phase1"] = json::array();
                for (const auto& t : ov.phase1) o["phase1"].push_back(Audio::AudioEngine::NormalizeTrackRef(t));
                o["phase2"] = json::array();
                for (const auto& t : ov.phase2) o["phase2"].push_back(Audio::AudioEngine::NormalizeTrackRef(t));
                if (!ov.assignedCategory.empty()) o["assignedCategory"] = ov.assignedCategory;
                if (!ov.assignedTrack.empty()) o["assignedTrack"] = ov.assignedTrack;
                ovs[ov.formKey] = o;
            }
            root["overrides"] = ovs;
            std::ofstream f(kOverridesPath);
            if (f.is_open()) f << root.dump(4);
        } catch (...) {}
    }

    void Load() {
        if (!fs::exists(kConfigPath)) {
            Save();
        } else {
            try {
                std::ifstream file(kConfigPath);
                if (file.is_open()) {
                    json j; file >> j;
                    if (j.contains("enabled")) UI::Settings.enabled = j["enabled"].get<bool>();
                    if (j.contains("enableCombatMusic")) UI::Settings.enableCombatMusic = j["enableCombatMusic"].get<bool>();
                    if (j.contains("masterVolume")) UI::Settings.masterVolume = j["masterVolume"].get<float>();
                    // Backward compat: old configs only had masterVolume.
                    if (j.contains("combatVolume")) UI::Settings.combatVolume = j["combatVolume"].get<float>();
                    else if (j.contains("masterVolume")) UI::Settings.combatVolume = 1.0f;
                    if (j.contains("ambientVolume")) UI::Settings.ambientVolume = j["ambientVolume"].get<float>();
                    else if (j.contains("masterVolume")) UI::Settings.ambientVolume = 1.0f;
                    if (j.contains("fadeDuration")) UI::Settings.fadeDuration = j["fadeDuration"].get<float>();
                    if (j.contains("combatAmbientFadeDuration")) UI::Settings.combatAmbientFadeDuration = j["combatAmbientFadeDuration"].get<float>();
                    if (j.contains("muteVanillaCombat")) UI::Settings.muteVanillaCombat = j["muteVanillaCombat"].get<bool>();
                    if (j.contains("enablePhase2")) UI::Settings.enablePhase2 = j["enablePhase2"].get<bool>();
                    if (j.contains("phase2HealthThreshold")) UI::Settings.phase2HealthThreshold = j["phase2HealthThreshold"].get<float>();
                    if (j.contains("randomizeTracks")) UI::Settings.randomizeTracks = j["randomizeTracks"].get<bool>();
                    if (j.contains("enableAmbient")) UI::Settings.enableAmbient = j["enableAmbient"].get<bool>();
                    if (j.contains("autoPauseOStim")) UI::Settings.autoPauseOStim = j["autoPauseOStim"].get<bool>();
                    if (j.contains("disabledTracks") && j["disabledTracks"].is_array()) {
                        UI::DisabledTracks.clear();
                        for (const auto& t : j["disabledTracks"]) UI::DisabledTracks.insert(t.get<std::string>());
                    }
                    if (j.contains("libraryAssignments") && j["libraryAssignments"].is_object()) {
                        UI::LibraryAssignments.clear();
                        for (auto it = j["libraryAssignments"].begin(); it != j["libraryAssignments"].end(); ++it) {
                            std::string ref = Audio::AudioEngine::NormalizeTrackRef(it.key());
                            if (ref.empty()) continue;
                            std::vector<std::string> cats;
                            if (it.value().is_array()) {
                                for (const auto& c : it.value()) {
                                    if (!c.is_string()) continue;
                                    std::string cat = c.get<std::string>();
                                    if (cat.empty() || cat == "Library") continue;
                                    if (std::find(cats.begin(), cats.end(), cat) == cats.end()) cats.push_back(cat);
                                }
                            }
                            if (!cats.empty()) UI::LibraryAssignments[ref] = std::move(cats);
                        }
                    }

                    // Legacy migration source (old config had overrides array)
                    std::error_code ec;
                    if (!fs::exists(kOverridesPath, ec) && j.contains("overrides") && j["overrides"].is_array()) {
                        UI::Overrides.clear();
                        for (const auto& item : j["overrides"]) {
                            UI::BossMusicOverride ov;
                            ov.name = item.value("bossName", item.value("name", ""));
                            ov.editorId = item.value("editorId", "");
                            ov.formKey = item.value("formKey", "");
                            ov.assignedCategory = item.value("assignedCategory", "");
                            ov.assignedTrack = Audio::AudioEngine::NormalizeTrackRef(item.value("assignedTrack", ""));
                            // convert old name-only/category override to formKey-less legacy entry only if formKey exists
                            if (!ov.formKey.empty() || !ov.name.empty()) UI::Overrides.push_back(std::move(ov));
                        }
                    }
                }
            } catch (...) {}
        }

        std::error_code ec;
        if (fs::exists(kOverridesPath, ec)) {
            LoadOverridesJson();
        } else if (!UI::Overrides.empty()) {
            SaveOverridesJson();
        }

        Audio::AudioEngine::GetSingleton().SetMasterVolume(UI::Settings.masterVolume, UI::Settings.combatVolume, UI::Settings.ambientVolume);
    }

    void Save() {
        try {
            std::error_code ec;
            fs::create_directories(kConfigPath.parent_path(), ec);
            json j;
            j["enabled"] = UI::Settings.enabled;
            j["enableCombatMusic"] = UI::Settings.enableCombatMusic;
            j["masterVolume"] = UI::Settings.masterVolume;
            j["combatVolume"] = UI::Settings.combatVolume;
            j["ambientVolume"] = UI::Settings.ambientVolume;
            j["fadeDuration"] = UI::Settings.fadeDuration;
            j["combatAmbientFadeDuration"] = UI::Settings.combatAmbientFadeDuration;
            j["muteVanillaCombat"] = UI::Settings.muteVanillaCombat;
            j["enablePhase2"] = UI::Settings.enablePhase2;
            j["phase2HealthThreshold"] = UI::Settings.phase2HealthThreshold;
            j["randomizeTracks"] = UI::Settings.randomizeTracks;
            j["enableAmbient"] = UI::Settings.enableAmbient;
            j["autoPauseOStim"] = UI::Settings.autoPauseOStim;
            json disabledArr = json::array();
            for (const auto& t : UI::DisabledTracks) disabledArr.push_back(t);
            j["disabledTracks"] = disabledArr;
            json libAssign = json::object();
            for (const auto& [ref, cats] : UI::LibraryAssignments) {
                if (cats.empty()) continue;
                std::string nr = Audio::AudioEngine::NormalizeTrackRef(ref);
                if (nr.empty()) continue;
                json arr = json::array();
                for (const auto& c : cats) {
                    if (!c.empty() && c != "Library") arr.push_back(c);
                }
                if (!arr.empty()) libAssign[nr] = arr;
            }
            j["libraryAssignments"] = libAssign;
            std::ofstream file(kConfigPath);
            if (file.is_open()) file << j.dump(4);
        } catch (...) {}

        SaveOverridesJson();

        // Revalidate live playback and saved ambient resume state against the
        // assignment/track state that was just persisted.
        Audio::AudioEngine::GetSingleton().PruneAmbientResumeForAssignments();
        Combat::MusicDetector::GetSingleton()->RevalidateActivePlayback();
        Ambient::AmbientDetector::GetSingleton()->RevalidateActivePlayback();
    }
}
