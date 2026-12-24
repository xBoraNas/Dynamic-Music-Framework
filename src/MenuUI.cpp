#include "MenuUI.h"
#include "AudioEngine.h"
#include "MusicDetector.h"
#include "AmbientDetector.h"
#include "ConfigManager.h"
#include "SKSEMCP/utils.hpp"

#include <RE/Skyrim.h>

#include <cstring>
#include <cstdio>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <set>
#include <unordered_map>
#include <utility>

namespace DynamicBossMusic::UI {
    using ImVec2 = ImGuiMCP::ImVec2;
    using ImVec4 = ImGuiMCP::ImVec4;

    static void HelpMarker(const char* desc) {
        ImGuiMCP::SameLine();
        ImGuiMCP::TextDisabled("(?)");
        if (ImGuiMCP::IsItemHovered(ImGuiMCP::ImGuiHoveredFlags_DelayShort)) {
            ImGuiMCP::BeginTooltip();
            ImGuiMCP::PushTextWrapPos(ImGuiMCP::GetFontSize() * 24.0f);
            ImGuiMCP::TextUnformatted(desc ? desc : "");
            ImGuiMCP::PopTextWrapPos();
            ImGuiMCP::EndTooltip();
        }
    }

    static std::string ToLowerAscii(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    }

    static std::string TrimCopy(const std::string& s) {
        size_t begin = 0;
        while (begin < s.size() && std::isspace(static_cast<unsigned char>(s[begin]))) ++begin;
        size_t end = s.size();
        while (end > begin && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
        return s.substr(begin, end - begin);
    }

    static std::string MakeFormKey(RE::TESForm* form) {
        if (!form || !form->GetFile(0)) return {};
        auto* file = form->GetFile(0);
        std::uint32_t raw = form->GetFormID();
        std::uint32_t local = raw & 0x00FFFFFFu;
        if ((raw & 0xFE000000u) == 0xFE000000u) local = raw & 0x00000FFFu;
        char fk[128];
        std::snprintf(fk, sizeof(fk), "0x%08X~%s", local, file->fileName);
        return std::string(fk);
    }

    static bool IsInternalTemplate(const std::string& s) {
        std::string l = ToLowerAscii(s);
        return l.rfind("test", 0) == 0 || l.rfind("dummy", 0) == 0 ||
               l.rfind("fx", 0) == 0 || l.rfind("template", 0) == 0;
    }

    static std::string FormKeyPlugin(const std::string& fk) {
        auto pos = fk.find('~');
        if (pos == std::string::npos) return "";
        return fk.substr(pos + 1);
    }

    // Normalize a FormID/FormKey to lower-case hex with optional 0x prefix,
    // whitespace/underscores and leading zeros removed (e.g. "0x000ABC" -> "abc").
    static std::string NormalizeFormIdHex(const std::string& raw) {
        std::string s = raw;
        auto tilde = s.find('~');
        if (tilde != std::string::npos) s = s.substr(0, tilde);

        std::string cleaned;
        cleaned.reserve(s.size());
        for (char c : s) {
            if (std::isspace(static_cast<unsigned char>(c)) || c == '_') continue;
            cleaned.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
        if (cleaned.rfind("0x", 0) == 0) cleaned.erase(0, 2);
        if (cleaned.empty()) return {};
        for (char c : cleaned) {
            if (!std::isxdigit(static_cast<unsigned char>(c))) return {};
        }
        auto firstNonZero = cleaned.find_first_not_of('0');
        if (firstNonZero == std::string::npos) return "0";
        return cleaned.substr(firstNonZero);
    }

    static bool LooksLikeFormIdQuery(const std::string& raw) {
        std::string s = TrimCopy(raw);
        if (s.empty()) return false;
        std::string cleaned;
        for (char c : s) {
            if (std::isspace(static_cast<unsigned char>(c)) || c == '_') continue;
            cleaned.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
        if (cleaned.rfind("0x", 0) == 0) {
            return cleaned.size() > 2 && !NormalizeFormIdHex(cleaned).empty();
        }
        bool allHex = true;
        bool hasDigit = false;
        for (char c : cleaned) {
            if (std::isdigit(static_cast<unsigned char>(c))) hasDigit = true;
            if (!std::isxdigit(static_cast<unsigned char>(c))) { allHex = false; break; }
        }
        return allHex && (hasDigit || cleaned.size() >= 6);
    }

    // Relevance rank: 1 = exact name, 2 = prefix, 3 = substring, 4 = other match.
    static int MatchPriority(const NpcBrowserEntry& entry, const std::string& queryLower) {
        if (queryLower.empty()) return 4;
        if (entry.nameLower == queryLower) return 1;
        if (entry.nameLower.rfind(queryLower, 0) == 0) return 2;
        if (entry.nameLower.find(queryLower) != std::string::npos) return 3;
        return 4;
    }

    static bool EntryMatchesSearch(const NpcBrowserEntry& entry, const std::string& queryLower,
                                   bool queryIsFormId, const std::string& queryFormHex) {
        if (queryLower.empty()) return true;
        if (entry.searchBlobLower.find(queryLower) != std::string::npos) return true;
        if (queryIsFormId && !queryFormHex.empty()) {
            for (const auto& hex : entry.normalizedFormIds) {
                if (hex == queryFormHex || hex.find(queryFormHex) != std::string::npos) return true;
            }
        }
        return false;
    }

    static bool OverrideHasAnyAssignment(const BossMusicOverride& ov) {
        return !ov.phase1.empty() || !ov.phase2.empty() ||
               !ov.assignedCategory.empty() || !ov.assignedTrack.empty();
    }

    static BossMusicOverride* FindOverride(const std::string& formKey) {
        for (auto& ov : UI::Overrides) {
            if (ov.formKey == formKey) return &ov;
        }
        return nullptr;
    }

    static BossMusicOverride* EnsureOverride(const std::string& formKey, const std::string& name, const std::string& editorId) {
        if (auto* existing = FindOverride(formKey)) {
            if (existing->name.empty() && !name.empty()) existing->name = name;
            if (existing->editorId.empty() && !editorId.empty()) existing->editorId = editorId;
            return existing;
        }
        BossMusicOverride ov;
        ov.formKey = formKey;
        ov.name = name;
        ov.editorId = editorId;
        UI::Overrides.push_back(std::move(ov));
        return &UI::Overrides.back();
    }

    static void ApplyGroupAssignment(const std::vector<std::string>& groupFormKeys,
                                     const std::string& primaryFormKey,
                                     const std::string& name,
                                     const std::string& editorId,
                                     const std::vector<std::string>& phase1,
                                     const std::vector<std::string>& phase2) {
        for (const auto& fk : groupFormKeys) {
            if (fk.empty()) continue;
            auto* ov = EnsureOverride(fk, name, editorId);
            if (!ov) continue;
            ov->phase1 = phase1;
            ov->phase2 = phase2;
            ov->assignedTrack.clear();
            if (fk == primaryFormKey) {
                if (!name.empty()) ov->name = name;
                if (!editorId.empty()) ov->editorId = editorId;
            } else if (ov->name.empty() && !name.empty()) {
                ov->name = name;
            }
        }
    }

    void BuildNpcBrowserCache() {
        NpcBrowserCache.clear();
        NpcBrowserCacheBuilt = true;

        auto* dh = RE::TESDataHandler::GetSingleton();
        if (!dh) return;

        struct Group {
            std::string name;
            std::string raceEdid;
            std::vector<std::string> formKeys;
            std::vector<std::pair<std::string, std::string>> variants; // formKey, editorId
            bool isUnique = false;
        };
        std::unordered_map<std::string, size_t> groupIndex;
        std::vector<Group> groups;

        auto& npcs = dh->GetFormArray<RE::TESNPC>();
        groups.reserve(npcs.size());
        for (auto* npc : npcs) {
            if (!npc) continue;
            const char* ed = npc->GetFormEditorID();
            const char* nm = npc->GetFullName();
            std::string editorId = ed ? ed : "";
            std::string name = nm ? nm : "";

            // Exclude records with an empty name and internal/debug entries
            // whose EditorID or name starts with Test/Dummy/FX/Template.
            if (name.empty()) continue;
            if (IsInternalTemplate(editorId) || IsInternalTemplate(name)) continue;
            std::string formKey = MakeFormKey(npc);
            if (formKey.empty()) continue;

            std::string raceKey;
            if (auto* race = npc->GetRace()) {
                raceKey = MakeFormKey(race);
                if (raceKey.empty()) {
                    char rk[32];
                    std::snprintf(rk, sizeof(rk), "0x%08X", race->GetFormID());
                    raceKey = rk;
                }
            }

            // Group variants that share the same full name + TESRace form.
            std::string groupKey = ToLowerAscii(name) + "##" + raceKey;
            auto it = groupIndex.find(groupKey);
            if (it == groupIndex.end()) {
                Group g;
                g.name = name;
                g.raceEdid = raceKey;
                g.formKeys.push_back(formKey);
                g.variants.push_back({formKey, editorId});
                g.isUnique = npc->IsUnique();
                groupIndex[groupKey] = groups.size();
                groups.push_back(std::move(g));
            } else {
                auto& g = groups[it->second];
                if (std::find(g.formKeys.begin(), g.formKeys.end(), formKey) == g.formKeys.end()) {
                    g.formKeys.push_back(formKey);
                    g.variants.push_back({formKey, editorId});
                }
                if (npc->IsUnique()) g.isUnique = true;
            }
        }

        NpcBrowserCache.reserve(groups.size());
        for (auto& g : groups) {
            NpcBrowserEntry e;
            e.name = g.name;
            e.isUnique = g.isUnique;
            if (g.formKeys.size() > 1) {
                e.displayName = g.name + " (" + std::to_string(g.formKeys.size()) + " variants)";
            } else {
                e.displayName = g.name;
            }
            e.primaryFormKey = g.formKeys.empty() ? std::string{} : g.formKeys.front();
            e.primaryEditorId = g.variants.empty() ? std::string{} : g.variants.front().second;
            e.primaryPlugin = FormKeyPlugin(e.primaryFormKey);
            e.formKeys = std::move(g.formKeys);
            e.variants = std::move(g.variants);

            e.nameLower = ToLowerAscii(e.name);
            e.displayNameLower = ToLowerAscii(e.displayName);

            std::string blob = e.displayName + "|" + e.name + "|" + e.primaryEditorId;
            e.normalizedFormIds.reserve(e.variants.size());
            e.variantPlugins.reserve(e.variants.size());
            for (const auto& v : e.variants) {
                std::string plugin = FormKeyPlugin(v.first);
                e.variantPlugins.push_back(plugin);
                e.normalizedFormIds.push_back(NormalizeFormIdHex(v.first));
                blob += "|" + v.first + "|" + v.second + "|" + plugin;
            }
            e.searchBlobLower = ToLowerAscii(blob);

            NpcBrowserCache.push_back(std::move(e));
        }

        std::sort(NpcBrowserCache.begin(), NpcBrowserCache.end(), [](const auto& a, const auto& b) {
            if (a.displayNameLower != b.displayNameLower) return a.displayNameLower < b.displayNameLower;
            return a.primaryFormKey < b.primaryFormKey;
        });
    }

    void RegisterMenu() {
        if (!SKSEMenuFramework::IsInstalled()) {
            return;
        }

        SKSEMenuFramework::SetSection("Dynamic Music Framework");
        SKSEMenuFramework::AddSectionItem("Settings & Audio", RenderMainMenu);
    }

    void __stdcall RenderMainMenu() {
        if (ImGuiMCP::Checkbox("Enable Dynamic Music Framework", &Settings.enabled)) {
            if (!Settings.enabled) {
                Combat::MusicDetector::GetSingleton()->ForceEndEncounter();
                Ambient::AmbientDetector::GetSingleton()->StopCurrent();
                Ambient::AmbientDetector::GetSingleton()->ResetState();
                Ambient::AmbientDetector::GetSingleton()->ResetOStimSceneState();
                Audio::AudioEngine::GetSingleton().ResetScenePause();
                Audio::AudioEngine::GetSingleton().Stop(Settings.fadeDuration);
            } else {
                Ambient::AmbientDetector::GetSingleton()->NotifySettingChanged();
                Config::Save();
            }
        }
        if (ImGuiMCP::Checkbox("Enable Combat Music", &Settings.enableCombatMusic)) {
            if (!Settings.enableCombatMusic) Audio::AudioEngine::GetSingleton().Stop(UI::Settings.fadeDuration);
            Config::Save();
        }
        if (ImGuiMCP::Checkbox("Enable Ambient/Zone Music", &Settings.enableAmbient)) {
            Ambient::AmbientDetector::GetSingleton()->NotifySettingChanged();
            Config::Save();
        }
        HelpMarker("Automatically plays custom boss/ambient music from Data/Music/DynamicMusic/");

        ImGuiMCP::Separator();

        if (!Settings.enabled) {
            ImGuiMCP::BeginDisabled();
        }

        if (ImGuiMCP::BeginTabBar("DynamicBossTabs")) {

            // =================================================================
            // SEKME 1: GENERAL & AUDIO
            // =================================================================
            if (ImGuiMCP::BeginTabItem("General & Audio")) {
                ImGuiMCP::Spacing();
                ImGuiMCP::TextColored(ImVec4(0.95f, 0.65f, 0.20f, 1.0f), "Audio Controls");

                bool volChanged = false;
                volChanged |= ImGuiMCP::SliderFloat("Master Volume", &Settings.masterVolume, 0.0f, 1.0f, "%.2f");
                HelpMarker("Overall volume multiplier applied to all Dynamic Music Framework playback.");
                volChanged |= ImGuiMCP::SliderFloat("Combat Music Volume", &Settings.combatVolume, 0.0f, 1.0f, "%.2f");
                HelpMarker("Volume multiplier for combat/boss/dragon/unique boss music. Effective volume = Master Volume x Combat Music Volume.");
                volChanged |= ImGuiMCP::SliderFloat("Ambient Music Volume", &Settings.ambientVolume, 0.0f, 1.0f, "%.2f");
                HelpMarker("Volume multiplier for ambient/world music (towns, inns, exploration, dungeons, etc.). Effective volume = Master Volume x Ambient Music Volume.");
                if (volChanged) {
                    Audio::AudioEngine::GetSingleton().SetMasterVolume(Settings.masterVolume, Settings.combatVolume, Settings.ambientVolume);
                }

                ImGuiMCP::SliderFloat("Fade In / Out (sec)", &Settings.fadeDuration, 0.0f, 5.0f, "%.1f s");
                HelpMarker("Default fade time used for starting/stopping music and menu pause fades.");
                ImGuiMCP::SliderFloat("Combat <-> Ambient Fade (sec)", &Settings.combatAmbientFadeDuration, 0.0f, 5.0f, "%.1f s");
                HelpMarker("Fade time when switching between ambient music and combat music, including resume after combat.");
                ImGuiMCP::Checkbox("Mute Vanilla Skyrim Combat Music", &Settings.muteVanillaCombat);
                HelpMarker("Attempts to stop/finish vanilla combat/boss music types so custom tracks are not mixed with the base game.");
                ImGuiMCP::Checkbox("Shuffle Tracks in Category", &Settings.randomizeTracks);
                HelpMarker("When enabled, picks random tracks from the selected category using a no-immediate-repeat shuffle bag. When a category has more than one track, every track plays to its full length before advancing.");
                if (OStimInstalled) {
                    if (ImGuiMCP::Checkbox("Auto-Pause During OStim Scenes", &Settings.autoPauseOStim)) {
                        Config::Save();
                        // If disabled mid-scene, AmbientDetector will resume on next tick; also request immediate check.
                        Ambient::AmbientDetector::GetSingleton()->NotifySettingChanged();
                    }
                    HelpMarker("Automatically fades out and pauses custom music while an OStim scene is active, then resumes afterward.");
                }

                ImGuiMCP::Spacing();
                ImGuiMCP::Separator();
                ImGuiMCP::Spacing();

                ImGuiMCP::TextColored(ImVec4(0.95f, 0.30f, 0.30f, 1.0f), "Phase 2 (Climax Transition)");
                ImGuiMCP::Checkbox("Enable Phase 2 Music Switch", &Settings.enablePhase2);
                HelpMarker("Switches boss music to Phase 2 tracks when the primary boss drops below the HP threshold (if Phase 2 tracks exist for that boss/category).");
                if (Settings.enablePhase2) {
                    float thresholdPct = Settings.phase2HealthThreshold * 100.0f;
                    if (ImGuiMCP::SliderFloat("Trigger at Boss HP %", &thresholdPct, 10.0f, 80.0f, "%.0f%%")) {
                        Settings.phase2HealthThreshold = thresholdPct / 100.0f;
                    }
                    HelpMarker("Boss health percentage that triggers the Phase 2 music switch.");
                }

                ImGuiMCP::Spacing();
                ImGuiMCP::Separator();
                ImGuiMCP::Spacing();

                ImGuiMCP::TextColored(ImVec4(0.40f, 0.80f, 1.0f, 1.0f), "Live Preview Player");
                ImGuiMCP::Text("Now Playing: %s", CurrentlyPlayingTrack.c_str());

                if (ImGuiMCP::Button("Play Test Track")) {
                    bool selectedIsAmbient = (SelectedCategory == "Inns" || SelectedCategory == "Cities" ||
                        SelectedCategory == "Shops" || SelectedCategory == "Dungeons" ||
                        SelectedCategory == "Towns" || SelectedCategory == "Exploration");
                    Audio::AudioEngine::GetSingleton().PlayRandomFromCategory(SelectedCategory, 0.5f, selectedIsAmbient);
                }
                ImGuiMCP::SameLine();
                if (ImGuiMCP::Button("Stop Audio")) {
                    Audio::AudioEngine::GetSingleton().Stop(0.5f);
                }

                ImGuiMCP::Spacing();
                ImGuiMCP::Separator();
                if (ImGuiMCP::Button("Save Settings")) {
                    Config::Save();
                }

                ImGuiMCP::EndTabItem();
            }

            // =================================================================
            // SEKME 2: CATEGORIES & TRACKS
            // =================================================================
            if (ImGuiMCP::BeginTabItem("Categories & Tracks")) {
                ImGuiMCP::Spacing();
                if (ImGuiMCP::Button("Rescan Music Folders")) {
                    Audio::AudioEngine::GetSingleton().ScanDirectories();
                }
                ImGuiMCP::SameLine();
                ImGuiMCP::TextDisabled("Root: Data/Music/DynamicMusic (MO2 VFS-safe)");
                HelpMarker("Folder structure: Combat/<Category>/, Combat/<Category>/Boss/ (optional boss-only tracks, falling back to Combat/<Category>/), UniqueBosses/<Name>/, and World/ ambient folders. Shared Library tracks can be assigned without copying files.");

                ImGuiMCP::Spacing();
                if (ImGuiMCP::BeginTabBar("CatTypeTabs")) {
                    auto renderCategoryList = [&](bool ambientTab) {
                        static std::string selectedCombatCategory = "General";
                        static std::string selectedAmbientCategory = "Inns";
                        std::string& categorySel = ambientTab ? selectedAmbientCategory : selectedCombatCategory;

                        float listHeight = std::max(320.0f, ImGuiMCP::GetContentRegionAvail().y - 12.0f);
                        if (ImGuiMCP::BeginChild(ambientTab ? "AmbientCatList" : "CombatCatList", ImVec2(240, listHeight), true)) {
                            for (const auto& cat : Categories) {
                                bool isAmbient = (cat == "Inns" || cat == "Cities" || cat == "Shops" || cat == "Dungeons" || cat == "Towns" || cat == "Exploration");
                                bool isLibrary = (cat == "Library");
                                bool isInternalBossCat = (cat.find("::Boss") != std::string::npos);
                                if (isInternalBossCat) continue;
                                if (ambientTab) {
                                    if (!(isAmbient)) continue;
                                } else {
                                    if (isAmbient || isLibrary) continue;
                                }
                                bool isSelected = (categorySel == cat);
                                if (ImGuiMCP::Selectable(cat.c_str(), isSelected)) {
                                    categorySel = cat;
                                    SelectedCategory = cat;
                                }
                            }
                        }
                        ImGuiMCP::EndChild();
                        ImGuiMCP::SameLine();
                        if (ImGuiMCP::BeginChild(ambientTab ? "AmbientTrackList" : "CombatTrackList", ImVec2(0, listHeight), true)) {
                            ImGuiMCP::Text("Tracks in [%s]:", categorySel.c_str());
                            ImGuiMCP::Separator();
                            auto& tracks = CategoryTracks[categorySel];
                            if (tracks.empty()) ImGuiMCP::TextDisabled("No audio files found (.mp3, .wav, .ogg, .flac)");
                            else for (const auto& track : tracks) {
                                std::string key = categorySel + "|" + track;
                                bool enabled = (UI::DisabledTracks.count(key) == 0);
                                std::string label = "##chk_" + key;
                                if (ImGuiMCP::Checkbox(label.c_str(), &enabled)) {
                                    if (enabled) UI::DisabledTracks.erase(key);
                                    else UI::DisabledTracks.insert(key);
                                    Config::Save();
                                }
                                ImGuiMCP::SameLine();
                                ImGuiMCP::Text("%s", track.c_str());
                                ImGuiMCP::SameLine(ImGuiMCP::GetWindowWidth() - 90);
                                std::string btnLabel = "Play##" + key;
                                if (ImGuiMCP::SmallButton(btnLabel.c_str())) {
                                    std::string fullPath = Audio::AudioEngine::GetSingleton().GetTrackFullPath(categorySel, track);
                                    if (fullPath.empty()) fullPath = track;
                                    Audio::AudioEngine::GetSingleton().PlayFile(fullPath, std::filesystem::path(track).filename().string(), 0.3f,
                                        ambientTab, categorySel, true);
                                }
                            }
                            int sharedAssigned = 0;
                            for (const auto& entry : UI::LibraryAssignments) {
                                if (std::find(entry.second.begin(), entry.second.end(), categorySel) != entry.second.end()) ++sharedAssigned;
                            }
                            if (sharedAssigned > 0) {
                                ImGuiMCP::Separator();
                                ImGuiMCP::TextDisabled("%d shared Library track(s) also rotate here (manage in Shared Library).", sharedAssigned);
                            }
                        }
                        ImGuiMCP::EndChild();
                    };

                    if (ImGuiMCP::BeginTabItem("Combat")) {
                        renderCategoryList(false);
                        ImGuiMCP::EndTabItem();
                    }
                    if (ImGuiMCP::BeginTabItem("Ambient / World")) {
                        renderCategoryList(true);
                        ImGuiMCP::EndTabItem();
                    }
                    ImGuiMCP::EndTabBar();
                }
                ImGuiMCP::EndTabItem();
            }

            // =================================================================
            // SHARED LIBRARY (one file, many zones/categories)
            // =================================================================
            if (ImGuiMCP::BeginTabItem("Shared Library")) {
                ImGuiMCP::Spacing();
                ImGuiMCP::TextWrapped("Tracks in Data/Music/DynamicMusic/Library are shared. Use 'Send to...' to add a track to one or more zones/categories. The file is not copied; it simply joins that category's rotation.");
                ImGuiMCP::Spacing();
                if (ImGuiMCP::Button("Rescan Music Folders")) {
                    Audio::AudioEngine::GetSingleton().ScanDirectories();
                }
                ImGuiMCP::SameLine();
                ImGuiMCP::TextDisabled("Library root: Data/Music/DynamicMusic/Library");
                ImGuiMCP::Spacing();

                auto isWorldCategory = [](const std::string& c) {
                    return c == "Inns" || c == "Cities" || c == "Shops" ||
                           c == "Dungeons" || c == "Towns" || c == "Exploration";
                };
                auto isBossSubpool = [](const std::string& c) {
                    return c.find("::Boss") != std::string::npos;
                };
                auto isUniqueBossCategory = [](const std::string& c) {
                    return c.rfind("UniqueBoss:", 0) == 0 || c.rfind("UniqueBossPhase2:", 0) == 0;
                };
                auto addUnique = [](std::vector<std::string>& list, const std::string& cat) {
                    if (cat.empty()) return;
                    if (std::find(list.begin(), list.end(), cat) == list.end()) list.push_back(cat);
                };
                auto categoryDisplayName = [](const std::string& cat) {
                    std::string out = cat;
                    auto pos = out.find("::Boss");
                    if (pos != std::string::npos) out.replace(pos, 6, " / Boss");
                    return out;
                };

                // Build the assignable pool lists from the current category set.
                std::vector<std::string> ambientCats;
                std::vector<std::string> combatCats;
                for (const auto& cat : UI::Categories) {
                    if (cat.empty() || cat == "Library" || cat == "GeneralBoss") continue;
                    if (isBossSubpool(cat) || isUniqueBossCategory(cat)) continue;
                    if (isWorldCategory(cat)) addUnique(ambientCats, cat);
                    else addUnique(combatCats, cat);
                }
                std::vector<std::string> bossSubpools;
                for (const auto& cat : combatCats) addUnique(bossSubpools, cat + "::Boss");

                // All Bosses covers General Bosses, Dragons, Legendary Dragons,
                // the legacy GeneralBoss alias and every per-category Boss pool.
                std::vector<std::string> bossCats;
                addUnique(bossCats, "Bosses");
                addUnique(bossCats, "GeneralBoss");
                addUnique(bossCats, "Dragons");
                addUnique(bossCats, "LegendaryDragons");
                for (const auto& cat : bossSubpools) addUnique(bossCats, cat);

                // Every category shown as a checkbox in the Assign To... popup.
                std::vector<std::string> allAssignableCats;
                for (const auto& cat : ambientCats) addUnique(allAssignableCats, cat);
                for (const auto& cat : combatCats) addUnique(allAssignableCats, cat);
                for (const auto& cat : bossSubpools) addUnique(allAssignableCats, cat);
                addUnique(allAssignableCats, "GeneralBoss");

                auto toggleAssignment = [](const std::string& trackRef, const std::string& category) {
                    UI::ToggleLibraryAssignment(trackRef, category);
                    Config::Save();
                };
                auto assignTrackTo = [&](const std::string& trackRef, const std::vector<std::string>& cats) {
                    int added = 0;
                    for (const auto& cat : cats) {
                        if (cat.empty() || cat == "Library") continue;
                        // Skip categories that already contain this track.
                        if (UI::IsLibraryAssignedTo(trackRef, cat)) continue;
                        if (UI::ToggleLibraryAssignment(trackRef, cat)) ++added;
                    }
                    if (added > 0) Config::Save();
                    return added;
                };

                static std::string popupTrack;
                static std::vector<std::string> popupSelection;
                auto selectionHas = [&](const std::string& cat) {
                    return std::find(popupSelection.begin(), popupSelection.end(), cat) != popupSelection.end();
                };
                auto addSelection = [&](const std::string& cat) {
                    if (!selectionHas(cat)) popupSelection.push_back(cat);
                };
                auto removeSelection = [&](const std::string& cat) {
                    auto it = std::find(popupSelection.begin(), popupSelection.end(), cat);
                    if (it != popupSelection.end()) popupSelection.erase(it);
                };

                auto& libTracks = UI::CategoryTracks["Library"];
                if (libTracks.empty()) {
                    ImGuiMCP::TextDisabled("No audio files found in Library/ (.mp3, .wav, .ogg, .flac).");
                    ImGuiMCP::TextDisabled("Put files in Data/Music/DynamicMusic/Library and click Rescan Music Folders.");
                } else {
                    static char libFilter[128] = "";
                    ImGuiMCP::InputTextWithHint("##LibFilter", "Filter shared tracks...", libFilter, sizeof(libFilter));
                    int assignedTrackCount = 0;
                    size_t activePoolCount = 0;
                    for (const auto& libTrack : libTracks) {
                        auto it = UI::LibraryAssignments.find(libTrack);
                        if (it != UI::LibraryAssignments.end() && !it->second.empty()) {
                            ++assignedTrackCount;
                            activePoolCount += it->second.size();
                        }
                    }
                    ImGuiMCP::Text("%d shared track(s), %d assigned to %zu pool(s)",
                                   (int)libTracks.size(), assignedTrackCount, activePoolCount);
                    bool libChildOpen = ImGuiMCP::BeginChild("LibraryTrackList", ImVec2(0, 430), true);
                    if (libChildOpen) {
                        std::string lf = libFilter;
                        std::transform(lf.begin(), lf.end(), lf.begin(), [](unsigned char c){ return (char)std::tolower(c); });
                        for (const auto& track : libTracks) {
                            std::string trackLower = track;
                            std::transform(trackLower.begin(), trackLower.end(), trackLower.begin(), [](unsigned char c){ return (char)std::tolower(c); });
                            if (!lf.empty() && trackLower.find(lf) == std::string::npos) continue;

                            std::string key = "Library|" + track;
                            bool enabled = (UI::DisabledTracks.count(key) == 0);
                            auto assigned = UI::LibraryAssignments.find(track);
                            int trackPoolCount = (assigned != UI::LibraryAssignments.end()) ? (int)assigned->second.size() : 0;

                            ImGuiMCP::PushID(track.c_str());

                            if (ImGuiMCP::Checkbox("##libchk", &enabled)) {
                                if (enabled) UI::DisabledTracks.erase(key);
                                else UI::DisabledTracks.insert(key);
                                Config::Save();
                            }
                            ImGuiMCP::SameLine();
                            ImGuiMCP::Text("%s", track.c_str());
                            ImGuiMCP::SameLine();
                            if (trackPoolCount > 0) {
                                ImGuiMCP::TextDisabled("(%d active pool%s)", trackPoolCount, trackPoolCount == 1 ? "" : "s");
                            } else {
                                ImGuiMCP::TextDisabled("(no pools assigned)");
                            }

                            // Compact per-track bulk action bar.
                            if (ImGuiMCP::SmallButton("Play")) {
                                std::string fullPath = Audio::AudioEngine::GetSingleton().GetTrackFullPath("Library", track);
                                if (fullPath.empty()) fullPath = track;
                                Audio::AudioEngine::GetSingleton().PlayFile(fullPath, std::filesystem::path(track).filename().string(), 0.3f);
                            }
                            HelpMarker("Preview this shared Library track.");
                            ImGuiMCP::SameLine();

                            if (ImGuiMCP::SmallButton("All Combat")) {
                                assignTrackTo(track, combatCats);
                            }
                            HelpMarker("Assigns this track to every combat category pool (General, Phase2, Bosses, Dragons, LegendaryDragons, Undead, Vampires, Daedra, Dwarven, Falmer, Ghosts, Spriggans, Creatures, Animals, Giants, Trolls, Werewolves, CivilWar, CivilWarFinale, NPCs). Categories that already contain the track are skipped.");
                            ImGuiMCP::SameLine();

                            if (ImGuiMCP::SmallButton("All Ambient")) {
                                assignTrackTo(track, ambientCats);
                            }
                            HelpMarker("Assigns this track to every ambient/zone category pool (Inns, Cities, Shops, Dungeons, Towns, Exploration). Categories that already contain the track are skipped.");
                            ImGuiMCP::SameLine();

                            if (ImGuiMCP::SmallButton("All Bosses")) {
                                assignTrackTo(track, bossCats);
                            }
                            HelpMarker("Assigns this track to all boss pools: General Bosses (Bosses + GeneralBoss + General::Boss), Dragons, Legendary Dragons, and every per-category Combat/<Category>/Boss/ pool. Categories that already contain the track are skipped.");
                            ImGuiMCP::SameLine();

                            if (ImGuiMCP::SmallButton("Assign To...")) {
                                popupTrack = track;
                                popupSelection.clear();
                                for (const auto& cat : allAssignableCats) {
                                    if (UI::IsLibraryAssignedTo(track, cat)) popupSelection.push_back(cat);
                                }
                                ImGuiMCP::OpenPopup("AssignToPopup");
                            }
                            HelpMarker("Opens a checklist of every category and boss pool. Choose any combination, then click Apply to persist this track's assignments.");
                            ImGuiMCP::SameLine();

                            std::string preview = "Send to...";
                            if (assigned != UI::LibraryAssignments.end() && !assigned->second.empty()) {
                                preview.clear();
                                size_t shown = 0;
                                for (const auto& cat : assigned->second) {
                                    if (shown >= 2) {
                                        preview += " +" + std::to_string(assigned->second.size() - 2);
                                        break;
                                    }
                                    if (shown > 0) preview += ", ";
                                    preview += categoryDisplayName(cat);
                                    ++shown;
                                }
                            }

                            if (ImGuiMCP::BeginCombo("##SendToCombo", preview.c_str())) {
                                ImGuiMCP::TextDisabled("World / Ambient");
                                for (const auto& cat : ambientCats) {
                                    bool selected = UI::IsLibraryAssignedTo(track, cat);
                                    std::string shown = categoryDisplayName(cat);
                                    std::string label = shown + (selected ? "  (assigned)" : "") + "##" + cat;
                                    if (ImGuiMCP::Selectable(label.c_str(), selected)) toggleAssignment(track, cat);
                                }
                                ImGuiMCP::Separator();
                                ImGuiMCP::TextDisabled("Combat");
                                for (const auto& cat : combatCats) {
                                    bool selected = UI::IsLibraryAssignedTo(track, cat);
                                    std::string shown = categoryDisplayName(cat);
                                    std::string label = shown + (selected ? "  (assigned)" : "") + "##" + cat;
                                    if (ImGuiMCP::Selectable(label.c_str(), selected)) toggleAssignment(track, cat);
                                }
                                ImGuiMCP::Separator();
                                ImGuiMCP::TextDisabled("Boss Pools & Boss Subfolders");
                                for (const auto& cat : bossCats) {
                                    // Base categories already appear in Combat above.
                                    if (cat == "Bosses" || cat == "Dragons" || cat == "LegendaryDragons") continue;
                                    if (std::find(combatCats.begin(), combatCats.end(), cat) != combatCats.end()) continue;
                                    bool selected = UI::IsLibraryAssignedTo(track, cat);
                                    std::string shown = categoryDisplayName(cat);
                                    std::string label = shown + (selected ? "  (assigned)" : "") + "##" + cat;
                                    if (ImGuiMCP::Selectable(label.c_str(), selected)) toggleAssignment(track, cat);
                                }
                                ImGuiMCP::EndCombo();
                            }

                            // Custom assignment popup scoped to this track via PushID.
                            if (ImGuiMCP::BeginPopup("AssignToPopup")) {
                                ImGuiMCP::Text("Assign shared track to pools:");
                                ImGuiMCP::TextWrapped("%s", popupTrack.c_str());
                                ImGuiMCP::Separator();

                                if (ImGuiMCP::SmallButton("Select All Combat")) {
                                    for (const auto& cat : combatCats) addSelection(cat);
                                    for (const auto& cat : bossSubpools) addSelection(cat);
                                    addSelection("GeneralBoss");
                                }
                                ImGuiMCP::SameLine();
                                if (ImGuiMCP::SmallButton("Select All Ambient")) {
                                    for (const auto& cat : ambientCats) addSelection(cat);
                                }
                                ImGuiMCP::SameLine();
                                if (ImGuiMCP::SmallButton("Select All")) {
                                    for (const auto& cat : allAssignableCats) addSelection(cat);
                                }
                                ImGuiMCP::SameLine();
                                if (ImGuiMCP::SmallButton("Clear")) {
                                    popupSelection.clear();
                                }

                                bool popupChildOpen = ImGuiMCP::BeginChild("##AssignToChecklist", ImVec2(390, 330), true);
                                if (popupChildOpen) {
                                    auto renderCheckboxGroup = [&](const char* title, const std::vector<std::string>& cats) {
                                        ImGuiMCP::TextDisabled("%s", title);
                                        for (const auto& cat : cats) {
                                            bool checked = selectionHas(cat);
                                            std::string shown = categoryDisplayName(cat);
                                            if (cat == "GeneralBoss") {
                                                shown += " (legacy General boss alias)";
                                            } else {
                                                auto bossPos = cat.find("::Boss");
                                                if (bossPos != std::string::npos) {
                                                    shown += " (Combat/" + cat.substr(0, bossPos) + "/Boss/)";
                                                }
                                            }
                                            if (ImGuiMCP::Checkbox(shown.c_str(), &checked)) {
                                                if (checked) addSelection(cat);
                                                else removeSelection(cat);
                                            }
                                        }
                                        ImGuiMCP::Spacing();
                                    };

                                    renderCheckboxGroup("Ambient / World", ambientCats);
                                    renderCheckboxGroup("Combat", combatCats);
                                    std::vector<std::string> bossChecklist = bossSubpools;
                                    addUnique(bossChecklist, "GeneralBoss");
                                    renderCheckboxGroup("Combat Boss Subfolders", bossChecklist);
                                }
                                ImGuiMCP::EndChild();

                                ImGuiMCP::Separator();
                                if (ImGuiMCP::Button("Apply")) {
                                    bool changed = false;
                                    for (const auto& cat : allAssignableCats) {
                                        bool want = selectionHas(cat);
                                        bool have = UI::IsLibraryAssignedTo(popupTrack, cat);
                                        if (want != have) {
                                            UI::ToggleLibraryAssignment(popupTrack, cat);
                                            changed = true;
                                        }
                                    }
                                    if (changed) Config::Save();
                                    ImGuiMCP::CloseCurrentPopup();
                                }
                                ImGuiMCP::SameLine();
                                if (ImGuiMCP::Button("Cancel")) {
                                    ImGuiMCP::CloseCurrentPopup();
                                }
                                ImGuiMCP::SameLine();
                                ImGuiMCP::TextDisabled("%zu pool(s) selected", popupSelection.size());
                                ImGuiMCP::EndPopup();
                            }

                            ImGuiMCP::PopID();
                        }
                    }
                    ImGuiMCP::EndChild();
                    ImGuiMCP::Spacing();
                    ImGuiMCP::TextDisabled("Tip: use All Combat / All Ambient / All Bosses for one-click bulk assignment, Assign To... for custom selections, or Send to... to toggle individual categories.");
                    if (ImGuiMCP::Button("Stop Preview")) {
                        Audio::AudioEngine::GetSingleton().Stop(0.2f);
                    }
                }

                ImGuiMCP::EndTabItem();
            }

            // =================================================================
            // BOSS & NPC ASSIGNMENTS (zero-copy JSON overrides)
            // =================================================================
            if (ImGuiMCP::BeginTabItem("Boss & NPC Assignments")) {
                // Deferred selection changes are stored here and applied only after
                // all tables/panes have finished rendering. This avoids mutating UI
                // state (and invalidating iterators/pointers) mid-table.
                struct PendingSelection {
                    bool set = false;
                    std::string formKey;
                    std::string displayName;
                    std::string editorId;
                    std::vector<std::string> formKeys;
                };
                PendingSelection pendingSelection;

                ImGuiMCP::Spacing();
                ImGuiMCP::TextWrapped("Assign Phase 1 / Phase 2 tracks to specific NPCs/bosses by FormID. Tracks are referenced by relative path (no file duplication). Grouped entries (same name+race) apply to all variants.");
                HelpMarker("The NPC list is scanned from the full load order at game data load (TESDataHandler::GetFormArray<TESNPC>). Every named TESNPC record from A to Z is searchable. Use Rebuild NPC List after changing mods.");

                static char searchBuf[256] = "";
                if (BossSearchText.size() >= sizeof(searchBuf)) BossSearchText.resize(sizeof(searchBuf) - 1);
                std::strncpy(searchBuf, BossSearchText.c_str(), sizeof(searchBuf) - 1);
                searchBuf[sizeof(searchBuf) - 1] = '\0';
                if (ImGuiMCP::InputTextWithHint("##BossSearch", "Search by Name, EditorID, or FormID...", searchBuf, sizeof(searchBuf))) {
                    BossSearchText = searchBuf;
                }
                HelpMarker("Records with no name are always excluded; entries with EditorID or name starting with Test/Dummy/FX/Template are also excluded.");

                // Filter controls below the search bar.
                if (ImGuiMCP::Checkbox("Unique NPCs Only", &NpcUniqueOnly)) { }
                HelpMarker("Show only grouped entries whose TESNPC record has the Unique flag (kUnique).");
                ImGuiMCP::SameLine();
                if (ImGuiMCP::Checkbox("Assigned Only", &NpcAssignedOnly)) { }
                HelpMarker("Show only groups that already have a Phase 1/Phase 2 or category override assigned.");
                ImGuiMCP::SameLine();

                std::vector<std::string> pluginNames;
                pluginNames.reserve(32);
                for (const auto& e : NpcBrowserCache) {
                    for (const auto& p : e.variantPlugins) {
                        if (!p.empty() && std::find(pluginNames.begin(), pluginNames.end(), p) == pluginNames.end()) {
                            pluginNames.push_back(p);
                        }
                    }
                }
                std::sort(pluginNames.begin(), pluginNames.end());
                if (NpcPluginFilter != "All plugins" &&
                    std::find(pluginNames.begin(), pluginNames.end(), NpcPluginFilter) == pluginNames.end()) {
                    NpcPluginFilter = "All plugins";
                }
                ImGuiMCP::SetNextItemWidth(220.0f);
                if (ImGuiMCP::BeginCombo("Plugin##NpcPluginFilter", NpcPluginFilter.c_str())) {
                    if (ImGuiMCP::Selectable("All plugins", NpcPluginFilter == "All plugins")) {
                        NpcPluginFilter = "All plugins";
                    }
                    for (const auto& p : pluginNames) {
                        std::string label = p + "##plugin_" + p;
                        if (ImGuiMCP::Selectable(label.c_str(), NpcPluginFilter == p)) {
                            NpcPluginFilter = p;
                        }
                    }
                    ImGuiMCP::EndCombo();
                }

                if (ImGuiMCP::Button("Select Current Target / Nearby Boss")) {
                    RE::Actor* target = nullptr;
                    if (auto* crosshair = RE::CrosshairPickData::GetSingleton()) {
                        if (auto ref = crosshair->targetActor.get()) {
                            target = ref->As<RE::Actor>();
                        }
                    }
                    if (!target) {
                        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
                            auto handle = player->GetActorRuntimeData().currentCombatTarget;
                            if (auto t = handle.get()) {
                                target = t->As<RE::Actor>();
                            }
                        }
                    }
                    if (target) {
                        auto* base = target->GetActorBase();
                        RE::TESForm* form = base ? static_cast<RE::TESForm*>(base) : static_cast<RE::TESForm*>(target);
                        const char* nm = target->GetName();
                        const char* ed = base ? base->GetFormEditorID() : target->GetFormEditorID();
                        pendingSelection.set = true;
                        pendingSelection.formKey = form ? MakeFormKey(form) : "";
                        pendingSelection.editorId = (ed && ed[0]) ? ed : "";
                        pendingSelection.displayName = (nm && nm[0]) ? nm : pendingSelection.editorId;
                        pendingSelection.formKeys.clear();
                        if (!pendingSelection.formKey.empty()) pendingSelection.formKeys.push_back(pendingSelection.formKey);
                        for (const auto& e : NpcBrowserCache) {
                            if (std::find(e.formKeys.begin(), e.formKeys.end(), pendingSelection.formKey) != e.formKeys.end()) {
                                pendingSelection.formKeys = e.formKeys;
                                pendingSelection.displayName = e.name;
                                pendingSelection.editorId = e.primaryEditorId;
                                break;
                            }
                        }
                    }
                }
                ImGuiMCP::SameLine();
                if (ImGuiMCP::Button("Rescan Tracks")) {
                    Audio::AudioEngine::GetSingleton().ScanDirectories();
                }
                ImGuiMCP::SameLine();
                if (ImGuiMCP::SmallButton("Rebuild NPC List")) { NpcBrowserCacheBuilt = false; }

                if (!NpcBrowserCacheBuilt) {
                    BuildNpcBrowserCache();
                }

                // Build assigned-form-key set once per frame for the Assigned Only filter.
                std::set<std::string> assignedFormKeys;
                for (const auto& ov : UI::Overrides) {
                    if (OverrideHasAnyAssignment(ov)) assignedFormKeys.insert(ov.formKey);
                }

                const std::string queryTrim = TrimCopy(BossSearchText);
                const std::string queryLower = ToLowerAscii(queryTrim);
                const bool queryIsFormId = LooksLikeFormIdQuery(queryTrim);
                const std::string queryFormHex = queryIsFormId ? NormalizeFormIdHex(queryTrim) : std::string{};
                const bool filterActive = !queryLower.empty() || NpcUniqueOnly || NpcAssignedOnly ||
                                          NpcPluginFilter != "All plugins";

                std::vector<const NpcBrowserEntry*> matched;
                matched.reserve(NpcBrowserCache.size());
                for (const auto& entry : NpcBrowserCache) {
                    if (!EntryMatchesSearch(entry, queryLower, queryIsFormId, queryFormHex)) continue;
                    if (NpcUniqueOnly && !entry.isUnique) continue;
                    if (NpcAssignedOnly) {
                        bool assigned = false;
                        for (const auto& fk : entry.formKeys) {
                            if (assignedFormKeys.count(fk) > 0) { assigned = true; break; }
                        }
                        if (!assigned) continue;
                    }
                    if (NpcPluginFilter != "All plugins") {
                        bool fromPlugin = false;
                        for (const auto& p : entry.variantPlugins) {
                            if (p == NpcPluginFilter) { fromPlugin = true; break; }
                        }
                        if (!fromPlugin) continue;
                    }
                    matched.push_back(&entry);
                }

                // Relevance sort: exact name > prefix > substring; tie-break alphabetically.
                if (!queryLower.empty()) {
                    std::sort(matched.begin(), matched.end(), [&](const NpcBrowserEntry* a, const NpcBrowserEntry* b) {
                        int pa = MatchPriority(*a, queryLower);
                        int pb = MatchPriority(*b, queryLower);
                        if (pa != pb) return pa < pb;
                        if (a->displayNameLower != b->displayNameLower) return a->displayNameLower < b->displayNameLower;
                        return a->primaryFormKey < b->primaryFormKey;
                    });
                }

                auto allTrackRefs = Audio::AudioEngine::GetSingleton().GetAllTrackRefs();

                // Batch assignment row (filter/search yielding 2+ groups).
                static std::string batchTrackRef;
                if (filterActive && matched.size() >= 2) {
                    if (!batchTrackRef.empty() &&
                        std::find(allTrackRefs.begin(), allTrackRefs.end(), batchTrackRef) == allTrackRefs.end()) {
                        batchTrackRef.clear();
                    }
                    if (batchTrackRef.empty()) {
                        for (const auto& fk : SelectedBossGroupFormKeys) {
                            if (auto* ov = FindOverride(fk)) {
                                if (!ov->phase1.empty()) { batchTrackRef = ov->phase1.front(); break; }
                            }
                        }
                        if (batchTrackRef.empty()) {
                            for (const auto* e : matched) {
                                for (const auto& fk : e->formKeys) {
                                    if (auto* ov = FindOverride(fk)) {
                                        if (!ov->phase1.empty()) { batchTrackRef = ov->phase1.front(); break; }
                                    }
                                }
                                if (!batchTrackRef.empty()) break;
                            }
                        }
                    }
                    ImGuiMCP::TextUnformatted("Batch track:");
                    ImGuiMCP::SameLine();
                    ImGuiMCP::SetNextItemWidth(300.0f);
                    const char* batchPreview = batchTrackRef.empty() ? "<select a track>" : batchTrackRef.c_str();
                    if (ImGuiMCP::BeginCombo("##BatchTrack", batchPreview)) {
                        for (const auto& r : allTrackRefs) {
                            std::string label = r + "##batch_" + r;
                            if (ImGuiMCP::Selectable(label.c_str(), r == batchTrackRef)) {
                                batchTrackRef = r;
                            }
                        }
                        ImGuiMCP::EndCombo();
                    }
                    ImGuiMCP::SameLine();
                    std::string batchLabel = "Assign Track to All Matching (" + std::to_string(matched.size()) + ")";
                    if (ImGuiMCP::Button(batchLabel.c_str())) {
                        if (!batchTrackRef.empty()) {
                            for (const auto* e : matched) {
                                ApplyGroupAssignment(e->formKeys, e->primaryFormKey, e->name,
                                    e->primaryEditorId, { batchTrackRef }, {});
                            }
                            Config::Save();
                        }
                    }
                    HelpMarker("Assigns the selected track as Phase 1 to every grouped entry currently matching the search and filters.");
                }

                // Side-by-side layout, sized from the remaining window height.
                float paneHeight = std::max(300.0f, ImGuiMCP::GetContentRegionAvail().y);
                struct ClipperGuard {
                    ImGuiMCP::ImGuiListClipper* ptr = nullptr;
                    ClipperGuard() : ptr(ImGuiMCP::ImGuiListClipperManager::Create()) {}
                    ~ClipperGuard() {
                        if (ptr) {
                            ImGuiMCP::ImGuiListClipperManager::End(ptr);
                            ImGuiMCP::ImGuiListClipperManager::Destroy(ptr);
                        }
                    }
                };

                if (ImGuiMCP::BeginChild("NPCListPane", ImVec2(330.0f, paneHeight), true)) {
                    ImGuiMCP::Text("NPC / Boss Browser (%zu / %zu)", matched.size(), NpcBrowserCache.size());
                    HelpMarker("Full load-order TESNPC list, grouped by same name + race. Example: Alduin (6 variants). Selecting a group assigns tracks to all its FormIDs.");
                    ImGuiMCP::Separator();

                    if (matched.empty()) {
                        ImGuiMCP::TextDisabled("No NPC matches.");
                    } else {
                        auto drawEntry = [&](int index) {
                            const auto& entry = *matched[static_cast<size_t>(index)];
                            bool sel = !SelectedBossFormKey.empty() &&
                                std::find(entry.formKeys.begin(), entry.formKeys.end(), SelectedBossFormKey) != entry.formKeys.end();
                            std::string label = entry.displayName + "##npc_" + entry.primaryFormKey;
                            if (ImGuiMCP::Selectable(label.c_str(), sel)) {
                                // Defer the actual state change until after all tables finish.
                                pendingSelection.set = true;
                                pendingSelection.formKey = entry.primaryFormKey;
                                pendingSelection.displayName = entry.name;
                                pendingSelection.editorId = entry.primaryEditorId;
                                pendingSelection.formKeys = entry.formKeys;
                            }
                            if (ImGuiMCP::IsItemHovered()) {
                                if (ImGuiMCP::BeginTooltip()) {
                                    ImGuiMCP::PushTextWrapPos(ImGuiMCP::GetFontSize() * 28.0f);
                                    ImGuiMCP::Text("%zu variant(s) — applying assigns all FormIDs", entry.formKeys.size());
                                    ImGuiMCP::Separator();
                                    size_t n = 0;
                                    for (const auto& v : entry.variants) {
                                        const std::string line = v.first + "  " + (v.second.empty() ? "-" : v.second);
                                        ImGuiMCP::TextUnformatted(line.c_str());
                                        if (++n >= 12) {
                                            ImGuiMCP::TextDisabled("... (%zu more)", entry.variants.size() - n);
                                            break;
                                        }
                                    }
                                    ImGuiMCP::PopTextWrapPos();
                                    ImGuiMCP::EndTooltip();
                                }
                            }
                        };

                        ClipperGuard clipper;
                        if (clipper.ptr) {
                            ImGuiMCP::ImGuiListClipperManager::Begin(clipper.ptr, static_cast<int>(matched.size()),
                                ImGuiMCP::GetTextLineHeightWithSpacing());
                            while (ImGuiMCP::ImGuiListClipperManager::Step(clipper.ptr)) {
                                const int begin = std::max(0, clipper.ptr->DisplayStart);
                                const int end = std::min(static_cast<int>(matched.size()), clipper.ptr->DisplayEnd);
                                for (int i = begin; i < end; ++i) drawEntry(i);
                            }
                            ImGuiMCP::ImGuiListClipperManager::End(clipper.ptr);
                        } else {
                            for (int i = 0; i < static_cast<int>(matched.size()); ++i) drawEntry(i);
                        }
                    }
                }
                ImGuiMCP::EndChild();

                ImGuiMCP::SameLine();
                if (ImGuiMCP::BeginChild("BossAssignPanel", ImVec2(0, paneHeight), true)) {
                    ImGuiMCP::Text("Selected: %s", SelectedBossName.empty() ? "<none>" : SelectedBossName.c_str());
                    ImGuiMCP::TextDisabled("Primary EditorID: %s", SelectedBossEditorId.empty() ? "-" : SelectedBossEditorId.c_str());
                    ImGuiMCP::TextDisabled("Primary FormKey: %s", SelectedBossFormKey.empty() ? "-" : SelectedBossFormKey.c_str());

                    std::vector<std::string> groupKeys = SelectedBossGroupFormKeys;
                    if (groupKeys.empty() && !SelectedBossFormKey.empty()) {
                        groupKeys.push_back(SelectedBossFormKey);
                    }

                    if (groupKeys.size() > 1) {
                        ImGuiMCP::TextColored(ImVec4(0.5f, 0.9f, 0.6f, 1.0f), "Grouped assignment: %zu variants", groupKeys.size());
                        HelpMarker("This selection groups NPC records with the same non-empty name and race. Saving applies the same Phase 1/Phase 2 assignment to every FormID in the group.");

                        static bool showGroupVariants = false;
                        if (ImGuiMCP::Button("Show variants")) {
                            showGroupVariants = !showGroupVariants;
                        }
                        if (showGroupVariants) {
                            if (ImGuiMCP::BeginChild("VariantList", ImVec2(0, 90), true)) {
                                for (const auto& fk : groupKeys) {
                                    std::string ed;
                                    for (const auto& e : NpcBrowserCache) {
                                        if (std::find(e.formKeys.begin(), e.formKeys.end(), fk) == e.formKeys.end()) continue;
                                        for (const auto& v : e.variants) { if (v.first == fk) { ed = v.second; break; } }
                                        break;
                                    }
                                    ImGuiMCP::TextUnformatted((fk + (ed.empty() ? "" : "  |  " + ed)).c_str());
                                }
                            }
                            ImGuiMCP::EndChild();
                        }
                    } else {
                        HelpMarker("Assign Phase 1/Phase 2 tracks to this NPC. Tracks are stored as relative paths (zero-copy).");
                    }

                    if (!SelectedBossFormKey.empty()) {
                        if (groupKeys.empty()) groupKeys.push_back(SelectedBossFormKey);

                        // Read the editable override state into local copies. Global
                        // Overrides are only mutated AFTER the table ends.
                        std::vector<std::string> editPhase1;
                        std::vector<std::string> editPhase2;
                        bool hasExistingOverride = false;
                        for (const auto& ov : UI::Overrides) {
                            if (ov.formKey == SelectedBossFormKey) {
                                editPhase1 = ov.phase1;
                                editPhase2 = ov.phase2;
                                hasExistingOverride = true;
                                break;
                            }
                        }
                        bool assignmentDirty = false;

                        static char trackFilter[128] = "";
                        ImGuiMCP::InputTextWithHint("##TrackFilter", "Filter tracks...", trackFilter, sizeof(trackFilter));
                        HelpMarker("Type to filter the track lists below. Click Play to preview a track.");
                        std::string tf = ToLowerAscii(trackFilter);

                        auto drawTrackList = [&](const char* label, std::vector<std::string>& refs) {
                            ImGuiMCP::PushID(label);
                            ImGuiMCP::Separator();
                            ImGuiMCP::Text("%s (%d)", label, static_cast<int>(refs.size()));
                            if (ImGuiMCP::BeginChild("TrackListChild", ImVec2(0, 160.0f), true)) {
                                bool any = false;
                                for (const auto& r : allTrackRefs) {
                                    std::string rLower = ToLowerAscii(r);
                                    if (!tf.empty() && rLower.find(tf) == std::string::npos) continue;
                                    any = true;
                                    bool checked = std::find(refs.begin(), refs.end(), r) != refs.end();
                                    std::string chk = "##track_" + r;
                                    if (ImGuiMCP::Checkbox(chk.c_str(), &checked)) {
                                        if (checked) {
                                            if (std::find(refs.begin(), refs.end(), r) == refs.end()) refs.push_back(r);
                                        } else {
                                            refs.erase(std::remove(refs.begin(), refs.end(), r), refs.end());
                                        }
                                        assignmentDirty = true;
                                    }
                                    ImGuiMCP::SameLine();
                                    ImGuiMCP::TextUnformatted(r.c_str());
                                    ImGuiMCP::SameLine(std::max(80.0f, ImGuiMCP::GetWindowWidth() - 78.0f));
                                    std::string playBtn = "Play##play_" + r;
                                    if (ImGuiMCP::SmallButton(playBtn.c_str())) {
                                        Audio::AudioEngine::GetSingleton().PlayFile(r, std::filesystem::path(r).filename().string(), 0.2f);
                                    }
                                }
                                if (!any) ImGuiMCP::TextDisabled("No matching tracks.");
                            }
                            ImGuiMCP::EndChild();
                            ImGuiMCP::PopID();
                        };

                        if (ImGuiMCP::BeginTable("PhaseAssignTable", 2,
                                ImGuiMCP::ImGuiTableFlags_Resizable | ImGuiMCP::ImGuiTableFlags_BordersInnerV,
                                ImVec2(0.0f, 0.0f))) {
                            ImGuiMCP::TableSetupColumn("Phase 1", ImGuiMCP::ImGuiTableColumnFlags_WidthStretch);
                            ImGuiMCP::TableSetupColumn("Phase 2", ImGuiMCP::ImGuiTableColumnFlags_WidthStretch);
                            ImGuiMCP::TableNextRow();
                            ImGuiMCP::TableNextColumn();
                            drawTrackList("Phase 1 Tracks", editPhase1);
                            ImGuiMCP::TableNextColumn();
                            drawTrackList("Phase 2 Tracks", editPhase2);
                            ImGuiMCP::EndTable();
                        } else {
                            drawTrackList("Phase 1 Tracks", editPhase1);
                            drawTrackList("Phase 2 Tracks", editPhase2);
                        }

                        // Deferred override mutation: safe to update all grouped FormIDs
                        // now that the table has ended.
                        if (assignmentDirty) {
                            ApplyGroupAssignment(groupKeys, SelectedBossFormKey, SelectedBossName,
                                SelectedBossEditorId, editPhase1, editPhase2);
                            Config::Save();
                            hasExistingOverride = !editPhase1.empty() || !editPhase2.empty() || hasExistingOverride;
                        }

                        if (ImGuiMCP::Button("Save Overrides")) {
                            if (assignmentDirty || hasExistingOverride || !editPhase1.empty() || !editPhase2.empty()) {
                                ApplyGroupAssignment(groupKeys, SelectedBossFormKey, SelectedBossName,
                                    SelectedBossEditorId, editPhase1, editPhase2);
                                Config::Save();
                            }
                        }
                        ImGuiMCP::SameLine();
                        if (ImGuiMCP::Button("Clear Override for Selected")) {
                            for (const auto& fk : groupKeys) {
                                UI::Overrides.erase(std::remove_if(UI::Overrides.begin(), UI::Overrides.end(),
                                    [&](const BossMusicOverride& o) { return o.formKey == fk; }), UI::Overrides.end());
                            }
                            Config::Save();
                            editPhase1.clear();
                            editPhase2.clear();
                            hasExistingOverride = false;
                        }
                        ImGuiMCP::SameLine();
                        if (ImGuiMCP::Button("Stop Preview")) {
                            Audio::AudioEngine::GetSingleton().Stop(0.2f);
                        }
                    } else {
                        ImGuiMCP::TextDisabled("Select an NPC/boss to assign tracks.");
                    }
                }
                ImGuiMCP::EndChild();

                // Apply the deferred NPC/target selection only after all tables and
                // panes have completed rendering.
                if (pendingSelection.set) {
                    SelectedBossFormKey = pendingSelection.formKey;
                    SelectedBossName = pendingSelection.displayName;
                    SelectedBossEditorId = pendingSelection.editorId;
                    SelectedBossGroupFormKeys = pendingSelection.formKeys;
                    if (SelectedBossGroupFormKeys.empty() && !SelectedBossFormKey.empty()) {
                        SelectedBossGroupFormKeys.push_back(SelectedBossFormKey);
                    }
                }

                ImGuiMCP::EndTabItem();
            }

            ImGuiMCP::EndTabBar();
        }

        if (!Settings.enabled) {
            ImGuiMCP::EndDisabled();
        }
    }
}
