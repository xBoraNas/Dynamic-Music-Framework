#include "ConfigManager.h"
#include "AudioEngine.h"
#include "MusicDetector.h"
#include "AmbientDetector.h"

#include <SKSE/SKSE.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <unordered_set>

#ifdef _WIN32
#include <Windows.h>
#endif

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace DynamicBossMusic::Config {

    static const fs::path kConfigPath = fs::path("Data") / "SKSE" / "Plugins" / "DynamicBossMusic.json";
    static const fs::path kPluginDataDir = fs::path("Data") / "SKSE" / "Plugins" / "DynamicMusicFramework";
    static const fs::path kOverridesPath = kPluginDataDir / "boss_overrides.json";
    static const fs::path kPresetsDir = kPluginDataDir / "Presets";
    static const fs::path kExportsDir = kPluginDataDir / "Exports";

    // Effective merged state: user config always takes precedence over enabled
    // presets; enabled presets resolve in ascending priority (higher wins).
    struct RuleOwner {
        bool fromUser = false;
        const UI::PresetDefinition* preset = nullptr;
    };
    static std::vector<UI::PluginRule> gEffectivePluginRules;
    static std::vector<UI::BossMusicOverride> gEffectiveNpcOverrides;
    static std::unordered_map<std::string, std::vector<std::string>> gPresetCategoryAdditions;
    static std::unordered_map<std::string, RuleOwner> gPluginRuleWinners;
    static std::unordered_map<std::string, RuleOwner> gNpcOverrideWinners;

    struct ImportedBackup {
        std::vector<UI::BossMusicOverride> npcOverrides;
        std::vector<UI::PluginRule> pluginRules;
        std::unordered_map<std::string, std::vector<std::string>> libraryAssignments;
        std::set<std::string> disabledTracks;
        std::map<std::string, bool> presetStates;
        bool hasCategoryAssignments = false;
        bool hasSettings = false;
        json settings;
    };

    static std::string ToLowerAscii(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    }

    static std::string TrimAscii(const std::string& s) {
        size_t begin = 0;
        while (begin < s.size() && std::isspace(static_cast<unsigned char>(s[begin]))) ++begin;
        size_t end = s.size();
        while (end > begin && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
        return s.substr(begin, end - begin);
    }

    static bool EqualsIgnoreCase(const std::string& a, const std::string& b) {
        return ToLowerAscii(a) == ToLowerAscii(b);
    }

    static std::string PathToUtf8(const fs::path& p) {
        auto u8 = p.u8string();
        std::string out;
        out.reserve(u8.size());
        for (auto c : u8) out.push_back(static_cast<char>(c));
        return out;
    }

        static bool ReadTextFileUtf8(const fs::path& path, std::string& content, std::string* error = nullptr) {
        content.clear();
#ifdef _WIN32
        HANDLE handle = ::CreateFileW(path.wstring().c_str(), GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            const DWORD winErr = ::GetLastError();
            if (error) {
                std::error_code ec(static_cast<int>(winErr), std::system_category());
                *error = "cannot open file (Win32 error " + std::to_string(winErr) + ": " + ec.message() + ")";
            }
            return false;
        }
        char buffer[64 * 1024];
        for (;;) {
            DWORD read = 0;
            if (!::ReadFile(handle, buffer, static_cast<DWORD>(sizeof(buffer)), &read, nullptr)) {
                const DWORD winErr = ::GetLastError();
                ::CloseHandle(handle);
                if (error) {
                    std::error_code ec(static_cast<int>(winErr), std::system_category());
                    *error = "failed to read file (Win32 error " + std::to_string(winErr) + ": " + ec.message() + ")";
                }
                return false;
            }
            if (read == 0) break;
            content.append(buffer, static_cast<std::size_t>(read));
        }
        ::CloseHandle(handle);
#else
        std::ifstream f(path, std::ios::binary);
        if (!f.is_open()) {
            if (error) *error = "cannot open file";
            return false;
        }
        content.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (f.bad()) {
            if (error) *error = "failed while reading file";
            return false;
        }
#endif
        // Strip UTF-8 BOM if present.
        if (content.size() >= 3 &&
            static_cast<unsigned char>(content[0]) == 0xEF &&
            static_cast<unsigned char>(content[1]) == 0xBB &&
            static_cast<unsigned char>(content[2]) == 0xBF) {
            content.erase(0, 3);
        }
        return true;
    }

    static bool WriteJsonAtomic(const fs::path& dest, const json& j, std::string& error) {
        try {
            std::error_code ec;
            if (!dest.parent_path().empty()) fs::create_directories(dest.parent_path(), ec);
            fs::path tmp = dest;
            tmp += ".tmp";
            {
                std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
                if (!f.is_open()) {
                    error = "cannot open temporary file '" + PathToUtf8(tmp) + "'";
                    return false;
                }
                std::string dump = j.dump(4);
                f.write(dump.data(), static_cast<std::streamsize>(dump.size()));
                f.flush();
                if (!f.good()) {
                    error = "failed while writing '" + PathToUtf8(tmp) + "'";
                    f.close();
                    std::error_code rec;
                    fs::remove(tmp, rec);
                    return false;
                }
            }
#ifdef _WIN32
            if (!::MoveFileExW(tmp.wstring().c_str(), dest.wstring().c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                DWORD err = ::GetLastError();
                error = "could not replace '" + PathToUtf8(dest) + "' (Win32 error " + std::to_string(err) + ")";
                std::error_code rec;
                fs::remove(tmp, rec);
                return false;
            }
#else
            std::error_code rec;
            fs::rename(tmp, dest, rec);
            if (rec) {
                error = "could not replace '" + PathToUtf8(dest) + "': " + rec.message();
                std::error_code rr;
                fs::remove(tmp, rr);
                return false;
            }
#endif
            return true;
        } catch (const std::exception& e) {
            error = e.what();
            return false;
        }
    }

    static bool OverrideHasAnyAssignment(const UI::BossMusicOverride& ov) {
        return !ov.phase1.empty() || !ov.phase2.empty() ||
               !ov.assignedCategory.empty() || !ov.assignedTrack.empty();
    }

    static std::vector<std::string> ReadTrackArray(const json& v) {
        std::vector<std::string> out;
        if (!v.is_array()) return out;
        for (const auto& t : v) {
            if (!t.is_string()) continue;
            std::string nr = Audio::AudioEngine::NormalizeTrackRef(t.get<std::string>());
            if (nr.empty()) continue;
            if (std::find(out.begin(), out.end(), nr) == out.end()) out.push_back(nr);
        }
        return out;
    }

    static json TrackArrayToJson(const std::vector<std::string>& refs) {
        json arr = json::array();
        for (const auto& t : refs) {
            std::string nr = Audio::AudioEngine::NormalizeTrackRef(t);
            if (!nr.empty()) arr.push_back(nr);
        }
        return arr;
    }

    static constexpr float kHudDisplaySecondsMin = 2.0f;
    static constexpr float kHudDisplaySecondsMax = 30.0f;
    static constexpr float kHudOpacityMin = 0.20f;
    static constexpr float kHudOpacityMax = 1.00f;

    static std::string NormalizeHudCorner(const std::string& raw) {
        const std::string lower = ToLowerAscii(TrimAscii(raw));
        if (lower == "topleft") return "TopLeft";
        if (lower == "topright") return "TopRight";
        if (lower == "bottomleft") return "BottomLeft";
        if (lower == "bottomright") return "BottomRight";
        return "TopRight";
    }

    static UI::NowPlayingHudSettings ParseNowPlayingHudSettings(const json& hud) {
        UI::NowPlayingHudSettings out;
        if (!hud.is_object()) return out;
        if (hud.contains("enabled") && hud["enabled"].is_boolean()) {
            out.enabled = hud["enabled"].get<bool>();
        }
        if (hud.contains("autoHide") && hud["autoHide"].is_boolean()) {
            out.autoHide = hud["autoHide"].get<bool>();
        }
        if (hud.contains("displaySeconds") && hud["displaySeconds"].is_number()) {
            const float value = hud["displaySeconds"].get<float>();
            if (std::isfinite(value)) {
                out.displaySeconds = std::clamp(value, kHudDisplaySecondsMin, kHudDisplaySecondsMax);
            }
        }
        if (hud.contains("corner") && hud["corner"].is_string()) {
            out.corner = NormalizeHudCorner(hud["corner"].get<std::string>());
        }
        if (hud.contains("opacity") && hud["opacity"].is_number()) {
            const float value = hud["opacity"].get<float>();
            if (std::isfinite(value)) {
                out.opacity = std::clamp(value, kHudOpacityMin, kHudOpacityMax);
            }
        }
        if (hud.contains("hideInMenus") && hud["hideInMenus"].is_boolean()) {
            out.hideInMenus = hud["hideInMenus"].get<bool>();
        }
        return out;
    }

    static json NowPlayingHudToJson(const UI::NowPlayingHudSettings& hud) {
        const float displaySeconds = std::isfinite(hud.displaySeconds)
            ? std::clamp(hud.displaySeconds, kHudDisplaySecondsMin, kHudDisplaySecondsMax)
            : 8.0f;
        const float opacity = std::isfinite(hud.opacity)
            ? std::clamp(hud.opacity, kHudOpacityMin, kHudOpacityMax)
            : 0.85f;
        json h;
        h["enabled"] = hud.enabled;
        h["autoHide"] = hud.autoHide;
        h["displaySeconds"] = displaySeconds;
        h["corner"] = NormalizeHudCorner(hud.corner);
        h["opacity"] = opacity;
        h["hideInMenus"] = hud.hideInMenus;
        return h;
    }

    static json SettingsToJson() {
        json s;
        s["enabled"] = UI::Settings.enabled;
        s["enableCombatMusic"] = UI::Settings.enableCombatMusic;
        s["masterVolume"] = UI::Settings.masterVolume;
        s["combatVolume"] = UI::Settings.combatVolume;
        s["ambientVolume"] = UI::Settings.ambientVolume;
        s["fadeDuration"] = UI::Settings.fadeDuration;
        s["combatAmbientFadeDuration"] = UI::Settings.combatAmbientFadeDuration;
        s["combatTransitionFadeSeconds"] = UI::Settings.combatTransitionFadeSeconds;
        s["rescanHotkey"] = UI::Settings.rescanHotkey;
        s["muteVanillaCombat"] = UI::Settings.muteVanillaCombat;
        s["respectExternalMusic"] = UI::Settings.respectExternalMusic;
        s["presetsEnabled"] = UI::Settings.presetsEnabled;
        s["enablePhase2"] = UI::Settings.enablePhase2;
        s["phase2HealthThreshold"] = UI::Settings.phase2HealthThreshold;
        s["randomizeTracks"] = UI::Settings.randomizeTracks;
        s["enableAmbient"] = UI::Settings.enableAmbient;
        s["autoPauseOStim"] = UI::Settings.autoPauseOStim;
        s["nowPlayingHud"] = NowPlayingHudToJson(UI::Settings.nowPlayingHud);
        return s;
    }

    static bool ApplySettingsObject(const json& s) {
        if (!s.is_object()) return false;
        auto loadBool = [&](const char* key, bool& dst) {
            if (s.contains(key) && s[key].is_boolean()) dst = s[key].get<bool>();
        };
        auto loadFloat = [&](const char* key, float& dst) {
            if (s.contains(key) && s[key].is_number()) dst = s[key].get<float>();
        };
        loadBool("enabled", UI::Settings.enabled);
        loadBool("enableCombatMusic", UI::Settings.enableCombatMusic);
        loadFloat("masterVolume", UI::Settings.masterVolume);
        loadFloat("combatVolume", UI::Settings.combatVolume);
        loadFloat("ambientVolume", UI::Settings.ambientVolume);
        loadFloat("fadeDuration", UI::Settings.fadeDuration);
        loadFloat("combatAmbientFadeDuration", UI::Settings.combatAmbientFadeDuration);
        loadFloat("combatTransitionFadeSeconds", UI::Settings.combatTransitionFadeSeconds);
        if (s.contains("rescanHotkey") && s["rescanHotkey"].is_number_unsigned()) {
            UI::Settings.rescanHotkey = s["rescanHotkey"].get<std::uint32_t>();
        } else if (s.contains("rescanHotkey") && s["rescanHotkey"].is_number_integer()) {
            const auto v = s["rescanHotkey"].get<std::int64_t>();
            if (v >= 0) UI::Settings.rescanHotkey = static_cast<std::uint32_t>(v);
        }
        UI::Settings.combatTransitionFadeSeconds = std::clamp(UI::Settings.combatTransitionFadeSeconds, 0.2f, 10.0f);
        loadBool("muteVanillaCombat", UI::Settings.muteVanillaCombat);
        loadBool("respectExternalMusic", UI::Settings.respectExternalMusic);
        loadBool("presetsEnabled", UI::Settings.presetsEnabled);
        loadBool("enablePhase2", UI::Settings.enablePhase2);
        loadFloat("phase2HealthThreshold", UI::Settings.phase2HealthThreshold);
        loadBool("randomizeTracks", UI::Settings.randomizeTracks);
        loadBool("enableAmbient", UI::Settings.enableAmbient);
        loadBool("autoPauseOStim", UI::Settings.autoPauseOStim);
        UI::Settings.nowPlayingHud = ParseNowPlayingHudSettings(
            s.contains("nowPlayingHud") ? s["nowPlayingHud"] : json{});
        return true;
    }

    static json PluginRuleToJson(const UI::PluginRule& r) {
        json o;
        o["plugin"] = r.plugin;
        o["bossOnly"] = r.bossOnly;
        o["combatTracks"] = TrackArrayToJson(r.combatTracks);
        o["bossTracks"] = TrackArrayToJson(r.bossTracks);
        o["phase2Tracks"] = TrackArrayToJson(r.phase2Tracks);
        return o;
    }

    static bool ParsePluginRuleObject(const json& v, UI::PluginRule& r) {
        if (!v.is_object()) return false;
        if (!v.contains("plugin") || !v["plugin"].is_string()) return false;
        r.plugin = TrimAscii(v["plugin"].get<std::string>());
        if (r.plugin.empty()) return false;
        if (v.contains("bossOnly") && v["bossOnly"].is_boolean()) r.bossOnly = v["bossOnly"].get<bool>();
        if (v.contains("combatTracks")) r.combatTracks = ReadTrackArray(v["combatTracks"]);
        if (v.contains("bossTracks")) r.bossTracks = ReadTrackArray(v["bossTracks"]);
        if (v.contains("phase2Tracks")) r.phase2Tracks = ReadTrackArray(v["phase2Tracks"]);
        return true;
    }

    static json ExportOverrideToJson(const UI::BossMusicOverride& ov) {
        json o;
        o["formKey"] = ov.formKey;
        if (!ov.name.empty()) o["name"] = ov.name;
        if (!ov.editorId.empty()) o["editorId"] = ov.editorId;
        o["phase1"] = TrackArrayToJson(ov.phase1);
        o["phase2"] = TrackArrayToJson(ov.phase2);
        if (!ov.assignedCategory.empty()) o["assignedCategory"] = ov.assignedCategory;
        if (!ov.assignedTrack.empty()) o["assignedTrack"] = Audio::AudioEngine::NormalizeTrackRef(ov.assignedTrack);
        return o;
    }

    static bool ParseExportOverride(const json& v, UI::BossMusicOverride& ov) {
        if (!v.is_object()) return false;
        if (!v.contains("formKey") || !v["formKey"].is_string()) return false;
        ov.formKey = TrimAscii(v["formKey"].get<std::string>());
        if (ov.formKey.empty()) return false;
        if (v.contains("name") && v["name"].is_string()) ov.name = v["name"].get<std::string>();
        if (v.contains("editorId") && v["editorId"].is_string()) ov.editorId = v["editorId"].get<std::string>();
        if (v.contains("phase1")) ov.phase1 = ReadTrackArray(v["phase1"]);
        if (v.contains("phase2")) ov.phase2 = ReadTrackArray(v["phase2"]);
        if (v.contains("assignedCategory") && v["assignedCategory"].is_string()) ov.assignedCategory = v["assignedCategory"].get<std::string>();
        if (v.contains("assignedTrack") && v["assignedTrack"].is_string()) ov.assignedTrack = Audio::AudioEngine::NormalizeTrackRef(v["assignedTrack"].get<std::string>());
        return true;
    }

    static std::string FormKeyPlugin(const std::string& formKey) {
        auto pos = formKey.find('~');
        if (pos == std::string::npos) return {};
        return TrimAscii(formKey.substr(pos + 1));
    }

    // Load legacy/existing boss_overrides.json (user NPC overrides).
    static void LoadOverridesJson() {
        UI::Overrides.clear();
        std::error_code ec;
        if (!fs::exists(kOverridesPath, ec)) return;
        try {
            std::string content;
            if (!ReadTextFileUtf8(kOverridesPath, content)) return;
            json j = json::parse(content);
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
        } catch (const std::exception& e) {
            SKSE::log::error("[DMF Config] Failed to parse boss_overrides.json: {}", e.what());
        }
    }

    static void SaveOverridesJson() {
        try {
            json root;
            root["version"] = 1;
            json ovs = json::object();
            for (const auto& ov : UI::Overrides) {
                if (ov.formKey.empty()) continue;
                if (!OverrideHasAnyAssignment(ov)) continue;
                json o;
                o["name"] = ov.name;
                o["editorId"] = ov.editorId;
                o["phase1"] = TrackArrayToJson(ov.phase1);
                o["phase2"] = TrackArrayToJson(ov.phase2);
                if (!ov.assignedCategory.empty()) o["assignedCategory"] = ov.assignedCategory;
                if (!ov.assignedTrack.empty()) o["assignedTrack"] = Audio::AudioEngine::NormalizeTrackRef(ov.assignedTrack);
                ovs[ov.formKey] = o;
            }
            root["overrides"] = ovs;
            std::string err;
            if (!WriteJsonAtomic(kOverridesPath, root, err)) {
                SKSE::log::error("[DMF Config] Failed to save boss_overrides.json: {}", err);
            }
        } catch (const std::exception& e) {
            SKSE::log::error("[DMF Config] Failed to save boss_overrides.json: {}", e.what());
        }
    }

    // ---------------------------------------------------------------------
    // Modular JSON presets
    // ---------------------------------------------------------------------

    static std::string CanonicalCategoryName(const std::string& raw) {
        std::string t = TrimAscii(raw);
        if (t.empty()) return {};
        std::string lower = ToLowerAscii(t);
        for (const auto& c : UI::Categories) {
            if (ToLowerAscii(c) == lower) return c;
        }
        return t;
    }

    static std::vector<std::string> ReadPresetTrackArray(const json& v, const std::string& fileName,
                                                         const std::string& field, int& missingCount) {
        std::vector<std::string> out;
        if (!v.is_array()) return out;
        for (const auto& t : v) {
            if (!t.is_string()) continue;
            const std::string raw = t.get<std::string>();
            std::string nr = Audio::AudioEngine::NormalizeTrackRef(raw);
            if (nr.empty()) continue;
            std::error_code ec;
            if (!fs::exists(Audio::AudioEngine::ResolveTrackRef(nr), ec) || ec) {
                SKSE::log::warn("[DMF Presets] '{}': {} references missing audio file '{}' - skipped", fileName, field, raw);
                ++missingCount;
                continue;
            }
            if (std::find(out.begin(), out.end(), nr) == out.end()) out.push_back(nr);
        }
        return out;
    }

    static bool ParseHexFormId(const std::string& raw, std::uint32_t& out) {
        std::string cleaned;
        for (char c : raw) {
            if (std::isspace(static_cast<unsigned char>(c)) || c == '_') continue;
            cleaned.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
        if (cleaned.rfind("0x", 0) == 0) cleaned.erase(0, 2);
        if (cleaned.empty()) return false;
        for (char c : cleaned) {
            if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
        }
        try {
            unsigned long long v = std::stoull(cleaned, nullptr, 16);
            out = static_cast<std::uint32_t>(v);
            return true;
        } catch (...) {
            return false;
        }
    }

    static std::string MakePresetFormKey(const std::string& plugin, const json& formIdField) {
        std::uint32_t raw = 0;
        bool parsed = false;
        if (formIdField.is_string()) {
            parsed = ParseHexFormId(formIdField.get<std::string>(), raw);
        } else if (formIdField.is_number_unsigned()) {
            raw = static_cast<std::uint32_t>(formIdField.get<std::uint64_t>());
            parsed = true;
        } else if (formIdField.is_number_integer()) {
            auto v = formIdField.get<std::int64_t>();
            if (v >= 0) {
                raw = static_cast<std::uint32_t>(v);
                parsed = true;
            }
        }
        if (!parsed) return {};
        std::uint32_t local = ((raw & 0xFE000000u) == 0xFE000000u)
            ? (raw & 0x00000FFFu)
            : (raw & 0x00FFFFFFu);
        char buf[160];
        std::snprintf(buf, sizeof(buf), "0x%08X~%s", local, plugin.c_str());
        return std::string(buf);
    }

    static bool LoadPresetFromJson(const fs::path& path, UI::PresetDefinition& out, std::string& error) {
        std::string content;
        if (!ReadTextFileUtf8(path, content, &error)) {
            return false;
        }
        json j;
        try {
            j = json::parse(content);
        } catch (const std::exception& e) {
            error = std::string("malformed JSON: ") + e.what();
            return false;
        }
        if (!j.is_object()) {
            error = "root must be a JSON object";
            return false;
        }
        if (!j.contains("schemaVersion") || !j["schemaVersion"].is_number_integer()) {
            error = "missing or invalid schemaVersion (expected 1)";
            return false;
        }
        if (j["schemaVersion"].get<int>() != 1) {
            error = "unsupported schemaVersion (expected 1)";
            return false;
        }

        auto getString = [&](const char* key) -> std::string {
            if (j.contains(key) && j[key].is_string()) return j[key].get<std::string>();
            return {};
        };

        out.presetName = TrimAscii(getString("presetName"));
        if (out.presetName.empty()) out.presetName = PathToUtf8(path.stem());
        out.author = TrimAscii(getString("author"));
        out.version = TrimAscii(getString("version"));
        out.description = TrimAscii(getString("description"));
        if (j.contains("priority")) {
            if (j["priority"].is_number_integer()) out.priority = j["priority"].get<int>();
            else if (j["priority"].is_number_unsigned()) out.priority = static_cast<int>(j["priority"].get<unsigned>());
            else if (j["priority"].is_number_float()) out.priority = static_cast<int>(j["priority"].get<double>());
        }

        // pluginRules
        if (j.contains("pluginRules")) {
            if (!j["pluginRules"].is_array()) {
                SKSE::log::warn("[DMF Presets] '{}': pluginRules is not an array - ignored", out.fileName);
            } else {
                for (const auto& item : j["pluginRules"]) {
                    if (!item.is_object()) continue;
                    const std::string plugin = TrimAscii(
                        item.contains("plugin") && item["plugin"].is_string() ? item["plugin"].get<std::string>() : std::string{});
                    if (plugin.empty()) {
                        SKSE::log::warn("[DMF Presets] '{}': pluginRules entry is missing 'plugin' - skipped", out.fileName);
                        continue;
                    }
                    UI::PluginRule rule;
                    rule.plugin = plugin;
                    if (item.contains("bossOnly") && item["bossOnly"].is_boolean()) rule.bossOnly = item["bossOnly"].get<bool>();
                    if (item.contains("combatTracks")) rule.combatTracks = ReadPresetTrackArray(item["combatTracks"], out.fileName, "combatTracks", out.missingTrackCount);
                    if (item.contains("bossTracks")) rule.bossTracks = ReadPresetTrackArray(item["bossTracks"], out.fileName, "bossTracks", out.missingTrackCount);
                    if (item.contains("phase2Tracks")) rule.phase2Tracks = ReadPresetTrackArray(item["phase2Tracks"], out.fileName, "phase2Tracks", out.missingTrackCount);
                    out.pluginRules.push_back(std::move(rule));
                }
            }
        }

        // npcOverrides
        if (j.contains("npcOverrides")) {
            if (!j["npcOverrides"].is_array()) {
                SKSE::log::warn("[DMF Presets] '{}': npcOverrides is not an array - ignored", out.fileName);
            } else {
                for (const auto& item : j["npcOverrides"]) {
                    if (!item.is_object()) continue;
                    std::string formKey;
                    if (item.contains("formKey") && item["formKey"].is_string()) {
                        formKey = TrimAscii(item["formKey"].get<std::string>());
                    }
                    std::string plugin = TrimAscii(
                        item.contains("plugin") && item["plugin"].is_string() ? item["plugin"].get<std::string>() : std::string{});
                    if (formKey.empty()) {
                        if (plugin.empty() || !item.contains("formId")) {
                            SKSE::log::warn("[DMF Presets] '{}': npcOverrides entry is missing 'plugin' or 'formId' - skipped", out.fileName);
                            continue;
                        }
                        formKey = MakePresetFormKey(plugin, item["formId"]);
                        if (formKey.empty()) {
                            SKSE::log::warn("[DMF Presets] '{}': npcOverrides entry for '{}' has invalid 'formId' - skipped", out.fileName, plugin);
                            continue;
                        }
                    }
                    UI::BossMusicOverride ov;
                    ov.formKey = formKey;
                    if (item.contains("name") && item["name"].is_string()) ov.name = item["name"].get<std::string>();
                    if (item.contains("editorId") && item["editorId"].is_string()) ov.editorId = item["editorId"].get<std::string>();
                    if (item.contains("phase1Tracks")) ov.phase1 = ReadPresetTrackArray(item["phase1Tracks"], out.fileName, "phase1Tracks", out.missingTrackCount);
                    else if (item.contains("phase1")) ov.phase1 = ReadPresetTrackArray(item["phase1"], out.fileName, "phase1", out.missingTrackCount);
                    if (item.contains("phase2Tracks")) ov.phase2 = ReadPresetTrackArray(item["phase2Tracks"], out.fileName, "phase2Tracks", out.missingTrackCount);
                    else if (item.contains("phase2")) ov.phase2 = ReadPresetTrackArray(item["phase2"], out.fileName, "phase2", out.missingTrackCount);
                    if (item.contains("assignedCategory") && item["assignedCategory"].is_string()) ov.assignedCategory = item["assignedCategory"].get<std::string>();
                    if (item.contains("assignedTrack") && item["assignedTrack"].is_string()) {
                        auto refs = ReadPresetTrackArray(json::array({ item["assignedTrack"] }), out.fileName, "assignedTrack", out.missingTrackCount);
                        if (!refs.empty()) ov.assignedTrack = refs.front();
                    }
                    if (ov.phase1.empty() && ov.phase2.empty() && ov.assignedCategory.empty() && ov.assignedTrack.empty()) continue;
                    out.npcOverrides.push_back(std::move(ov));
                }
            }
        }

        // categoryAdditions
        if (j.contains("categoryAdditions")) {
            if (!j["categoryAdditions"].is_object()) {
                SKSE::log::warn("[DMF Presets] '{}': categoryAdditions is not an object - ignored", out.fileName);
            } else {
                for (auto it = j["categoryAdditions"].begin(); it != j["categoryAdditions"].end(); ++it) {
                    std::string cat = CanonicalCategoryName(it.key());
                    if (cat.empty() || EqualsIgnoreCase(cat, "Library")) {
                        SKSE::log::warn("[DMF Presets] '{}': invalid categoryAdditions key '{}' - skipped", out.fileName, it.key());
                        continue;
                    }
                    auto refs = ReadPresetTrackArray(it.value(), out.fileName, "categoryAdditions." + cat, out.missingTrackCount);
                    if (!refs.empty()) out.categoryAdditions[cat] = std::move(refs);
                }
            }
        }
        return true;
    }

    std::string PresetsDirectory() {
        return PathToUtf8(kPresetsDir);
    }

    std::string ExportsDirectory() {
        return PathToUtf8(kExportsDir);
    }

    // Re-apply persisted enabled/disabled states from DynamicBossMusic.json.
    // Missing entries default to enabled via UI::IsPresetEnabled().
    static void ReloadPersistedPresetStates() {
        std::error_code ec;
        if (!fs::exists(kConfigPath, ec)) {
            UI::PresetStates.clear();
            return;
        }
        std::string content;
        std::string readErr;
        if (!ReadTextFileUtf8(kConfigPath, content, &readErr)) {
            SKSE::log::warn("[DMF Presets] Could not read persisted preset states from {}: {}",
                PathToUtf8(kConfigPath), readErr);
            return;
        }
        try {
            json j = json::parse(content);
            UI::PresetStates.clear();
            if (j.contains("presetStates") && j["presetStates"].is_object()) {
                for (auto it = j["presetStates"].begin(); it != j["presetStates"].end(); ++it) {
                    if (it.value().is_boolean()) UI::PresetStates[it.key()] = it.value().get<bool>();
                }
            }
        } catch (const std::exception& e) {
            SKSE::log::warn("[DMF Presets] Could not parse persisted preset states from {}: {}",
                PathToUtf8(kConfigPath), e.what());
        }
    }

    OperationResult RefreshPresets() {
        OperationResult res;
        UI::Presets.clear();
        ReloadPersistedPresetStates();

        int skippedPresets = 0;
        std::string firstSkipReason;
        std::error_code ec;
        if (!fs::exists(kPresetsDir, ec)) {
            fs::create_directories(kPresetsDir, ec);
        }
        if (!fs::exists(kPresetsDir, ec) || !fs::is_directory(kPresetsDir, ec)) {
            std::string reason = "Presets directory is missing or inaccessible";
            if (ec) reason += ": " + ec.message();
            SKSE::log::error("[DMF Presets] {}", reason);
            firstSkipReason = reason;
        } else {
            std::vector<fs::path> files;
            std::error_code dirEc;
            fs::directory_iterator it(kPresetsDir, fs::directory_options::skip_permission_denied, dirEc);
            if (dirEc) {
                const std::string reason = "Failed to scan Presets directory: " + dirEc.message();
                SKSE::log::error("[DMF Presets] {}", reason);
                firstSkipReason = reason;
            } else {
                for (; it != fs::directory_iterator(); it.increment(dirEc)) {
                    if (dirEc) {
                        const std::string reason = "Presets directory scan failed: " + dirEc.message();
                        SKSE::log::error("[DMF Presets] {}", reason);
                        if (firstSkipReason.empty()) firstSkipReason = reason;
                        break;
                    }
                    std::error_code fec;
                    if (!it->is_regular_file(fec) || fec) continue;
                    if (ToLowerAscii(PathToUtf8(it->path().extension())) != ".json") continue;
                    files.push_back(it->path());
                }
            }
            std::sort(files.begin(), files.end(), [](const fs::path& a, const fs::path& b) {
                return ToLowerAscii(PathToUtf8(a.filename())) < ToLowerAscii(PathToUtf8(b.filename()));
            });

            for (const auto& file : files) {
                UI::PresetDefinition def;
                def.fileName = PathToUtf8(file.filename());
                std::string err;
                try {
                    if (!LoadPresetFromJson(file, def, err)) {
                        ++skippedPresets;
                        if (firstSkipReason.empty()) firstSkipReason = def.fileName + ": " + err;
                        SKSE::log::error("[DMF Presets] Skipping '{}': {}", def.fileName, err);
                        continue;
                    }
                } catch (const std::exception& e) {
                    ++skippedPresets;
                    if (firstSkipReason.empty()) firstSkipReason = def.fileName + ": " + e.what();
                    SKSE::log::error("[DMF Presets] Failed to load '{}': {}", def.fileName, e.what());
                    continue;
                }
                // Newly discovered presets default to enabled; persisted state wins.
                if (UI::PresetStates.find(def.fileName) == UI::PresetStates.end()) {
                    UI::PresetStates[def.fileName] = true;
                }
                if (def.missingTrackCount > 0) {
                    SKSE::log::warn("[DMF Presets] '{}' loaded with {} missing track reference(s) skipped", def.fileName, def.missingTrackCount);
                }
                SKSE::log::info("[DMF Presets] Loaded '{}' ({}) priority={} rules={} npcOverrides={} categoryAdditions={}",
                    def.fileName, def.presetName, def.priority, def.pluginRules.size(), def.npcOverrides.size(), def.categoryAdditions.size());
                UI::Presets.push_back(std::move(def));
            }
        }

        RebuildEffectiveRules();
        Audio::AudioEngine::GetSingleton().ClearAllTrackCooldowns();
        Audio::AudioEngine::GetSingleton().PruneAmbientResumeForAssignments();
        Combat::MusicDetector::GetSingleton()->RevalidateActivePlayback();
        Ambient::AmbientDetector::GetSingleton()->RevalidateActivePlayback();

        SKSE::log::info("[DMF Presets] Refresh discovered {} preset(s)", UI::Presets.size());
        if (skippedPresets > 0) {
            SKSE::log::warn("[DMF Presets] Refresh skipped {} preset(s); first issue: {}", skippedPresets, firstSkipReason);
        }

        res.ok = skippedPresets == 0 && firstSkipReason.empty();
        res.message = "Refreshed Presets folder: " + std::to_string(UI::Presets.size()) + " preset(s) loaded";
        if (skippedPresets > 0) {
            res.message += ", " + std::to_string(skippedPresets) + " skipped (" +
                (firstSkipReason.empty() ? std::string("unknown error") : firstSkipReason) + ")";
        } else if (!firstSkipReason.empty()) {
            res.message += " (" + firstSkipReason + ")";
        }
        res.message += ".";
        return res;
    }

    static std::vector<const UI::PresetDefinition*> GetEnabledPresetsAscending() {
        std::vector<const UI::PresetDefinition*> enabled;
        if (!UI::Settings.presetsEnabled) return enabled;
        enabled.reserve(UI::Presets.size());
        for (const auto& p : UI::Presets) {
            if (UI::IsPresetEnabled(p.fileName)) enabled.push_back(&p);
        }
        // Ascending priority: higher priority resolves later and wins conflicts.
        std::sort(enabled.begin(), enabled.end(), [](const UI::PresetDefinition* a, const UI::PresetDefinition* b) {
            if (a->priority != b->priority) return a->priority < b->priority;
            return ToLowerAscii(a->fileName) < ToLowerAscii(b->fileName);
        });
        return enabled;
    }

    static std::string PresetConflictLabel(const UI::PresetDefinition* preset) {
        if (!preset) return "Preset";
        const std::string name = preset->presetName.empty() ? preset->fileName : preset->presetName;
        return "Preset '" + name + "' (prio " + std::to_string(preset->priority) + ")";
    }

    void RebuildEffectiveRules() {
        gEffectivePluginRules.clear();
        gEffectiveNpcOverrides.clear();
        gPresetCategoryAdditions.clear();
        gPluginRuleWinners.clear();
        gNpcOverrideWinners.clear();

        const auto enabled = GetEnabledPresetsAscending();

        // ---- plugin rules ----
        std::vector<std::string> pluginOrder;
        std::unordered_map<std::string, UI::PluginRule> byPlugin;
        auto setPluginRule = [&](const UI::PluginRule& rule, RuleOwner owner) {
            std::string key = ToLowerAscii(TrimAscii(rule.plugin));
            if (key.empty()) return;
            if (byPlugin.find(key) == byPlugin.end()) pluginOrder.push_back(key);
            UI::PluginRule copy = rule;
            copy.plugin = TrimAscii(rule.plugin);
            byPlugin[key] = std::move(copy);
            gPluginRuleWinners[key] = owner;
        };
        for (const auto* p : enabled) {
            for (const auto& r : p->pluginRules) setPluginRule(r, RuleOwner{ false, p });
        }
        for (const auto& r : UI::PluginRules) setPluginRule(r, RuleOwner{ true, nullptr }); // user config wins over presets
        for (const auto& key : pluginOrder) {
            gEffectivePluginRules.push_back(byPlugin[key]);
        }

        // ---- NPC overrides ----
        // User overrides come first (and win); preset overrides follow in
        // descending priority order so the highest-priority preset wins.
        std::unordered_set<std::string> seenFormKeys;
        auto addNpcOverride = [&](const UI::BossMusicOverride& ov, RuleOwner owner) {
            gEffectiveNpcOverrides.push_back(ov);
            std::string key = ToLowerAscii(TrimAscii(ov.formKey));
            if (!key.empty()) {
                seenFormKeys.insert(key);
                gNpcOverrideWinners[key] = owner;
            }
        };
        for (const auto& ov : UI::Overrides) {
            if (!OverrideHasAnyAssignment(ov)) continue;
            if (ov.formKey.empty() && ov.name.empty()) continue;
            addNpcOverride(ov, RuleOwner{ true, nullptr });
        }
        for (auto it = enabled.rbegin(); it != enabled.rend(); ++it) {
            for (const auto& ov : (*it)->npcOverrides) {
                if (!OverrideHasAnyAssignment(ov)) continue;
                std::string key = ToLowerAscii(TrimAscii(ov.formKey));
                if (!key.empty() && seenFormKeys.count(key) > 0) continue;
                addNpcOverride(ov, RuleOwner{ false, *it });
            }
        }

        // ---- category additions ----
        // Additive across enabled presets: every enabled preset contributes its
        // tracks to the category pool (deduplicated). Plugins/NPC overrides use
        // priority conflict resolution.
        for (const auto* p : enabled) {
            for (const auto& [cat, refs] : p->categoryAdditions) {
                auto& dest = gPresetCategoryAdditions[cat];
                for (const auto& ref : refs) {
                    if (std::find(dest.begin(), dest.end(), ref) == dest.end()) dest.push_back(ref);
                }
            }
        }
    }

    PresetRuleStatus GetPresetRuleStatus(const UI::PresetDefinition& preset) {
        PresetRuleStatus st;
        st.enabled = UI::IsPresetEnabled(preset.fileName);
        st.pluginRuleCount = static_cast<int>(preset.pluginRules.size());
        st.npcOverrideCount = static_cast<int>(preset.npcOverrides.size());
        st.categoryCount = static_cast<int>(preset.categoryAdditions.size());
        for (const auto& [cat, refs] : preset.categoryAdditions) {
            (void)cat;
            st.categoryTrackCount += static_cast<int>(refs.size());
        }
        if (!UI::Settings.presetsEnabled) {
            st.state = PresetRuleStatus::State::GlobalDisabled;
            return st;
        }
        if (!st.enabled) {
            st.state = PresetRuleStatus::State::Disabled;
            return st;
        }

        for (const auto& r : preset.pluginRules) {
            const std::string key = ToLowerAscii(TrimAscii(r.plugin));
            const RuleOwner* owner = nullptr;
            if (auto it = gPluginRuleWinners.find(key); it != gPluginRuleWinners.end()) owner = &it->second;
            if (!owner || (!owner->fromUser && owner->preset == &preset)) {
                ++st.activeRuleCount;
                continue;
            }
            ++st.shadowedRuleCount;
            std::string label = TrimAscii(r.plugin);
            if (label.empty()) label = "(empty plugin)";
            const std::string winner = owner->fromUser ? std::string("User Plugin Rule") : PresetConflictLabel(owner->preset);
            st.shadowedRules.push_back(label + " -> overridden by " + winner);
        }

        for (const auto& ov : preset.npcOverrides) {
            const std::string key = ToLowerAscii(TrimAscii(ov.formKey));
            const RuleOwner* owner = nullptr;
            if (!key.empty()) {
                if (auto it = gNpcOverrideWinners.find(key); it != gNpcOverrideWinners.end()) owner = &it->second;
            }
            if (key.empty() || !owner || (!owner->fromUser && owner->preset == &preset)) {
                ++st.activeRuleCount;
                continue;
            }
            ++st.shadowedRuleCount;
            std::string label = ov.formKey.empty() ? ov.name : ov.formKey;
            if (label.empty()) label = "(unnamed NPC)";
            const std::string winner = owner->fromUser ? std::string("User NPC Override") : PresetConflictLabel(owner->preset);
            st.shadowedRules.push_back("NPC " + label + " -> overridden by " + winner);
        }

        const bool hasAdditive = st.categoryCount > 0 || st.categoryTrackCount > 0;
        if (st.activeRuleCount > 0) {
            st.state = st.shadowedRuleCount > 0 ? PresetRuleStatus::State::Partial : PresetRuleStatus::State::Active;
        } else if (st.shadowedRuleCount > 0) {
            st.state = hasAdditive ? PresetRuleStatus::State::Partial : PresetRuleStatus::State::Overridden;
        } else {
            st.state = PresetRuleStatus::State::Active;
        }
        return st;
    }

    std::vector<std::string> GetEnabledPresetsForPluginRule(const std::string& pluginName) {
        std::vector<std::string> out;
        const std::string key = ToLowerAscii(TrimAscii(pluginName));
        if (key.empty()) return out;
        for (const auto* p : GetEnabledPresetsAscending()) {
            bool definesRule = false;
            for (const auto& r : p->pluginRules) {
                if (ToLowerAscii(TrimAscii(r.plugin)) == key) {
                    definesRule = true;
                    break;
                }
            }
            if (definesRule) out.push_back(p->presetName.empty() ? p->fileName : p->presetName);
        }
        return out;
    }

    const std::vector<UI::PluginRule>& GetEffectivePluginRules() {
        return gEffectivePluginRules;
    }

    const UI::PluginRule* FindEffectivePluginRule(const std::string& pluginName) {
        std::string key = ToLowerAscii(TrimAscii(pluginName));
        if (key.empty()) return nullptr;
        for (const auto& r : gEffectivePluginRules) {
            if (ToLowerAscii(r.plugin) == key) return &r;
        }
        return nullptr;
    }

    const std::vector<UI::BossMusicOverride>& GetEffectiveNpcOverrides() {
        return gEffectiveNpcOverrides;
    }

    const std::unordered_map<std::string, std::vector<std::string>>& GetPresetCategoryAdditions() {
        return gPresetCategoryAdditions;
    }

    bool IsPluginCurrentlyLoaded(const std::string& pluginName) {
        std::string trimmed = TrimAscii(pluginName);
        if (trimmed.empty()) return false;
        auto* dh = RE::TESDataHandler::GetSingleton();
        if (!dh) return false;
        if (dh->LookupLoadedModByName(trimmed) || dh->LookupLoadedLightModByName(trimmed)) return true;
        auto* mods = dh->GetLoadedMods();
        auto count = dh->GetLoadedModCount();
        for (std::uint32_t i = 0; mods && i < static_cast<std::uint32_t>(count) && mods[i]; ++i) {
            if (EqualsIgnoreCase(std::string(mods[i]->GetFilename()), trimmed)) return true;
        }
        return false;
    }

    // ---------------------------------------------------------------------
    // Load / Save main config
    // ---------------------------------------------------------------------

    void Load() {
        if (!fs::exists(kConfigPath)) {
            Save();
        } else {
            try {
                std::string content;
                if (ReadTextFileUtf8(kConfigPath, content)) {
                    json j = json::parse(content);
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
                    if (j.contains("combatTransitionFadeSeconds") && j["combatTransitionFadeSeconds"].is_number()) {
                        UI::Settings.combatTransitionFadeSeconds = std::clamp(j["combatTransitionFadeSeconds"].get<float>(), 0.2f, 10.0f);
                    }
                    if (j.contains("rescanHotkey") && j["rescanHotkey"].is_number_unsigned()) {
                        UI::Settings.rescanHotkey = j["rescanHotkey"].get<std::uint32_t>();
                    } else if (j.contains("rescanHotkey") && j["rescanHotkey"].is_number_integer()) {
                        const auto v = j["rescanHotkey"].get<std::int64_t>();
                        if (v >= 0) UI::Settings.rescanHotkey = static_cast<std::uint32_t>(v);
                    }
                    if (j.contains("muteVanillaCombat")) UI::Settings.muteVanillaCombat = j["muteVanillaCombat"].get<bool>();
                    if (j.contains("respectExternalMusic")) UI::Settings.respectExternalMusic = j["respectExternalMusic"].get<bool>();
                    if (j.contains("presetsEnabled")) UI::Settings.presetsEnabled = j["presetsEnabled"].get<bool>();
                    if (j.contains("enablePhase2")) UI::Settings.enablePhase2 = j["enablePhase2"].get<bool>();
                    if (j.contains("phase2HealthThreshold")) UI::Settings.phase2HealthThreshold = j["phase2HealthThreshold"].get<float>();
                    if (j.contains("randomizeTracks")) UI::Settings.randomizeTracks = j["randomizeTracks"].get<bool>();
                    if (j.contains("enableAmbient")) UI::Settings.enableAmbient = j["enableAmbient"].get<bool>();
                    if (j.contains("autoPauseOStim")) UI::Settings.autoPauseOStim = j["autoPauseOStim"].get<bool>();
                    UI::Settings.nowPlayingHud = ParseNowPlayingHudSettings(
                        j.contains("nowPlayingHud") ? j["nowPlayingHud"] : json{});
                    if (j.contains("disabledTracks") && j["disabledTracks"].is_array()) {
                        UI::DisabledTracks.clear();
                        for (const auto& t : j["disabledTracks"]) if (t.is_string()) UI::DisabledTracks.insert(t.get<std::string>());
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
                    if (j.contains("pluginRules") && j["pluginRules"].is_array()) {
                        UI::PluginRules.clear();
                        for (const auto& item : j["pluginRules"]) {
                            UI::PluginRule rule;
                            if (ParsePluginRuleObject(item, rule)) UI::PluginRules.push_back(std::move(rule));
                        }
                    }
                    if (j.contains("presetStates") && j["presetStates"].is_object()) {
                        UI::PresetStates.clear();
                        for (auto it = j["presetStates"].begin(); it != j["presetStates"].end(); ++it) {
                            if (it.value().is_boolean()) UI::PresetStates[it.key()] = it.value().get<bool>();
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
            } catch (const std::exception& e) {
                SKSE::log::error("[DMF Config] Failed to parse DynamicBossMusic.json: {}", e.what());
            }
        }

        std::error_code ec;
        if (fs::exists(kOverridesPath, ec)) {
            LoadOverridesJson();
        } else if (!UI::Overrides.empty()) {
            SaveOverridesJson();
        }

        Audio::AudioEngine::GetSingleton().SetMasterVolume(UI::Settings.masterVolume, UI::Settings.combatVolume, UI::Settings.ambientVolume);
        Audio::AudioEngine::GetSingleton().ClearAllTrackCooldowns();
    }

    void Save() {
        Audio::AudioEngine::GetSingleton().ClearAllTrackCooldowns();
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
            j["combatTransitionFadeSeconds"] = std::clamp(UI::Settings.combatTransitionFadeSeconds, 0.2f, 10.0f);
            j["rescanHotkey"] = UI::Settings.rescanHotkey;
            j["muteVanillaCombat"] = UI::Settings.muteVanillaCombat;
            j["respectExternalMusic"] = UI::Settings.respectExternalMusic;
            j["presetsEnabled"] = UI::Settings.presetsEnabled;
            j["enablePhase2"] = UI::Settings.enablePhase2;
            j["phase2HealthThreshold"] = UI::Settings.phase2HealthThreshold;
            j["randomizeTracks"] = UI::Settings.randomizeTracks;
            j["enableAmbient"] = UI::Settings.enableAmbient;
            j["autoPauseOStim"] = UI::Settings.autoPauseOStim;
            j["nowPlayingHud"] = NowPlayingHudToJson(UI::Settings.nowPlayingHud);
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

            json rulesArr = json::array();
            for (const auto& r : UI::PluginRules) {
                if (TrimAscii(r.plugin).empty()) continue;
                rulesArr.push_back(PluginRuleToJson(r));
            }
            j["pluginRules"] = rulesArr;

            json states = json::object();
            for (const auto& [name, enabled] : UI::PresetStates) states[name] = enabled;
            j["presetStates"] = states;

            std::string err;
            if (!WriteJsonAtomic(kConfigPath, j, err)) {
                SKSE::log::error("[DMF Config] Failed to save DynamicBossMusic.json: {}", err);
            }
        } catch (const std::exception& e) {
            SKSE::log::error("[DMF Config] Failed to save DynamicBossMusic.json: {}", e.what());
        }

        SaveOverridesJson();

        // Rebuild merged user+preset rule state before revalidating live playback.
        RebuildEffectiveRules();

        // Revalidate live playback and saved ambient resume state against the
        // assignment/track state that was just persisted.
        Audio::AudioEngine::GetSingleton().PruneAmbientResumeForAssignments();
        Combat::MusicDetector::GetSingleton()->RevalidateActivePlayback();
        Ambient::AmbientDetector::GetSingleton()->RevalidateActivePlayback();
    }

    // ---------------------------------------------------------------------
    // Export & Import
    // ---------------------------------------------------------------------

    std::string DefaultExportFileName() {
        std::time_t now = std::time(nullptr);
        std::tm tm{};
#ifdef _WIN32
        localtime_s(&tm, &now);
#else
        tm = *std::localtime(&now);
#endif
        char buf[64];
        std::strftime(buf, sizeof(buf), "dmf_backup_%Y%m%d_%H%M%S.json", &tm);
        return std::string(buf);
    }

    std::vector<std::string> ListExportFiles() {
        std::vector<std::string> out;
        std::error_code ec;
        if (!fs::exists(kExportsDir, ec) || !fs::is_directory(kExportsDir, ec)) return out;
        std::error_code itEc;
        fs::directory_iterator it(kExportsDir, fs::directory_options::skip_permission_denied, itEc);
        for (; !itEc && it != fs::directory_iterator(); it.increment(itEc)) {
            std::error_code fec;
            if (!it->is_regular_file(fec) || fec) continue;
            if (ToLowerAscii(PathToUtf8(it->path().extension())) != ".json") continue;
            out.push_back(PathToUtf8(it->path().filename()));
        }
        std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) {
            return ToLowerAscii(a) < ToLowerAscii(b);
        });
        return out;
    }

    OperationResult ExportConfig(const std::string& fileName, bool includeSettings) {
        OperationResult res;
        std::string name = TrimAscii(fileName);
        if (name.empty()) name = DefaultExportFileName();
        std::string base = PathToUtf8(fs::path(name).filename());
        if (base.empty() || base == "." || base == "..") {
            res.message = "Export failed: invalid filename.";
            return res;
        }
        if (ToLowerAscii(PathToUtf8(fs::path(base).extension())) != ".json") {
            if (base.back() == '.') base.pop_back();
            base += ".json";
        }

        std::error_code ec;
        fs::create_directories(kExportsDir, ec);
        if (ec) {
            res.message = "Export failed: cannot create Exports folder (" + ec.message() + ").";
            return res;
        }

        json root;
        root["schemaVersion"] = 1;

        json overridesArr = json::array();
        for (const auto& ov : UI::Overrides) {
            if (ov.formKey.empty() || !OverrideHasAnyAssignment(ov)) continue;
            overridesArr.push_back(ExportOverrideToJson(ov));
        }
        root["npcOverrides"] = overridesArr;

        json rulesArr = json::array();
        for (const auto& r : UI::PluginRules) {
            if (TrimAscii(r.plugin).empty()) continue;
            rulesArr.push_back(PluginRuleToJson(r));
        }
        root["pluginRules"] = rulesArr;

        json category = json::object();
        json lib = json::object();
        for (const auto& [ref, cats] : UI::LibraryAssignments) {
            if (cats.empty()) continue;
            std::string nr = Audio::AudioEngine::NormalizeTrackRef(ref);
            if (nr.empty()) continue;
            json arr = json::array();
            for (const auto& c : cats) {
                if (!c.empty() && c != "Library") arr.push_back(c);
            }
            if (!arr.empty()) lib[nr] = arr;
        }
        category["library"] = lib;
        json disabled = json::array();
        for (const auto& t : UI::DisabledTracks) disabled.push_back(t);
        category["disabledTracks"] = disabled;
        json states = json::object();
        for (const auto& [n, en] : UI::PresetStates) states[n] = en;
        category["presetStates"] = states;
        root["categoryAssignments"] = category;

        if (includeSettings) root["settings"] = SettingsToJson();

        std::string err;
        fs::path dest = kExportsDir / fs::u8path(base);
        if (!WriteJsonAtomic(dest, root, err)) {
            res.message = "Export failed: " + err;
            return res;
        }

        res.ok = true;
        res.message = "Exported Exports/" + base + " (" +
            std::to_string(overridesArr.size()) + " NPC override(s), " +
            std::to_string(rulesArr.size()) + " plugin rule(s)" +
            (includeSettings ? ", settings included" : "") + ").";
        return res;
    }

    static bool ParseImportPayload(const json& root, ImportedBackup& out, std::string& error) {
        if (!root.is_object()) {
            error = "root must be a JSON object";
            return false;
        }
        if (!root.contains("schemaVersion") || !root["schemaVersion"].is_number_integer()) {
            error = "missing or invalid schemaVersion";
            return false;
        }
        const int version = root["schemaVersion"].get<int>();
        if (version != 1) {
            error = "unsupported schemaVersion " + std::to_string(version) + " (expected 1)";
            return false;
        }

        if (root.contains("npcOverrides")) {
            if (!root["npcOverrides"].is_array()) {
                error = "npcOverrides must be an array";
                return false;
            }
            for (const auto& item : root["npcOverrides"]) {
                UI::BossMusicOverride ov;
                if (ParseExportOverride(item, ov)) out.npcOverrides.push_back(std::move(ov));
            }
        }
        if (root.contains("pluginRules")) {
            if (!root["pluginRules"].is_array()) {
                error = "pluginRules must be an array";
                return false;
            }
            for (const auto& item : root["pluginRules"]) {
                UI::PluginRule rule;
                if (ParsePluginRuleObject(item, rule)) out.pluginRules.push_back(std::move(rule));
            }
        }
        if (root.contains("categoryAssignments")) {
            if (!root["categoryAssignments"].is_object()) {
                error = "categoryAssignments must be an object";
                return false;
            }
            out.hasCategoryAssignments = true;
            const auto& cat = root["categoryAssignments"];
            if (cat.contains("libraryAssignments") && cat["libraryAssignments"].is_object()) {
                const auto& libMap = cat["libraryAssignments"];
                for (auto it = libMap.begin(); it != libMap.end(); ++it) {
                    std::string ref = Audio::AudioEngine::NormalizeTrackRef(it.key());
                    if (ref.empty()) continue;
                    std::vector<std::string> cats;
                    if (it.value().is_array()) {
                        for (const auto& c : it.value()) {
                            if (!c.is_string()) continue;
                            std::string name = c.get<std::string>();
                            if (name.empty() || name == "Library") continue;
                            if (std::find(cats.begin(), cats.end(), name) == cats.end()) cats.push_back(name);
                        }
                    }
                    if (!cats.empty()) out.libraryAssignments[ref] = std::move(cats);
                }
            } else if (cat.contains("library") && cat["library"].is_object()) {
                const auto& libMap = cat["library"];
                for (auto it = libMap.begin(); it != libMap.end(); ++it) {
                    std::string ref = Audio::AudioEngine::NormalizeTrackRef(it.key());
                    if (ref.empty()) continue;
                    std::vector<std::string> cats;
                    if (it.value().is_array()) {
                        for (const auto& c : it.value()) {
                            if (!c.is_string()) continue;
                            std::string name = c.get<std::string>();
                            if (name.empty() || name == "Library") continue;
                            if (std::find(cats.begin(), cats.end(), name) == cats.end()) cats.push_back(name);
                        }
                    }
                    if (!cats.empty()) out.libraryAssignments[ref] = std::move(cats);
                }
            }
            if (cat.contains("disabledTracks") && cat["disabledTracks"].is_array()) {
                for (const auto& t : cat["disabledTracks"]) {
                    if (t.is_string()) out.disabledTracks.insert(t.get<std::string>());
                }
            }
            if (cat.contains("presetStates") && cat["presetStates"].is_object()) {
                for (auto it = cat["presetStates"].begin(); it != cat["presetStates"].end(); ++it) {
                    if (it.value().is_boolean()) out.presetStates[it.key()] = it.value().get<bool>();
                }
            }
        }
        if (root.contains("settings") && root["settings"].is_object()) {
            out.hasSettings = true;
            out.settings = root["settings"];
        }
        return true;
    }

    static void CountImportIssues(const ImportedBackup& data, int& missingAudio, int& unloadedPlugins) {
        std::set<std::string> missingRefs;
        std::set<std::string> unloaded;
        auto checkRef = [&](const std::string& raw) {
            std::string nr = Audio::AudioEngine::NormalizeTrackRef(raw);
            if (nr.empty()) return;
            std::error_code ec;
            if (!fs::exists(Audio::AudioEngine::ResolveTrackRef(nr), ec) || ec) missingRefs.insert(nr);
        };
        auto checkPlugin = [&](const std::string& plugin) {
            std::string trimmed = TrimAscii(plugin);
            if (trimmed.empty()) return;
            if (!IsPluginCurrentlyLoaded(trimmed)) unloaded.insert(ToLowerAscii(trimmed));
        };
        for (const auto& ov : data.npcOverrides) {
            for (const auto& t : ov.phase1) checkRef(t);
            for (const auto& t : ov.phase2) checkRef(t);
            if (!ov.assignedTrack.empty()) checkRef(ov.assignedTrack);
            checkPlugin(FormKeyPlugin(ov.formKey));
        }
        for (const auto& r : data.pluginRules) {
            for (const auto& t : r.combatTracks) checkRef(t);
            for (const auto& t : r.bossTracks) checkRef(t);
            for (const auto& t : r.phase2Tracks) checkRef(t);
            checkPlugin(r.plugin);
        }
        for (const auto& [ref, cats] : data.libraryAssignments) {
            (void)cats;
            checkRef(ref);
        }
        missingAudio = static_cast<int>(missingRefs.size());
        unloadedPlugins = static_cast<int>(unloaded.size());
    }

    static bool BackupCurrentConfigFiles(std::string& backupPath, std::string& warning) {
        std::error_code ec;
        fs::create_directories(kConfigPath.parent_path(), ec);
        std::error_code chk;
        if (!fs::exists(kConfigPath, chk)) {
            Save();
        }
        fs::path bak = kConfigPath;
        bak += ".bak";
        std::error_code copyEc;
        fs::copy_file(kConfigPath, bak, fs::copy_options::overwrite_existing, copyEc);
        if (copyEc) {
            warning = "main config backup failed (" + copyEc.message() + ")";
            return false;
        }
        backupPath = PathToUtf8(bak);
        std::error_code ovEc;
        if (fs::exists(kOverridesPath, ovEc) && !ovEc) {
            fs::path ovBak = kOverridesPath;
            ovBak += ".bak";
            std::error_code ovCopyEc;
            fs::copy_file(kOverridesPath, ovBak, fs::copy_options::overwrite_existing, ovCopyEc);
        }
        return true;
    }

    OperationResult ImportConfig(const std::string& fileName, bool merge, bool overwriteConflicts) {
        OperationResult res;
        std::string base = PathToUtf8(fs::path(fileName).filename());
        if (base.empty()) {
            res.message = "Import failed: no backup file selected.";
            return res;
        }
        fs::path path = kExportsDir / fs::u8path(base);
        std::error_code ec;
        if (!fs::exists(path, ec) || !fs::is_regular_file(path, ec)) {
            res.message = "Import failed: Exports/" + base + " not found.";
            return res;
        }
        std::string content;
        if (!ReadTextFileUtf8(path, content)) {
            res.message = "Import failed: cannot open Exports/" + base + ".";
            return res;
        }
        json root;
        try {
            root = json::parse(content);
        } catch (const std::exception& e) {
            res.message = std::string("Import failed: invalid JSON (") + e.what() + ").";
            return res;
        }
        ImportedBackup data;
        std::string err;
        if (!ParseImportPayload(root, data, err)) {
            res.message = "Import failed: " + err;
            return res;
        }

        int missingAudio = 0;
        int unloadedPlugins = 0;
        CountImportIssues(data, missingAudio, unloadedPlugins);

        std::string message;
        if (merge) {
            int addedOverrides = 0, updatedOverrides = 0, skippedOverrides = 0;
            for (const auto& imported : data.npcOverrides) {
                auto it = std::find_if(UI::Overrides.begin(), UI::Overrides.end(), [&](const UI::BossMusicOverride& existing) {
                    return !existing.formKey.empty() && EqualsIgnoreCase(existing.formKey, imported.formKey);
                });
                if (it == UI::Overrides.end()) {
                    UI::Overrides.push_back(imported);
                    ++addedOverrides;
                } else if (overwriteConflicts) {
                    UI::BossMusicOverride merged = imported;
                    if (merged.name.empty()) merged.name = it->name;
                    if (merged.editorId.empty()) merged.editorId = it->editorId;
                    *it = std::move(merged);
                    ++updatedOverrides;
                } else {
                    ++skippedOverrides;
                }
            }

            int addedRules = 0, updatedRules = 0, skippedRules = 0;
            for (const auto& imported : data.pluginRules) {
                auto it = std::find_if(UI::PluginRules.begin(), UI::PluginRules.end(), [&](const UI::PluginRule& existing) {
                    return EqualsIgnoreCase(existing.plugin, imported.plugin);
                });
                if (it == UI::PluginRules.end()) {
                    UI::PluginRules.push_back(imported);
                    ++addedRules;
                } else if (overwriteConflicts) {
                    *it = imported;
                    ++updatedRules;
                } else {
                    ++skippedRules;
                }
            }

            int addedLib = 0, updatedLib = 0, skippedLib = 0;
            for (const auto& [ref, cats] : data.libraryAssignments) {
                auto it = UI::LibraryAssignments.find(ref);
                if (it == UI::LibraryAssignments.end()) {
                    UI::LibraryAssignments[ref] = cats;
                    ++addedLib;
                } else if (overwriteConflicts) {
                    it->second = cats;
                    ++updatedLib;
                } else {
                    ++skippedLib;
                }
            }

            for (const auto& t : data.disabledTracks) UI::DisabledTracks.insert(t);
            for (const auto& [name, enabled] : data.presetStates) {
                auto it = UI::PresetStates.find(name);
                if (it == UI::PresetStates.end()) UI::PresetStates[name] = enabled;
                else if (overwriteConflicts) it->second = enabled;
            }

            if (data.hasSettings) {
                ApplySettingsObject(data.settings);
                Audio::AudioEngine::GetSingleton().SetMasterVolume(UI::Settings.masterVolume, UI::Settings.combatVolume, UI::Settings.ambientVolume);
                Ambient::AmbientDetector::GetSingleton()->NotifySettingChanged();
                if (!UI::Settings.enabled) Combat::MusicDetector::GetSingleton()->ForceEndEncounter();
            }

            Save();
            message = "Merged Exports/" + base + ": " +
                std::to_string(addedOverrides) + " NPC override(s) added, " + std::to_string(updatedOverrides) + " updated, " + std::to_string(skippedOverrides) + " skipped; " +
                std::to_string(addedRules) + " plugin rule(s) added, " + std::to_string(updatedRules) + " updated, " + std::to_string(skippedRules) + " skipped; " +
                std::to_string(addedLib) + " library assignment(s) added, " + std::to_string(updatedLib) + " updated, " + std::to_string(skippedLib) + " skipped";
        } else {
            std::string backupPath;
            std::string warning;
            bool backedUp = BackupCurrentConfigFiles(backupPath, warning);

            UI::Overrides = data.npcOverrides;
            UI::PluginRules = data.pluginRules;
            UI::LibraryAssignments = data.libraryAssignments;
            UI::DisabledTracks.clear();
            for (const auto& t : data.disabledTracks) UI::DisabledTracks.insert(t);
            UI::PresetStates = data.presetStates;
            if (data.hasSettings) {
                ApplySettingsObject(data.settings);
                Audio::AudioEngine::GetSingleton().SetMasterVolume(UI::Settings.masterVolume, UI::Settings.combatVolume, UI::Settings.ambientVolume);
                Ambient::AmbientDetector::GetSingleton()->NotifySettingChanged();
                if (!UI::Settings.enabled) Combat::MusicDetector::GetSingleton()->ForceEndEncounter();
            }

            Save();
            message = "Replaced config from Exports/" + base + " (" +
                std::to_string(data.npcOverrides.size()) + " NPC override(s), " +
                std::to_string(data.pluginRules.size()) + " plugin rule(s), " +
                std::to_string(data.libraryAssignments.size()) + " library assignment(s))";
            if (backedUp) message += "; previous config backed up to " + backupPath;
            else message += "; warning: " + warning;
        }

        message += ". Missing audio refs: " + std::to_string(missingAudio) +
                   "; unloaded plugins: " + std::to_string(unloadedPlugins) + ".";
        res.ok = true;
        res.message = message;
        return res;
    }

    OperationResult ImportPresetIntoMainConfig(const std::string& fileName) {
        OperationResult res;
        const UI::PresetDefinition* preset = nullptr;
        for (const auto& p : UI::Presets) {
            if (p.fileName == fileName) {
                preset = &p;
                break;
            }
        }
        if (!preset) {
            res.message = "Preset '" + fileName + "' is no longer loaded.";
            return res;
        }

        int rulesCopied = 0;
        for (const auto& r : preset->pluginRules) {
            bool replaced = false;
            for (auto& existing : UI::PluginRules) {
                if (EqualsIgnoreCase(existing.plugin, r.plugin)) {
                    existing = r;
                    replaced = true;
                    break;
                }
            }
            if (!replaced) UI::PluginRules.push_back(r);
            ++rulesCopied;
        }

        int overridesCopied = 0;
        for (const auto& ov : preset->npcOverrides) {
            bool replaced = false;
            for (auto& existing : UI::Overrides) {
                if (EqualsIgnoreCase(existing.formKey, ov.formKey)) {
                    existing.phase1 = ov.phase1;
                    existing.phase2 = ov.phase2;
                    existing.assignedCategory.clear();
                    existing.assignedTrack.clear();
                    replaced = true;
                    break;
                }
            }
            if (!replaced) UI::Overrides.push_back(ov);
            ++overridesCopied;
        }

        int categoryTracksCopied = 0;
        int categoryTracksNotPersisted = 0;
        for (const auto& [cat, refs] : preset->categoryAdditions) {
            for (const auto& ref : refs) {
                // Only Library-folder tracks can be persisted through the main config's
                // libraryAssignments map; other category-folder tracks stay preset-only.
                if (ToLowerAscii(ref).rfind("library/", 0) != 0) {
                    ++categoryTracksNotPersisted;
                    continue;
                }
                if (!UI::IsLibraryAssignedTo(ref, cat)) {
                    UI::ToggleLibraryAssignment(ref, cat);
                    ++categoryTracksCopied;
                }
            }
        }

        Save();
        res.ok = true;
        res.message = "Copied preset '" + preset->presetName + "' into main config (" +
            std::to_string(rulesCopied) + " plugin rule(s), " +
            std::to_string(overridesCopied) + " NPC override(s), " +
            std::to_string(categoryTracksCopied) + " Library track assignment(s)" +
            (categoryTracksNotPersisted > 0 ? ", " + std::to_string(categoryTracksNotPersisted) + " non-Library category addition(s) kept preset-only" : "") + ").";
        return res;
    }
}
